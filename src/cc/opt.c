/* ============================================================
 * YSD9000_poc  src/cc/opt.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* ysd-cc: IR optimiser.
 *
 *   -O0 : no passes
 *   -O1 : CFG clean-up, constant/copy propagation + folding, strength reduction, address-mode
 *         folding, copy coalescing, dead code elimination
 *   -O2 : -O1 plus the passes of opt2.c: multiplication by constants, common subexpressions and redundant loads,
 *         base + symbol addressing, loop invariant code motion, induction variable strength reduction
 *         (and inlining of small functions: inline.c)
 */
#include "optint.h"
#include <stddef.h>
typedef arg_t opd_t;

int opt_level = 1;

/* ---------------------------------------------------------------- helpers */
static int count_regs;

static void replace_use(ir_t *i, int old, opd_t nw)
{
    /* nw.k: constant substitution is only legal in constant-capable operand positions */
    switch (i->op) {
    case IR_MOV: case IR_NEG: case IR_NOT: case IR_SXT: case IR_ZXT: case IR_LOAD: case IR_MEMCPY: case IR_MEMZERO:
        if (!nw.k && !(i->op == IR_LOAD && i->post)) { if (i->a == old) i->a = nw.v; if (i->b == old && i->op == IR_MEMCPY) i->b = nw.v; }
        break;
    case IR_STORE:
        if (i->a == old && !nw.k && !i->post) i->a = nw.v;
        if (!i->bimm && i->b == old) { if (nw.k) { i->bimm = true; i->k = nw.kv; i->b = -1; } else i->b = nw.v; }
        break;
    case IR_STORESYM: case IR_STOREFRM:
        if (!i->bimm && i->b == old) { if (nw.k) { i->bimm = true; i->k = nw.kv; i->b = -1; } else i->b = nw.v; }
        break;
    case IR_ADD: case IR_SUB: case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SHR: case IR_SAR:
    case IR_MUL: case IR_DIV: case IR_UDIV: case IR_MOD: case IR_UMOD: case IR_SET: case IR_BR:
        /* -O2: a constant first operand of a commutative operation (or of a compare) moves to the second place, where it is an immediate */
        if (opt_level >= 2 && i->a == old && nw.k && !i->bimm && !i->bmem && i->b >= 0 && i->b != old &&
            (i->op == IR_ADD || i->op == IR_AND || i->op == IR_OR || i->op == IR_XOR || i->op == IR_MUL || i->op == IR_SET || i->op == IR_BR)) {
            i->a = i->b; i->b = -1; i->bimm = true; i->k = nw.kv;
            if (i->op == IR_SET || i->op == IR_BR) i->cc = ir_cc_swap(i->cc);
            break;
        }
        if (i->a == old && !nw.k) i->a = nw.v;
        if (!i->bimm && i->b == old) { if (nw.k) { if (!i->bmem) { i->bimm = true; i->k = nw.kv; i->b = -1; } } else i->b = nw.v; }
        break;
    case IR_CALL:
        if (!i->sym && i->a == old && !nw.k) i->a = nw.v;
        for (int k = 0; k < i->nargs; k++)
            if (!i->args[k].k && i->args[k].v == old) { if (nw.k) { i->args[k].k = true; i->args[k].kv = nw.kv; } else i->args[k].v = nw.v; }
        break;
    case IR_RET:
        for (int k = 0; k < i->nargs; k++)
            if (!i->args[k].k && i->args[k].v == old) { if (nw.k) { i->args[k].k = true; i->args[k].kv = nw.kv; } else i->args[k].v = nw.v; }
        break;
    case IR_ASM:
        for (int k = 0; k < i->nops; k++) {
            asmop_t *p = &i->ops[k];
            if (p->kind == 'r' && p->vreg == old && (!p->out || p->rw) && !nw.k) p->vreg = nw.v;
            if (p->kind == 'm' && p->base == old && !nw.k) p->base = nw.v;
        }
        break;
    }
}

static void to_nop(ir_func_t *f, ir_t *i) { ir_remove(f, i); }

