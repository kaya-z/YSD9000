/* ============================================================
 * YSD9000_poc  src/cc/opt2.c
 * Version : 0.1.0
 * Date    : 2026-10-18
 * History :
 *   0.1.0  2026-10-18  Initial release (-O2 passes).
 * ============================================================ */
/* ysd-cc: the -O2 passes.
 *
 *   mulk      multiplication by a constant -> shifts, adds and subtracts (a MUL costs 11 clocks plus the constant in a register)
 *   cse       redundant expressions and redundant loads inside an extended basic block (a block, continued over the fall-through
 *             of a conditional branch).  Value numbering with a version counter per vreg; memory entries are killed by stores,
 *             calls and inline assembly with a simple alias model (frame slots whose address is never taken cannot be touched
 *             by a pointer store or a call).
 *   addrfuse  base + symbol addressing: a[i] -> [Rindex + _a]  (saves the load of the array address and the add)
 *   licm      loop invariant code motion (natural loops from the dominator tree; only pure operations and loads of globals or frame
 *             slots that the loop cannot change are moved; never anything that can trap)
 *   ivsr      strength reduction of induction variables: i << s  ->  a pointer that is advanced when i is
 *
 * The IR is not SSA: a vreg that is assigned several times is a variable.  The passes use the number of definitions of a vreg
 * (single-definition vregs behave like SSA values: their definition dominates all uses) and, for variables, a version counter
 * inside a straight-line region.
 */
#include "optint.h"

/* ================================================================ mulk */
typedef struct { int sign, e; } term_t;

/* canonical signed digit form of k modulo 2^16, smallest exponent first; returns the number of terms (0 = too many) */
static int csd(uint32_t k, term_t *t, int max)
{
    int n = 0, e = 0;
    k &= 0xFFFF;
    while (k) {
        if (k & 1) {
            int s = ((k & 3) == 3) ? -1 : 1;
            if (e < 16) { if (n == max) return 0; t[n].sign = s; t[n].e = e; n++; }
            if (s < 0) k += 1; else k -= 1;
        }
        k >>= 1; e++;
    }
    return n;
}

bool pass_mulk(ir_func_t *f, info_t *gi)
{
    bool changed = false;
    (void)gi;
    for (ir_t *i = f->head; i; ) {
        ir_t *nx = i->next;
        if (i->op == IR_MUL && i->bimm && i->a >= 0 && i->dst >= 0) {
            term_t t[4];
            int n = csd((uint32_t)i->k, t, 4);
            if (n >= 1) {
                /* Horner from the largest exponent: acc = x;  acc = (acc << (e_prev - e)) +- x ...;  acc <<= e_last */
                int ops = (t[n - 1].sign < 0 ? 1 : 0) + 2 * (n - 1) + (t[0].e > 0 ? 1 : 0);
                if (ops <= 5 && !(n == 1 && t[0].sign > 0 && t[0].e == 0)) {
                    int x = i->a, acc;
                    ir_t *prev = NULL;
                    #define EMIT(OP, A, B, IMM) do { \
                        ir_t *q = ir_new(OP); q->dst = ir_new_vreg(f); q->a = (A); \
                        if (IMM) { q->bimm = true; q->k = (B); } else q->b = (B); \
                        ir_insert_before(f, i, q); prev = q; acc = q->dst; } while (0)
                    if (t[n - 1].sign < 0) { ir_t *q = ir_new(IR_NEG); q->dst = ir_new_vreg(f); q->a = x; ir_insert_before(f, i, q); prev = q; acc = q->dst; }
                    else acc = x;
                    for (int j = n - 2; j >= 0; j--) {
                        EMIT(IR_SHL, acc, t[j + 1].e - t[j].e, true);
                        EMIT(t[j].sign < 0 ? IR_SUB : IR_ADD, acc, x, false);
                    }
                    if (t[0].e > 0) EMIT(IR_SHL, acc, t[0].e, true);
                    #undef EMIT
                    if (prev) {                       /* the last instruction writes the destination of the multiplication */
                        prev->dst = i->dst;
                        ir_remove(f, i);
                        changed = true;
                    }
                }
            }
        }
        i = nx;
    }
    return changed;
}

/* ================================================================ cse */
#define MAXAV 96

typedef struct {
    int kind;                   /* 0 free, 1 pure op, 2 load */
    int op;
    int a, b, va, vb;           /* operands and their versions (b = -1 for a constant) */
    int32_t k, imm;
    const char *sym;
    int slot, size, cc;
    bool sign;
    int res, vres;              /* the vreg that holds the value and the version it must still have */
    bool isconst;               /* the entry is a word that was stored as an immediate: a load of it is that constant */
    int32_t cval;
} av_t;

static int *ver;
static av_t av[MAXAV];
static int nav, avnext;
static bool *slot_taken;

static void av_clear(void) { nav = 0; avnext = 0; for (int k = 0; k < MAXAV; k++) av[k].kind = 0; }

static bool pure_op(int op)
{
    switch (op) {
    case IR_ADD: case IR_SUB: case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SHR: case IR_SAR:
    case IR_MUL: case IR_DIV: case IR_UDIV: case IR_MOD: case IR_UMOD: case IR_NEG: case IR_NOT: case IR_SXT: case IR_ZXT: case IR_SET:
        return true;
    }
    return false;
}
static bool commutative(int op) { return op == IR_ADD || op == IR_AND || op == IR_OR || op == IR_XOR || op == IR_MUL; }

static bool same_sym(const char *x, const char *y) { return x == y || (x && y && !strcmp(x, y)); }

/* build the key of instruction i with the current versions */
static void make_key(ir_t *i, av_t *k)
{
    memset(k, 0, sizeof *k);
    k->op = i->op; k->a = i->a; k->b = i->bimm ? -1 : i->b; k->k = i->bimm ? i->k : 0;
    k->imm = i->imm; k->sym = i->sym; k->slot = i->slot; k->size = i->size; k->cc = i->cc; k->sign = i->sign;
    k->va = i->a >= 0 ? ver[i->a] : 0;
    k->vb = (k->b >= 0) ? ver[k->b] : 0;
    if (pure_op(i->op) && commutative(i->op) && k->b >= 0 && k->b < k->a) {
        int t = k->a; k->a = k->b; k->b = t; t = k->va; k->va = k->vb; k->vb = t;
    }
    if (i->op == IR_LOADSYM || i->op == IR_LOADFRM) { k->a = -1; k->va = 0; }
    if (i->op == IR_LOADSYM || i->op == IR_LOAD) k->slot = -1;
    if (i->op == IR_LOADFRM) k->sym = NULL;
    if (i->op == IR_ADDRSYM || i->op == IR_ADDRFRM) k->a = -1;
}

static bool key_eq(const av_t *e, const av_t *k)
{
    return e->op == k->op && e->a == k->a && e->b == k->b && e->va == k->va && e->vb == k->vb && e->k == k->k && e->imm == k->imm &&
           same_sym(e->sym, k->sym) && e->slot == k->slot && e->size == k->size && e->cc == k->cc && e->sign == k->sign;
}

static int av_find(const av_t *k)
{
    for (int x = 0; x < MAXAV; x++)
        if (av[x].kind && key_eq(&av[x], k) && (av[x].isconst || ver[av[x].res] == av[x].vres)) return x;
    return -1;
}

static void av_add(const av_t *k, int kind, int res)
{
    av_t *e = &av[avnext];
    avnext = (avnext + 1) % MAXAV;
    *e = *k; e->kind = kind; e->res = res; e->vres = ver[res];
}

/* overlap of [o1, o1+s1) and [o2, o2+s2) */
static bool overlap(int o1, int s1, int o2, int s2) { return o1 < o2 + s2 && o2 < o1 + s1; }