void to_const(ir_t *i, int32_t k)
{
    int d = i->dst;
    memset((char *)i + offsetof(ir_t, dst), 0, sizeof(ir_t) - offsetof(ir_t, dst));
    i->op = IR_CONST; i->dst = d; i->k = (int16_t)k;
    i->dst2 = i->a = i->b = -1; i->size = 2; i->label = i->label2 = -1; i->slot = -1;
}
void to_mov(ir_t *i, int src)
{
    int d = i->dst;
    memset((char *)i + offsetof(ir_t, dst), 0, sizeof(ir_t) - offsetof(ir_t, dst));
    i->op = IR_MOV; i->dst = d; i->a = src;
    i->dst2 = i->b = -1; i->size = 2; i->label = i->label2 = -1; i->slot = -1;
}

/* ------------------------------------------------------------ def counting */
void gather(ir_func_t *f, info_t *in)
{
    int n = f->nvregs;
    memset(in->ndefs, 0, sizeof(int) * n);
    memset(in->nuses, 0, sizeof(int) * n);
    memset(in->def, 0, sizeof(ir_t *) * n);
    int u[64], d[8];
    for (ir_t *i = f->head; i; i = i->next) {
        int nu = ir_uses(i, u, 64), nd = ir_defs(i, d, 8);
        for (int k = 0; k < nu; k++) in->nuses[u[k]]++;
        for (int k = 0; k < nd; k++) { in->ndefs[d[k]]++; in->def[d[k]] = i; }
    }
}

/* ------------------------------------------------------------------ CFG */
static bool label_used(ir_func_t *f, int l)
{
    for (ir_t *i = f->head; i; i = i->next)
        if ((i->op == IR_JMP || i->op == IR_BR) && i->label == l) return true;
    return false;
}

static bool simplify_cfg(ir_func_t *f)
{
    bool changed = false;
    /* unreachable code after jmp/ret */
    for (ir_t *i = f->head; i; i = i->next) {
        if (i->op == IR_JMP || i->op == IR_RET) {
            while (i->next && i->next->op != IR_LABEL) { ir_remove(f, i->next); changed = true; }
        }
    }
    /* map label -> instruction following the label group */
    for (int pass = 0; pass < 4; pass++) {
        /* jump threading: jmp L where L: jmp M */
        for (ir_t *i = f->head; i; i = i->next) {
            if (i->op != IR_JMP && i->op != IR_BR) continue;
            int guard = 0;
            for (;;) {
                ir_t *l;
                for (l = f->head; l; l = l->next) if (l->op == IR_LABEL && l->label == i->label) break;
                if (!l) break;
                ir_t *t = l->next;
                while (t && t->op == IR_LABEL) t = t->next;
                if (t && t->op == IR_JMP && t->label != i->label && guard++ < 8) { i->label = t->label; changed = true; }
                else break;
            }
        }
        /* jmp to the immediately following label */
        for (ir_t *i = f->head; i; ) {
            ir_t *nx = i->next;
            if (i->op == IR_JMP) {
                ir_t *t = i->next;
                bool hit = false;
                while (t && t->op == IR_LABEL) { if (t->label == i->label) hit = true; t = t->next; }
                if (hit) { ir_remove(f, i); changed = true; }
            }
            i = nx;
        }
        /* br L1 ; jmp L2 ; L1:   ->   br !cc L2 ; L1: */
        for (ir_t *i = f->head; i; i = i->next) {
            if (i->op == IR_BR && i->next && i->next->op == IR_JMP) {
                ir_t *j = i->next;
                ir_t *t = j->next;
                bool hit = false;
                while (t && t->op == IR_LABEL) { if (t->label == i->label) hit = true; t = t->next; }
                if (hit) { i->cc = ir_cc_invert(i->cc); i->label = j->label; ir_remove(f, j); changed = true; }
            }
        }
        /* unused labels */
        for (ir_t *i = f->head; i; ) {
            ir_t *nx = i->next;
            if (i->op == IR_LABEL && !label_used(f, i->label)) { ir_remove(f, i); changed = true; }
            i = nx;
        }
        /* code after unconditional jump became reachable-checked again */
        for (ir_t *i = f->head; i; i = i->next)
            if (i->op == IR_JMP || i->op == IR_RET)
                while (i->next && i->next->op != IR_LABEL) { ir_remove(f, i->next); changed = true; }
    }
    return changed;
}