/* a store to memory kills the loads that it may overwrite */
static void kill_for_store(ir_t *i)
{
    for (int x = 0; x < MAXAV; x++) {
        av_t *e = &av[x];
        if (e->kind != 2) continue;
        switch (i->op) {
        case IR_STORE:
            if (i->sym) {                   /* [index + symbol]: an element of that object, and nothing else */
                if (e->op == IR_LOAD) {
                    if (e->sym && !same_sym(e->sym, i->sym)) break;                   /* another object */
                    if (e->sym && e->a == i->a && e->va == ver[i->a] && !overlap(e->imm, e->size, i->imm, i->size)) break;   /* the same element address, other bytes */
                    e->kind = 0;
                } else if (e->op == IR_LOADSYM) { if (same_sym(e->sym, i->sym)) e->kind = 0; }
                break;                      /* (frame slots are other objects) */
            }
            /* through a pointer */
            if (e->op == IR_LOAD) {
                if (!e->sym && e->a == i->a && e->va == ver[i->a] && !overlap(e->imm, e->size, i->imm, i->size)) break;   /* the same base, other bytes */
                e->kind = 0;
            } else if (e->op == IR_LOADSYM) e->kind = 0;
            else if (e->op == IR_LOADFRM && slot_taken[e->slot]) e->kind = 0;
            break;
        case IR_STORESYM:
            if (e->op == IR_LOAD) { if (!e->sym || same_sym(e->sym, i->sym)) e->kind = 0; }
            else if (e->op == IR_LOADSYM && same_sym(e->sym, i->sym) && overlap(e->imm, e->size, i->imm, i->size)) e->kind = 0;
            break;
        case IR_STOREFRM:
            if (e->op == IR_LOAD && slot_taken[i->slot]) e->kind = 0;
            else if (e->op == IR_LOADFRM && e->slot == i->slot && overlap(e->imm, e->size, i->imm, i->size)) e->kind = 0;
            break;
        }
    }
}

static void kill_all_memory(bool frame_too)
{
    for (int x = 0; x < MAXAV; x++) {
        av_t *e = &av[x];
        if (e->kind != 2) continue;
        if (e->op == IR_LOADFRM && !slot_taken[e->slot] && !frame_too) continue;
        e->kind = 0;
    }
}

bool pass_cse(ir_func_t *f, info_t *gi)
{
    bool changed = false;
    int n = f->nvregs;
    (void)gi;
    ver = xcalloc(n + 1, sizeof(int));
    slot_taken = xcalloc(f->nslots + 1, sizeof(bool));
    for (ir_t *i = f->head; i; i = i->next) {
        if (i->op == IR_ADDRFRM && i->slot >= 0) slot_taken[i->slot] = true;
        if (i->op == IR_ASM)
            for (int k = 0; k < i->nops; k++) if (i->ops[k].kind == 'm' && i->ops[k].slot >= 0) slot_taken[i->ops[k].slot] = true;
    }
    for (int s = 0; s < f->nslots; s++) if (f->slots[s].is_param) slot_taken[s] = true;     /* the caller's memory */
    av_clear();
    for (ir_t *i = f->head; i; i = i->next) {
        if (i->op == IR_LABEL) { av_clear(); continue; }
        bool cand = (pure_op(i->op) && i->dst >= 0 && i->a >= 0 && !i->bmem) || ((i->op == IR_LOAD || i->op == IR_LOADSYM || i->op == IR_LOADFRM) && !i->vol && i->dst >= 0 && !i->post);
        av_t key;
        bool added = false;
        if (cand) {
            make_key(i, &key);
            int x = av_find(&key);
            if (x >= 0 && av[x].isconst) {
                to_const(i, av[x].cval);
                changed = true;
                cand = false;
            } else if (x >= 0 && av[x].res != i->dst) {
                to_mov(i, av[x].res);
                changed = true;
                cand = false;
            } else if (x < 0) {
                int u[64], nu = ir_uses(i, u, 64);
                bool self = false;
                for (int k = 0; k < nu; k++) if (u[k] == i->dst) self = true;
                if (!self) added = true;
            } else cand = false;
        }
        /* effects */
        switch (i->op) {
        case IR_STORE: case IR_STORESYM: case IR_STOREFRM:
            kill_for_store(i);
            break;
        case IR_CALL: case IR_MEMCPY: case IR_MEMZERO: case IR_ASM:
            kill_all_memory(i->op == IR_ASM);
            break;
        default: break;
        }
        int d[8], nd = ir_defs(i, d, 8);
        for (int k = 0; k < nd; k++) ver[d[k]]++;
        if (added) av_add(&key, (i->op == IR_LOAD || i->op == IR_LOADSYM || i->op == IR_LOADFRM) ? 2 : 1, i->dst);
        /* a word that is stored as an immediate can be loaded back as that constant */
        if ((i->op == IR_STORE || i->op == IR_STORESYM || i->op == IR_STOREFRM) && i->bimm && i->size == 2 && !i->vol && !i->post) {
            ir_t tmp = *i;
            tmp.op = i->op == IR_STORE ? IR_LOAD : i->op == IR_STORESYM ? IR_LOADSYM : IR_LOADFRM;
            tmp.dst = -1; tmp.sign = false; tmp.b = -1; tmp.bimm = false;
            make_key(&tmp, &key);
            av_add(&key, 2, 0);
            av[(avnext + MAXAV - 1) % MAXAV].isconst = true;
            av[(avnext + MAXAV - 1) % MAXAV].cval = (int16_t)i->k;
        }
        /* a word that is stored can be loaded back from the register it came from */
        if ((i->op == IR_STORE || i->op == IR_STORESYM || i->op == IR_STOREFRM) && !i->bimm && i->size == 2 && !i->vol && i->b >= 0 && !i->post) {
            ir_t tmp = *i;
            tmp.op = i->op == IR_STORE ? IR_LOAD : i->op == IR_STORESYM ? IR_LOADSYM : IR_LOADFRM;
            tmp.dst = i->b; tmp.sign = false; tmp.b = -1; tmp.bimm = false;
            make_key(&tmp, &key);
            av_add(&key, 2, i->b);
        }
        if (ir_is_branch(i) && i->op != IR_BR) av_clear();
    }
    free(ver); free(slot_taken);
    return changed;
}