/* ----------------------------------------------------------- local opt */
static bool is_pow2(int32_t k) { return k > 0 && (k & (k - 1)) == 0; }
static int log2i(int32_t k) { int n = 0; while (k > 1) { k >>= 1; n++; } return n; }

typedef struct {
    bool iskc;                  /* vreg holds a known constant */
    int32_t kv;
    int copy;                   /* vreg is a copy of this vreg (or -1) */
    ir_t *def;                  /* defining ADDRFRM/ADDRSYM/ADD-const for address folding */
} fact_t;

static bool fold_instr(ir_func_t *f, ir_t *i)
{
    bool ch = false;
    switch (i->op) {
    case IR_ADD: case IR_SUB: case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SHR: case IR_SAR:
    case IR_MUL: case IR_DIV: case IR_UDIV: case IR_MOD: case IR_UMOD: {
        if (!i->bimm) break;
        int32_t k = i->k;
        switch (i->op) {
        case IR_ADD: case IR_SUB: case IR_OR: case IR_XOR: case IR_SHL: case IR_SHR: case IR_SAR:
            if (k == 0) { to_mov(i, i->a); return true; }
            break;
        case IR_MUL:
            if (k == 1) { to_mov(i, i->a); return true; }
            if (k == 0) { to_const(i, 0); return true; }
            if (is_pow2(k)) { i->op = IR_SHL; i->k = log2i(k); return true; }
            break;
        case IR_UDIV:
            if (k == 1) { to_mov(i, i->a); return true; }
            if (is_pow2(k & 0xFFFF)) { i->op = IR_SHR; i->k = log2i(k & 0xFFFF); return true; }
            break;
        case IR_DIV: if (k == 1) { to_mov(i, i->a); return true; } break;
        case IR_UMOD:
            if (is_pow2(k & 0xFFFF)) { i->op = IR_AND; i->k = (int16_t)((k & 0xFFFF) - 1); return true; }
            break;
        case IR_AND:
            if (k == -1) { to_mov(i, i->a); return true; }
            if (k == 0) { to_const(i, 0); return true; }
            break;
        }
        if (i->op == IR_SUB && 0) {}
        break;
    }
    default: break;
    }
    (void)f;
    return ch;
}