/* ================================================================ addrfuse */
bool pass_addrfuse(ir_func_t *f, info_t *gi)
{
    bool changed = false;
    gather(f, gi);
    for (ir_t *i = f->head; i; i = i->next) {
        if ((i->op != IR_LOAD && i->op != IR_STORE) || i->a < 0 || i->sym || i->post) continue;
        int t = i->a;
        if (gi->ndefs[t] != 1) continue;
        ir_t *d = gi->def[t];
        if (!d || d->op != IR_ADD || d->bimm || d->dst != t || d->a < 0 || d->b < 0) continue;
        int sa = -1, z = -1;
        for (int pass = 0; pass < 2 && sa < 0; pass++) {
            int p = pass ? d->b : d->a, q = pass ? d->a : d->b;
            if (gi->ndefs[p] == 1 && gi->def[p] && gi->def[p]->op == IR_ADDRSYM && gi->def[p]->dst == p) { sa = p; z = q; }
        }
        if (sa < 0 || z == sa) continue;
        /* z must hold the same value at the access as at the add */
        bool ok = gi->ndefs[z] == 1;
        if (!ok) {
            ok = true;
            for (ir_t *p = i->prev; p; p = p->prev) {
                if (p == d) break;
                if (p->op == IR_LABEL) { ok = false; break; }
                int dd[8], nd = ir_defs(p, dd, 8);
                for (int k = 0; k < nd; k++) if (dd[k] == z) ok = false;
                if (!ok) break;
                if (!p->prev) { ok = false; break; }
            }
        }
        if (!ok) continue;
        ir_t *s = gi->def[sa];
        i->a = z; i->sym = s->sym; i->imm += s->imm;
        changed = true;
    }
    return changed;
}

/* ================================================================ CFG, dominators, loops */
typedef struct {
    ir_t *first, *last;
    int succ[2], nsucc;
    int *pred, npred;
} blk_t;

typedef struct {
    blk_t *b; int nb;
    unsigned **dom;                 /* dom[b] = bitset of the blocks that dominate b */
    bool *reach;
    int words;
} cfg_t;

static inline bool bget(const unsigned *s, int i) { return (s[i >> 5] >> (i & 31)) & 1; }
static inline void bset(unsigned *s, int i) { s[i >> 5] |= 1u << (i & 31); }

static cfg_t *cfg_build(ir_func_t *f)
{
    cfg_t *c = xcalloc(1, sizeof *c);
    int nb = 0;
    for (ir_t *i = f->head; i; i = i->next)
        if (i == f->head || i->op == IR_LABEL || ir_is_branch(i->prev)) nb++;
    if (!nb) { c->nb = 0; return c; }
    c->b = xcalloc(nb + 1, sizeof(blk_t));
    int k = -1;
    int minl = 1 << 30, maxl = -1;
    for (ir_t *i = f->head; i; i = i->next) {
        if (i == f->head || i->op == IR_LABEL || ir_is_branch(i->prev)) {
            /* consecutive labels share one block */
            if (!(i->op == IR_LABEL && i->prev && i->prev->op == IR_LABEL && k >= 0)) { k++; c->b[k].first = i; }
        }
        c->b[k].last = i;
        i->idx = k;
        if (i->op == IR_LABEL) { if (i->label < minl) minl = i->label; if (i->label > maxl) maxl = i->label; }
    }
    c->nb = k + 1;
    int *lmap = NULL;
    if (maxl >= 0) {
        lmap = xmalloc(sizeof(int) * (maxl - minl + 2));
        for (int x = 0; x <= maxl - minl + 1; x++) lmap[x] = -1;
        for (ir_t *i = f->head; i; i = i->next) if (i->op == IR_LABEL) lmap[i->label - minl] = i->idx;
    }
    for (int b = 0; b < c->nb; b++) {
        ir_t *l = c->b[b].last;
        blk_t *B = &c->b[b];
        if (l->op == IR_JMP) { int t = (lmap && l->label >= minl && l->label <= maxl) ? lmap[l->label - minl] : -1; if (t >= 0) B->succ[B->nsucc++] = t; }
        else if (l->op == IR_BR) {
            int t = (lmap && l->label >= minl && l->label <= maxl) ? lmap[l->label - minl] : -1;
            if (t >= 0) B->succ[B->nsucc++] = t;
            if (b + 1 < c->nb) B->succ[B->nsucc++] = b + 1;
        } else if (l->op != IR_RET && b + 1 < c->nb) B->succ[B->nsucc++] = b + 1;
    }
    free(lmap);
    int *np = xcalloc(c->nb + 1, sizeof(int));
    for (int b = 0; b < c->nb; b++) for (int s = 0; s < c->b[b].nsucc; s++) np[c->b[b].succ[s]]++;
    for (int b = 0; b < c->nb; b++) { c->b[b].pred = xcalloc(np[b] + 1, sizeof(int)); c->b[b].npred = 0; }
    for (int b = 0; b < c->nb; b++) for (int s = 0; s < c->b[b].nsucc; s++) { int t = c->b[b].succ[s]; c->b[t].pred[c->b[t].npred++] = b; }
    free(np);
    /* reachability and dominators */
    c->reach = xcalloc(c->nb + 1, sizeof(bool));
    int *stk = xcalloc(c->nb + 1, sizeof(int)); int sp = 0;
    stk[sp++] = 0; c->reach[0] = true;
    while (sp) { int b = stk[--sp]; for (int s = 0; s < c->b[b].nsucc; s++) { int t = c->b[b].succ[s]; if (!c->reach[t]) { c->reach[t] = true; stk[sp++] = t; } } }
    free(stk);
    c->words = (c->nb + 31) / 32 + 1;
    c->dom = xcalloc(c->nb + 1, sizeof(unsigned *));
    for (int b = 0; b < c->nb; b++) {
        c->dom[b] = xcalloc(c->words, sizeof(unsigned));
        if (b == 0) bset(c->dom[b], 0);
        else for (int x = 0; x < c->nb; x++) bset(c->dom[b], x);
    }
    for (bool ch = true; ch; ) {
        ch = false;
        for (int b = 1; b < c->nb; b++) {
            if (!c->reach[b]) continue;
            unsigned *nd = xmalloc(sizeof(unsigned) * c->words);
            for (int w = 0; w < c->words; w++) nd[w] = ~0u;
            for (int p = 0; p < c->b[b].npred; p++) {
                int q = c->b[b].pred[p];
                if (!c->reach[q]) continue;
                for (int w = 0; w < c->words; w++) nd[w] &= c->dom[q][w];
            }
            bset(nd, b);
            for (int w = 0; w < c->words; w++) if (nd[w] != c->dom[b][w]) { c->dom[b][w] = nd[w]; ch = true; }
            free(nd);
        }
    }
    return c;
}

static void cfg_free(cfg_t *c)
{
    for (int b = 0; b < c->nb; b++) { free(c->b[b].pred); free(c->dom[b]); }
    free(c->b); free(c->dom); free(c->reach); free(c);
}

typedef struct { int header; unsigned *body; int size; } loop_t;

static int cmp_loop(const void *a, const void *b) { return ((const loop_t *)a)->size - ((const loop_t *)b)->size; }