static bool local_opt(ir_func_t *f, info_t *gi)
{
    bool changed = false;
    int n = f->nvregs;
    fact_t *fact = xcalloc(n + 1, sizeof(fact_t));
    for (int v = 0; v < n; v++) fact[v].copy = -1;
    /* single-definition constants are valid everywhere */
    for (int v = 0; v < n; v++) {
        if (gi->ndefs[v] == 1 && gi->def[v] && gi->def[v]->op == IR_CONST) { /* handled in the walk below */ }
    }
    int *gen = xcalloc(n + 1, sizeof(int));          /* generation counters for invalidation */
    (void)gen;
    for (ir_t *i = f->head; i; ) {
        ir_t *nx = i->next;
        if (i->op == IR_LABEL) {
            /* block boundary: drop all facts except single-def constants (re-derived below) */
            for (int v = 0; v < n; v++) { fact[v].iskc = false; fact[v].copy = -1; fact[v].def = NULL; }
        }
        /* --- rewrite uses --- */
        int u[64];
        int nu = ir_uses(i, u, 64);
        for (int k = 0; k < nu; k++) {
            int v = u[k];
            opd_t rep;
            bool have = false;
            if (gi->ndefs[v] == 1 && gi->def[v] && gi->def[v]->op == IR_CONST) { rep.k = true; rep.kv = gi->def[v]->k; rep.v = -1; have = true; }
            else if (fact[v].iskc) { rep.k = true; rep.kv = fact[v].kv; rep.v = -1; have = true; }
            else if (fact[v].copy >= 0) { rep.k = false; rep.v = fact[v].copy; rep.kv = 0; have = true; }
            if (have) {
                int before_a = i->a, before_b = i->b;
                replace_use(i, v, rep);
                if (i->a != before_a || i->b != before_b || rep.k) changed = true;
            }
        }
        /* --- address folding for loads/stores --- */
        if ((i->op == IR_LOAD || i->op == IR_STORE) && i->a >= 0 && !i->sym && !i->post) {
            ir_t *d = fact[i->a].def;
            if (!d && gi->ndefs[i->a] == 1) d = gi->def[i->a];
            if (d && d->dst == i->a) {
                if (d->op == IR_ADDRFRM) {
                    i->op = i->op == IR_LOAD ? IR_LOADFRM : IR_STOREFRM; i->slot = d->slot; i->imm += d->imm; i->a = -1; changed = true;
                } else if (d->op == IR_ADDRSYM) {
                    i->op = i->op == IR_LOAD ? IR_LOADSYM : IR_STORESYM; i->sym = d->sym; i->imm += d->imm; i->a = -1; changed = true;
                } else if (d->op == IR_ADD && d->bimm && d->a >= 0 && (gi->ndefs[d->a] == 1 || fact[i->a].def == d)) {
                    /* base+const: only if d->a has not been redefined since (checked via fact validity) */
                    if (fact[i->a].def == d || gi->ndefs[d->a] == 1) { i->a = d->a; i->imm += d->k; changed = true; }
                }
            }
        }
        /* indirect call through a known function address */
        if (i->op == IR_CALL && !i->sym && i->a >= 0) {
            ir_t *d = gi->ndefs[i->a] == 1 ? gi->def[i->a] : NULL;
            if (d && d->op == IR_ADDRSYM && d->imm == 0) { i->sym = d->sym; i->a = -1; changed = true; }
        }
        /* --- fold --- */
        if (fold_instr(f, i)) changed = true;
        /* constant folding of fully-constant ops (both operands known) */
        if (i->bimm && i->a >= 0 && (fact[i->a].iskc || (gi->ndefs[i->a] == 1 && gi->def[i->a] && gi->def[i->a]->op == IR_CONST)) && i->op != IR_BR && i->op != IR_SET && i->dst >= 0 &&
            i->op != IR_STORE && i->op != IR_STORESYM && i->op != IR_STOREFRM) {
            int32_t ka = fact[i->a].iskc ? fact[i->a].kv : gi->def[i->a]->k;
            int16_t x = ka, y = i->k; uint16_t ux = x, uy = y;
            int32_t r; bool ok = true;
            switch (i->op) {
            case IR_ADD: r = (int16_t)(ux + uy); break; case IR_SUB: r = (int16_t)(ux - uy); break;
            case IR_AND: r = x & y; break; case IR_OR: r = x | y; break; case IR_XOR: r = x ^ y; break;
            case IR_SHL: r = uy >= 16 ? 0 : (int16_t)(ux << uy); break;
            case IR_SHR: r = uy >= 16 ? 0 : (int16_t)(ux >> uy); break;
            case IR_SAR: r = uy >= 16 ? (x < 0 ? -1 : 0) : (x >> uy); break;
            case IR_MUL: r = (int16_t)(ux * uy); break;
            case IR_DIV: if (!y) { ok = false; r = 0; } else r = (int16_t)(x / y); break;
            case IR_UDIV: if (!y) { ok = false; r = 0; } else r = (int16_t)(ux / uy); break;
            case IR_MOD: if (!y) { ok = false; r = 0; } else r = (int16_t)(x % y); break;
            case IR_UMOD: if (!y) { ok = false; r = 0; } else r = (int16_t)(ux % uy); break;
            default: ok = false; r = 0;
            }
            if (ok) { to_const(i, r); changed = true; }
        }
        if ((i->op == IR_NEG || i->op == IR_NOT || i->op == IR_SXT || i->op == IR_ZXT) && i->a >= 0 &&
            (fact[i->a].iskc || (gi->ndefs[i->a] == 1 && gi->def[i->a] && gi->def[i->a]->op == IR_CONST))) {
            int32_t ka = fact[i->a].iskc ? fact[i->a].kv : gi->def[i->a]->k;
            int32_t r = i->op == IR_NEG ? -ka : i->op == IR_NOT ? ~ka : i->op == IR_SXT ? (int8_t)ka : (ka & 0xFF);
            to_const(i, r); changed = true;
        }
        if (i->op == IR_MOV && i->a >= 0) {
            if (fact[i->a].iskc) { to_const(i, fact[i->a].kv); changed = true; }
        }
        /* branch / set on constants */
        if ((i->op == IR_BR || i->op == IR_SET) && i->bimm && i->a >= 0 &&
            (fact[i->a].iskc || (gi->ndefs[i->a] == 1 && gi->def[i->a] && gi->def[i->a]->op == IR_CONST))) {
            int32_t ka = fact[i->a].iskc ? fact[i->a].kv : gi->def[i->a]->k;
            int16_t x = ka, y = i->k; uint16_t ux = x, uy = y;
            int r = 0;
            switch (i->cc) {
            case C_EQ: r = x == y; break; case C_NE: r = x != y; break; case C_LT: r = x < y; break; case C_GE: r = x >= y; break;
            case C_GT: r = x > y; break; case C_LE: r = x <= y; break; case C_LO: r = ux < uy; break; case C_HS: r = ux >= uy; break;
            case C_HI: r = ux > uy; break; case C_LS: r = ux <= uy; break;
            }
            if (i->op == IR_SET) { to_const(i, r); changed = true; }
            else {
                if (r) { int l = i->label; i->op = IR_JMP; i->a = -1; i->bimm = false; i->label = l; }
                else { nx = i->next; ir_remove(f, i); i = NULL; }
                changed = true;
            }
        }
        if (!i) { i = nx; continue; }
        /* --- record facts, invalidating those that referenced redefined vregs --- */
        int d[8];
        int nd = ir_defs(i, d, 8);
        for (int k = 0; k < nd; k++) {
            int v = d[k];
            fact[v].iskc = false; fact[v].copy = -1; fact[v].def = NULL;
            for (int w = 0; w < n; w++) {
                if (fact[w].copy == v) fact[w].copy = -1;
                if (fact[w].def && (fact[w].def->a == v)) fact[w].def = NULL;
            }
        }
        if (i->op == IR_CONST) { fact[i->dst].iskc = true; fact[i->dst].kv = i->k; }
        else if (i->op == IR_MOV && i->a != i->dst) {
            if (gi->ndefs[i->a] == 1 && gi->ndefs[i->dst] > 1) fact[i->a].copy = i->dst;   /* temp := variable: later uses of the temp read the variable, letting coalescing fold the mov away */
            else fact[i->dst].copy = fact[i->a].copy >= 0 ? fact[i->a].copy : i->a;
        }
        else if (i->op == IR_ADDRFRM || i->op == IR_ADDRSYM || (i->op == IR_ADD && i->bimm && i->a != i->dst)) fact[i->dst].def = i;
        i = nx;
    }
    free(fact); free(gen);
    return changed;
}