/* natural loops; loops with the same header are merged; sorted innermost (smallest) first */
static loop_t *find_loops(cfg_t *c, int *nloops)
{
    loop_t *L = xcalloc(c->nb + 1, sizeof(loop_t));
    int n = 0;
    for (int t = 0; t < c->nb; t++) {
        if (!c->reach[t]) continue;
        for (int s = 0; s < c->b[t].nsucc; s++) {
            int h = c->b[t].succ[s];
            if (!bget(c->dom[t], h)) continue;                 /* not a back edge */
            int x;
            for (x = 0; x < n; x++) if (L[x].header == h) break;
            if (x == n) { L[n].header = h; L[n].body = xcalloc(c->words, sizeof(unsigned)); bset(L[n].body, h); n++; }
            int *stk = xcalloc(c->nb + 1, sizeof(int)); int sp = 0;
            if (!bget(L[x].body, t)) { bset(L[x].body, t); stk[sp++] = t; }
            while (sp) {
                int b = stk[--sp];
                for (int p = 0; p < c->b[b].npred; p++) {
                    int q = c->b[b].pred[p];
                    if (!c->reach[q] || bget(L[x].body, q)) continue;
                    bset(L[x].body, q); stk[sp++] = q;
                }
            }
            free(stk);
        }
    }
    for (int x = 0; x < n; x++) { int sz = 0; for (int b = 0; b < c->nb; b++) if (bget(L[x].body, b)) sz++; L[x].size = sz; }
    qsort(L, n, sizeof(loop_t), cmp_loop);
    *nloops = n;
    return L;
}

/* ================================================================ licm */
static bool licm_pure(int op)
{
    switch (op) {
    case IR_CONST: case IR_MOV: case IR_ADDRSYM: case IR_ADDRFRM:
    case IR_ADD: case IR_SUB: case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SHR: case IR_SAR: case IR_MUL:
    case IR_NEG: case IR_NOT: case IR_SXT: case IR_ZXT: case IR_SET:
        return true;
    }
    return false;                                              /* DIV and MOD can trap: never moved */
}