/* ------------------------------------------------------- copy coalescing */
static bool coalesce(ir_func_t *f, info_t *gi)
{
    bool changed = false;
    for (ir_t *m = f->head; m; ) {
        ir_t *nx = m->next;
        if (m->op == IR_MOV && m->a >= 0 && m->a != m->dst && gi->ndefs[m->a] == 1 && gi->nuses[m->a] == 1 && gi->def[m->a]) {
            ir_t *d = gi->def[m->a];
            /* d must precede m in the same block with no intervening reference to m->dst */
            bool ok = d->dst == m->a && d->op != IR_LABEL && d->op != IR_ASM && d->dst2 < 0 && !d->post;
            if (ok) {
                int u[64], dd[8];
                for (ir_t *p = m->prev; p && ok; p = p->prev) {
                    if (p == d) break;
                    if (p->op == IR_LABEL || ir_is_branch(p)) { ok = false; break; }
                    int nu = ir_uses(p, u, 64), nd = ir_defs(p, dd, 8);
                    for (int k = 0; k < nu; k++) if (u[k] == m->dst) ok = false;
                    for (int k = 0; k < nd; k++) if (dd[k] == m->dst) ok = false;
                    if (p->prev == NULL) ok = false;
                }
                ir_t *p = m->prev;
                bool found = false;
                for (; p; p = p->prev) { if (p == d) { found = true; break; } if (p->op == IR_LABEL) break; }
                if (!found) ok = false;
                if (ok) {
                    d->dst = m->dst;
                    ir_remove(f, m);
                    changed = true;
                    /* counts are now stale for this vreg pair; caller recomputes */
                    gi->ndefs[m->a] = 0; gi->nuses[m->a] = 0; gi->def[m->a] = NULL;
                }
            }
        }
        m = nx;
    }
    return changed;
}

/* ------------------------------------------------------------------- DCE */
static bool dce(ir_func_t *f, info_t *gi)
{
    bool changed = false, again = true;
    while (again) {
        again = false;
        gather(f, gi);
        for (ir_t *i = f->head; i; ) {
            ir_t *nx = i->next;
            if (!ir_has_side_effect(i) && i->op != IR_NOP) {
                int d[8], nd = ir_defs(i, d, 8);
                bool dead = nd > 0;
                for (int k = 0; k < nd; k++) if (gi->nuses[d[k]] > 0) dead = false;
                if (nd == 0 && i->op != IR_LABEL) dead = true;
                if (dead && i->op != IR_LABEL) { ir_remove(f, i); again = changed = true; }
            }
            i = nx;
        }
    }
    return changed;
}

/* ------------------------------------------------------------- driver */
/* phase 1: target independent passes (and the ones that only rewrite the IR).  phase 2: the fusions that use features of the
   YSD9000 addressing modes (memory operands, [Rb]+); they come last because the inliner copies phase 1 IR. */
typedef struct { const char *name; int min_level; int phase; bool (*fn)(ir_func_t *, info_t *); } pass_t;

static bool pass_cfg(ir_func_t *f, info_t *gi) { (void)gi; return simplify_cfg(f); }
static bool pass_local(ir_func_t *f, info_t *gi) { gather(f, gi); return local_opt(f, gi); }
static bool pass_coalesce(ir_func_t *f, info_t *gi) { gather(f, gi); return coalesce(f, gi); }
static bool pass_dce(ir_func_t *f, info_t *gi) { return dce(f, gi); }

static const pass_t passes[] = {
    { "cfg",      1, 1, pass_cfg },
    { "local",    1, 1, pass_local },
    { "dce",      1, 1, pass_dce },
    { "coalesce", 1, 1, pass_coalesce },
    /* -O2 (opt2.c) */
    { "mulk",     2, 1, pass_mulk },
    { "cse",      2, 1, pass_cse },
    { "addrfuse", 2, 1, pass_addrfuse },
    { "licm",     2, 1, pass_licm },
    { "ivsr",     2, 1, pass_ivsr },
    { "memfuse",  2, 2, pass_memfuse },
    { "postinc",  2, 2, pass_postinc },
    /* the phase 2 passes leave work for these */
    { "dce",      2, 2, pass_dce },
    { "coalesce", 2, 2, pass_coalesce },
};

static void opt_phases(ir_func_t *f, int first, int last)
{
    if (opt_level < 1) return;
    info_t in;
    int cap = 0;
    in.ndefs = NULL; in.nuses = NULL; in.def = NULL;
    for (int phase = first; phase <= last; phase++) {
        for (int iter = 0; iter < 8; iter++) {
            bool changed = false;
            for (unsigned p = 0; p < sizeof passes / sizeof passes[0]; p++) {
                if (opt_level < passes[p].min_level || passes[p].phase != phase) continue;
                if (f->nvregs + 8 > cap) {                       /* the passes create vregs: keep the tables large enough */
                    cap = f->nvregs * 2 + 64;
                    in.ndefs = xrealloc(in.ndefs, sizeof(int) * cap);
                    in.nuses = xrealloc(in.nuses, sizeof(int) * cap);
                    in.def = xrealloc(in.def, sizeof(ir_t *) * cap);
                }
                changed |= passes[p].fn(f, &in);
            }
            if (!changed) break;
        }
    }
    free(in.ndefs); free(in.nuses); free(in.def);
}

void opt_generic(ir_func_t *f) { opt_phases(f, 1, 1); }
void opt_lower(ir_func_t *f) { opt_phases(f, 2, 2); }
void opt_function(ir_func_t *f) { opt_phases(f, 1, 2); }