bool pass_licm(ir_func_t *f, info_t *gi)
{
    bool changed = false;
    gather(f, gi);
    cfg_t *c = cfg_build(f);
    if (c->nb < 2) { cfg_free(c); return false; }
    int nl;
    loop_t *L = find_loops(c, &nl);
    bool *slot_taken = xcalloc(f->nslots + 1, sizeof(bool));
    for (ir_t *i = f->head; i; i = i->next) {
        if (i->op == IR_ADDRFRM && i->slot >= 0) slot_taken[i->slot] = true;
        if (i->op == IR_ASM) for (int k = 0; k < i->nops; k++) if (i->ops[k].kind == 'm' && i->ops[k].slot >= 0) slot_taken[i->ops[k].slot] = true;
    }
    for (int s = 0; s < f->nslots; s++) if (f->slots[s].is_param) slot_taken[s] = true;
    int *ldefs = xcalloc(f->nvregs + 1, sizeof(int));
    for (int x = 0; x < nl; x++) {
        int h = L[x].header;
        if (h == 0) continue;
        /* the one block outside the loop that enters it */
        int P = -1, nout = 0;
        for (int p = 0; p < c->b[h].npred; p++) { int q = c->b[h].pred[p]; if (!c->reach[q] || bget(L[x].body, q)) continue; P = q; nout++; }
        if (nout != 1) continue;
        blk_t *PB = &c->b[P];
        /* what the loop does to memory, and the definitions inside it */
        bool any_call = false, any_pstore = false;
        enum { MAXS = 24 };
        const char *syms[MAXS]; int nsyms = 0; bool syms_ovf = false;
        bool *fstore = xcalloc(f->nslots + 1, sizeof(bool));
        memset(ldefs, 0, sizeof(int) * (f->nvregs + 1));
        int ncalls = 0;
        for (int b = 0; b < c->nb; b++) {
            if (!bget(L[x].body, b)) continue;
            for (ir_t *i = c->b[b].first; ; i = i->next) {
                int d[8], nd = ir_defs(i, d, 8);
                for (int k = 0; k < nd; k++) ldefs[d[k]]++;
                switch (i->op) {
                case IR_CALL: any_call = true; ncalls++; break;
                case IR_ASM: case IR_MEMCPY: case IR_MEMZERO: any_call = true; break;
                case IR_STORE:
                    if (!i->sym) { any_pstore = true; break; }                  /* [index + symbol]: stays inside that object */
                    /* fall through */
                case IR_STORESYM:
                    if (nsyms < MAXS) syms[nsyms++] = i->sym; else syms_ovf = true;
                    break;
                case IR_STOREFRM: fstore[i->slot] = true; break;
                }
                if (i == c->b[b].last) break;
            }
        }
        int cap = ncalls ? 3 : 5;
        int hoisted = 0;
        for (bool again = true; again && hoisted < cap; ) {
            again = false;
            for (int b = 0; b < c->nb && hoisted < cap; b++) {
                if (!bget(L[x].body, b)) continue;
                for (ir_t *i = c->b[b].first; ; ) {
                    ir_t *nx = i->next;
                    bool last = (i == c->b[b].last);
                    bool ok = false;
                    if (i->dst >= 0 && i->dst2 < 0 && !i->bmem && gi->ndefs[i->dst] == 1 && ldefs[i->dst] == 1 && i->op != IR_LABEL) {
                        if (licm_pure(i->op)) ok = true;
                        else if (!i->vol && (i->op == IR_LOADSYM || i->op == IR_LOADFRM)) {
                            ok = !any_call;
                            if (ok && i->op == IR_LOADSYM) {
                                if (any_pstore || syms_ovf) ok = false;
                                for (int s = 0; s < nsyms && ok; s++) if (!strcmp(syms[s], i->sym)) ok = false;
                            }
                            if (ok && i->op == IR_LOADFRM) { if (fstore[i->slot] || (any_pstore && slot_taken[i->slot])) ok = false; }
                        }
                    }
                    if (ok) {
                        int u[64], nu = ir_uses(i, u, 64);
                        for (int k = 0; k < nu && ok; k++) if (ldefs[u[k]] != 0) ok = false;
                    }
                    if (ok) {
                        /* move it in front of the terminator of the pre-header block, or to its end */
                        ir_t *term = PB->last;
                        bool before = ir_is_branch(term);
                        if (b == P) ok = false;
                        if (ok) {
                            ir_t *pos = before ? term : NULL;
                            bool was_first = (i == c->b[b].first), was_last = last;
                            ir_remove(f, i);
                            if (was_first && was_last) { /* the block would become empty: keep a nop so that the block stays valid */
                                ir_t *nop = ir_new(IR_NOP); ir_insert_before(f, nx, nop); c->b[b].first = c->b[b].last = nop; nop->idx = b;
                            } else if (was_first) c->b[b].first = nx;
                            else if (was_last) c->b[b].last = i->prev ? i->prev : nx;
                            if (before) ir_insert_before(f, pos, i);
                            else {                                  /* after the last instruction of P (which falls through into the header) */
                                ir_t *after = PB->last->next;
                                ir_insert_before(f, after, i);
                                PB->last = i;
                            }
                            i->idx = P;
                            ldefs[i->dst] = 0;
                            hoisted++; changed = true; again = true;
                            if (hoisted >= cap) break;
                        }
                    }
                    if (last) break;
                    i = nx;
                }
            }
        }
        free(fstore);
    }
    free(ldefs); free(slot_taken);
    for (int x = 0; x < nl; x++) free(L[x].body);
    free(L);
    cfg_free(c);
    return changed;
}

/* ================================================================ memfuse */
/* a word loaded and used once as the right operand of ADD/SUB/AND/OR/XOR or of a compare becomes a memory operand: add r3,[_g] */
bool pass_memfuse(ir_func_t *f, info_t *gi)
{
    bool changed = false;
    gather(f, gi);
    for (ir_t *L = f->head; L; ) {
        ir_t *Lnext = L->next;
        if (!(L->op == IR_LOAD || L->op == IR_LOADSYM || L->op == IR_LOADFRM) || L->size != 2 || L->vol || L->dst < 0 || L->post ||
            gi->ndefs[L->dst] != 1 || gi->nuses[L->dst] != 1) { L = Lnext; continue; }
        int t = L->dst;
        ir_t *U = NULL;
        for (ir_t *p = L->next; p; p = p->next) {
            if (p->op == IR_LABEL) break;
            int u[64], nu = ir_uses(p, u, 64);
            bool uses = false;
            for (int k = 0; k < nu; k++) if (u[k] == t) uses = true;
            if (uses) { U = p; break; }
            if (p->op == IR_STORE || p->op == IR_STORESYM || p->op == IR_STOREFRM || p->op == IR_CALL || p->op == IR_MEMCPY ||
                p->op == IR_MEMZERO || p->op == IR_ASM) break;
            if (p->op == IR_JMP || p->op == IR_RET) break;
            if (L->op == IR_LOAD) {
                int d[8], nd = ir_defs(p, d, 8);
                bool hit = false;
                for (int k = 0; k < nd; k++) if (d[k] == L->a) hit = true;
                if (hit) break;
            }
        }
        if (!U || U->bmem) { L = Lnext; continue; }
        bool ok = false;
        switch (U->op) {
        case IR_ADD: case IR_AND: case IR_OR: case IR_XOR:
            if (!U->bimm && U->b == t && U->a != t) ok = true;
            else if (!U->bimm && U->a == t && U->b != t) { U->a = U->b; U->b = t; ok = true; }
            break;
        case IR_SUB:
            if (!U->bimm && U->b == t && U->a != t) ok = true;
            break;
        case IR_BR: case IR_SET:
            if (!U->bimm && U->b == t && U->a != t) ok = true;
            else if (!U->bimm && U->a == t && U->b != t) { U->a = U->b; U->b = t; U->cc = ir_cc_swap(U->cc); ok = true; }
            break;
        }
        if (ok && U->dst >= 0 && U->dst == t) ok = false;
        if (ok) {
            if (L->op == IR_LOAD) { U->bmem = 3; U->b = L->a; U->sym = L->sym; U->imm = L->imm; }
            else if (L->op == IR_LOADSYM) { U->bmem = 1; U->b = -1; U->sym = L->sym; U->imm = L->imm; }
            else { U->bmem = 2; U->b = -1; U->slot = L->slot; U->imm = L->imm; }
            ir_remove(f, L);
            changed = true;
        }
        L = Lnext;
    }
    return changed;
}

/* ================================================================ postinc */
/* *p++ : t = p ; p = p + size ; ... ; access [t]   ->   access [p]+   (the ISA's post-increment mode; saves the copy and the add) */
bool pass_postinc(ir_func_t *f, info_t *gi)
{
    bool changed = false;
    gather(f, gi);
    for (ir_t *X = f->head; X; X = X->next) {
        if ((X->op != IR_LOAD && X->op != IR_STORE) || X->a < 0 || X->imm != 0 || X->sym || X->post) continue;
        if (X->size != 1 && X->size != 2) continue;
        int t = X->a;
        if (gi->ndefs[t] != 1 || gi->nuses[t] != 1) continue;
        ir_t *M = gi->def[t];
        if (!M || M->op != IR_MOV || M->dst != t || M->a < 0 || M->a == t) continue;
        int p = M->a;
        if (X->op == IR_LOAD && X->dst == p) continue;
        if (X->op == IR_STORE && !X->bimm && X->b == p) continue;
        ir_t *A = NULL, *q;
        bool ok = true;
        for (q = M->next; q && q != X; q = q->next) {
            if (q->op == IR_LABEL) { ok = false; break; }
            int u[64], nu = ir_uses(q, u, 64), d[8], nd = ir_defs(q, d, 8);
            bool usesp = false, defsp = false;
            for (int k = 0; k < nu; k++) if (u[k] == p) usesp = true;
            for (int k = 0; k < nd; k++) if (d[k] == p) defsp = true;
            if (!A) {
                if (defsp) {
                    if (q->op == IR_ADD && q->dst == p && q->a == p && q->bimm && q->k == X->size && !q->bmem && q->dst2 < 0) A = q;
                    else { ok = false; break; }
                }
            } else if (usesp || defsp) { ok = false; break; }
        }
        if (!ok || !A || q != X) continue;
        X->a = p; X->post = X->size;
        if (X->op == IR_LOAD) X->dst2 = p; else X->dst = p;
        ir_remove(f, M);
        ir_remove(f, A);
        gather(f, gi);
        changed = true;
    }
    return changed;
}

/* ================================================================ ivsr, inline: later */
bool pass_ivsr(ir_func_t *f, info_t *gi) { (void)f; (void)gi; return false; }
