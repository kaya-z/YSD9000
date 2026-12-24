/* ============================================================
 * YSD9000_poc  src/cc/cg.c
 * Version : 0.1.0
 * Date    : 2026-12-24
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-20  String literals of 3 characters or more start on an even address (word-wise strcpy / strcmp, lib/strasm.s).
 *   0.1.0  2026-12-24  -O2: no outgoing argument area for inlined calls; MUL/DIV compute in the destination register.
 * ============================================================ */
/* ysd-cc: register allocation (linear scan over liveness-derived intervals) and YSD9000 code generation.
 *
 * ABI: all arguments on the stack at [sp+0..] in the caller's frame (so after CALL, arg i is at
 * [sp+2+2i]); result in r0 (r0:r1 for long); r0,r1 codegen scratch; r2..r7 caller-saved; r8..r14 callee-saved.
 */
#include "ir.h"

#define NREGS 16
static const int alloc_regs[] = { 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14 };
#define NALLOC ((int)(sizeof alloc_regs / sizeof alloc_regs[0]))
#define FIRST_CALLEE 8

typedef struct {
    int vreg;
    int start, end;
    int reg;                    /* physical register or -1 */
    int slot;                   /* spill slot id or -1 */
    bool cross;                 /* live across a call/clobbering instruction */
    bool multidef;              /* defined by an instruction with several results */
    int w;                      /* the cost of keeping it in memory: the uses and definitions, a loop makes them count 4 times as much for each level */
} interval_t;

static ir_func_t *F;
static int *vreg_reg;           /* vreg -> reg (or -1) */
static int *vreg_slot;          /* vreg -> spill slot (or -1) */
static unsigned callee_used;
static int fn_serial;
static int frame_size, saved_bytes;
static FILE *O;
static ir_t *last_ir;

/* ----------------------------------------------------------------- liveness */
typedef struct { int first, last; int succ[2]; int nsucc; } block_t;

static unsigned *bits_alloc(int n) { return xcalloc((n + 31) / 32 + 1, sizeof(unsigned)); }
static inline bool bit_get(unsigned *b, int i) { return (b[i >> 5] >> (i & 31)) & 1; }
static inline void bit_set(unsigned *b, int i) { b[i >> 5] |= 1u << (i & 31); }
static inline void bit_clr(unsigned *b, int i) { b[i >> 5] &= ~(1u << (i & 31)); }

static int cmp_interval(const void *a, const void *b)
{
    const interval_t *x = a, *y = b;
    if (x->start != y->start) return x->start - y->start;
    return x->vreg - y->vreg;
}

static void allocate_registers(ir_func_t *f, interval_t **out_iv, int *out_n)
{
    int ni = 0;
    for (ir_t *i = f->head; i; i = i->next) i->idx = ni++;
    ir_t **ins = xcalloc(ni + 1, sizeof(ir_t *));
    for (ir_t *i = f->head; i; i = i->next) ins[i->idx] = i;
    int nv = f->nvregs;

    /* blocks */
    block_t *blk = xcalloc(ni + 2, sizeof(block_t));
    int nb = 0;
    int *blk_of = xcalloc(ni + 1, sizeof(int));
    for (int k = 0; k < ni; k++) {
        bool start = k == 0 || ins[k]->op == IR_LABEL || ir_is_branch(ins[k - 1]);
        if (start) { blk[nb].first = k; nb++; }
        blk[nb - 1].last = k;
        blk_of[k] = nb - 1;
    }
    /* label -> block */
    int maxl = 0;
    for (int k = 0; k < ni; k++) if (ins[k]->op == IR_LABEL && ins[k]->label > maxl) maxl = ins[k]->label;
    int *lblk = xcalloc(maxl + 2, sizeof(int));
    for (int k = 0; k < ni; k++) if (ins[k]->op == IR_LABEL) lblk[ins[k]->label] = blk_of[k];
    for (int b = 0; b < nb; b++) {
        ir_t *l = ins[blk[b].last];
        blk[b].nsucc = 0;
        if (l->op == IR_JMP) blk[b].succ[blk[b].nsucc++] = lblk[l->label];
        else if (l->op == IR_BR) {
            blk[b].succ[blk[b].nsucc++] = lblk[l->label];
            if (b + 1 < nb) blk[b].succ[blk[b].nsucc++] = b + 1;
        } else if (l->op != IR_RET && b + 1 < nb) blk[b].succ[blk[b].nsucc++] = b + 1;
    }
    unsigned **use = xcalloc(nb + 1, sizeof(unsigned *)), **def = xcalloc(nb + 1, sizeof(unsigned *));
    unsigned **lin = xcalloc(nb + 1, sizeof(unsigned *)), **lout = xcalloc(nb + 1, sizeof(unsigned *));
    for (int b = 0; b < nb; b++) { use[b] = bits_alloc(nv); def[b] = bits_alloc(nv); lin[b] = bits_alloc(nv); lout[b] = bits_alloc(nv); }
    for (int b = 0; b < nb; b++)
        for (int k = blk[b].first; k <= blk[b].last; k++) {
            int u[64], d[8];
            int nu = ir_uses(ins[k], u, 64), nd = ir_defs(ins[k], d, 8);
            for (int j = 0; j < nu; j++) if (!bit_get(def[b], u[j])) bit_set(use[b], u[j]);
            for (int j = 0; j < nd; j++) bit_set(def[b], d[j]);
        }
    int words = (nv + 31) / 32 + 1;
    for (bool ch = true; ch;) {
        ch = false;
        for (int b = nb - 1; b >= 0; b--) {
            for (int s = 0; s < blk[b].nsucc; s++)
                for (int w = 0; w < words; w++) {
                    unsigned nw = lout[b][w] | lin[blk[b].succ[s]][w];
                    if (nw != lout[b][w]) { lout[b][w] = nw; ch = true; }
                }
            for (int w = 0; w < words; w++) {
                unsigned nw = use[b][w] | (lout[b][w] & ~def[b][w]);
                if (nw != lin[b][w]) { lin[b][w] = nw; ch = true; }
            }
        }
    }
    /* loop depth of the blocks: a jump back from block b to block s <= b makes the blocks s .. b one level deeper */
    int *bdepth = xcalloc(nb + 1, sizeof(int));
    for (int b = 0; b < nb; b++)
        for (int s = 0; s < blk[b].nsucc; s++)
            if (blk[b].succ[s] <= b) for (int x = blk[b].succ[s]; x <= b; x++) if (bdepth[x] < 3) bdepth[x]++;
    /* intervals */
    interval_t *iv = xcalloc(nv + 1, sizeof(interval_t));
    for (int v = 0; v < nv; v++) { iv[v].vreg = v; iv[v].start = 1 << 30; iv[v].end = -1; iv[v].reg = -1; iv[v].slot = -1; }
#define TOUCH(v, p) do { if ((p) < iv[v].start) iv[v].start = (p); if ((p) > iv[v].end) iv[v].end = (p); } while (0)
    for (int k = 0; k < ni; k++) {
        int u[64], d[8];
        int nu = ir_uses(ins[k], u, 64), nd = ir_defs(ins[k], d, 8);
        int wk = 1 << (2 * bdepth[blk_of[k]]);
        for (int j = 0; j < nu; j++) { TOUCH(u[j], k); iv[u[j]].w += wk; }
        for (int j = 0; j < nd; j++) { iv[d[j]].w += wk; TOUCH(d[j], k); if (ins[k]->op == IR_CALL || ins[k]->op == IR_ASM) iv[d[j]].multidef = true; }
        if (ins[k]->op == IR_MEMCPY || ins[k]->op == IR_MEMZERO || ins[k]->op == IR_ASM) for (int j = 0; j < nu; j++) TOUCH(u[j], k + 1);
    }
    for (int b = 0; b < nb; b++)
        for (int v = 0; v < nv; v++) {
            if (bit_get(lin[b], v)) TOUCH(v, blk[b].first);
            if (bit_get(lout[b], v)) TOUCH(v, blk[b].last);
        }
    /* calls */
    int ncl = 0;
    int *cl = xcalloc(ni + 1, sizeof(int));
    for (int k = 0; k < ni; k++)
        if (ins[k]->op == IR_CALL || ins[k]->op == IR_MEMCPY || ins[k]->op == IR_MEMZERO || ins[k]->op == IR_ASM) cl[ncl++] = k;
    int nlive = 0;
    interval_t *live = xcalloc(nv + 1, sizeof(interval_t));
    for (int v = 0; v < nv; v++) {
        if (iv[v].end < 0) continue;
        for (int c = 0; c < ncl; c++) if (iv[v].start < cl[c] && iv[v].end > cl[c]) { iv[v].cross = true; break; }
        live[nlive++] = iv[v];
    }
    qsort(live, nlive, sizeof(interval_t), cmp_interval);

    /* linear scan */
    interval_t **active = xcalloc(NALLOC + 1, sizeof(interval_t *));
    int nact = 0;
    bool regbusy[NREGS] = { false };
    for (int x = 0; x < nlive; x++) {
        interval_t *cur = &live[x];
        for (int a = 0; a < nact;) {
            interval_t *p = active[a];
            if (p->end < cur->start || (p->end == cur->start && !cur->multidef && !p->multidef)) {
                regbusy[p->reg] = false;
                active[a] = active[--nact];
            } else a++;
        }
        int pick = -1;
        for (int r = 0; r < NALLOC && pick < 0; r++) {
            int pr = alloc_regs[r];
            if (regbusy[pr]) continue;
            if (cur->cross && pr < FIRST_CALLEE) continue;
            pick = pr;
        }
        if (pick < 0) {
            /* spill the interval (cur, or an active one whose register fits) that is cheapest to keep in memory; the one that ends last if the costs are equal */
            int best = -1;
            for (int a = 0; a < nact; a++) {
                if (cur->cross && active[a]->reg < FIRST_CALLEE) continue;
                if (best < 0 || active[a]->w < active[best]->w || (active[a]->w == active[best]->w && active[a]->end > active[best]->end)) best = a;
            }
            if (best >= 0 && (active[best]->w < cur->w || (active[best]->w == cur->w && active[best]->end > cur->end))) {
                interval_t *v = active[best];
                pick = v->reg;
                v->reg = -1;
                v->slot = ir_new_slot(f, 2, 2); f->slots[v->slot].used = true;
                iv[v->vreg].reg = -1; iv[v->vreg].slot = v->slot;
                active[best] = active[--nact];
            } else {
                cur->slot = ir_new_slot(f, 2, 2); f->slots[cur->slot].used = true;
                iv[cur->vreg].slot = cur->slot;
                continue;
            }
        }
        cur->reg = pick;
        iv[cur->vreg].reg = pick;
        regbusy[pick] = true;
        active[nact++] = cur;
        if (pick >= FIRST_CALLEE) callee_used |= 1u << pick;
    }
    *out_iv = iv;
    *out_n = nv;
    for (int b = 0; b < nb; b++) { free(use[b]); free(def[b]); free(lin[b]); free(lout[b]); }
    free(use); free(def); free(lin); free(lout); free(blk); free(blk_of); free(lblk); free(cl); free(live); free(active); free(ins);
}

/* ------------------------------------------------------------------ emission */
static const char *rname(int r)
{
    static char t[16][4];
    if (r == 15) return "sp";
    if (!t[r][0]) snprintf(t[r], sizeof t[r], "r%d", r);
    return t[r];
}

static int slot_offset(int slot)
{
    slot_t *s = &F->slots[slot];
    if (s->is_param) return frame_size + saved_bytes + 2 + s->param_off;
    return F->maxout + s->off;
}
static char *mem_slot(int slot, int off)
{
    int o = slot_offset(slot) + off;
    if (o == 0) return xstrdup("[sp]");
    return xsprintf("[sp%+d]", o);
}

/* where does a vreg live? */
static int vr(int v) { return vreg_reg[v]; }
static bool vspilled(int v) { return vreg_reg[v] < 0; }
static char *vmem(int v) { return mem_slot(vreg_slot[v], 0); }

/* source operand text for an ALU source */
static char *srcs(int v, bool isk, int32_t k)
{
    if (isk) return xsprintf("#%d", k);
    if (!vspilled(v)) return xstrdup(rname(vr(v)));
    return vmem(v);
}
/* make sure vreg v is in a register; use `tmp` if spilled. returns register number */
static int ensure_reg(int v, int tmp)
{
    if (!vspilled(v)) return vr(v);
    fprintf(O, "\tmov %s,%s\n", rname(tmp), vmem(v));
    return tmp;
}
static void emit_label_name(int l) { fprintf(O, ".LF%d_%d:\n", fn_serial, l); }
static char *lbl(int l) { return xsprintf(".LF%d_%d", fn_serial, l); }

/* store register `r` into vreg v's home */
static void store_to_vreg(int v, int r)
{
    if (v < 0) return;
    if (!vspilled(v)) { if (vr(v) != r) fprintf(O, "\tmov %s,%s\n", rname(vr(v)), rname(r)); }
    else fprintf(O, "\tst %s,%s\n", rname(r), vmem(v));
}
static int dst_reg(int v) { return vspilled(v) ? 0 : vr(v); }
static void finish_dst(int v) { if (vspilled(v)) fprintf(O, "\tst r0,%s\n", vmem(v)); }

static const char *ccname(int cc)
{
    static const char *n[] = { "eq", "ne", "lt", "ge", "gt", "le", "lo", "hs", "hi", "ls" };
    return n[cc];
}
static void sym_off(char *buf, size_t n, const char *sym, int off)
{
    if (off) snprintf(buf, n, "%s%+d", sym, off); else snprintf(buf, n, "%s", sym);
}
static char *mem_reg(int reg, int off)
{
    if (off == 0) return xsprintf("[%s]", rname(reg));
    return xsprintf("[%s%+d]", rname(reg), off);
}
/* [Rb + symbol + off]: the address of an array element, base register = the scaled index (-O2) */
static char *mem_reg_sym(int reg, const char *sym, int off)
{
    if (!sym) return mem_reg(reg, off);
    if (off == 0) return xsprintf("[%s+%s]", rname(reg), sym);
    return xsprintf("[%s+%s%+d]", rname(reg), sym, off);
}

/* operand b of an ALU instruction or a compare: a register, an immediate, a spill slot or (-O2) a word in memory */
static char *bsrc(ir_t *i)
{
    char loc[96];
    switch (i->bmem) {
    case 1: sym_off(loc, sizeof loc, i->sym, i->imm); return xsprintf("[%s]", loc);
    case 2: return mem_slot(i->slot, i->imm);
    case 3: return mem_reg_sym(ensure_reg(i->b, 1), i->sym, i->imm);
    }
    return srcs(i->b, i->bimm, i->k);
}

static void gen_binop(ir_t *i)
{
    const char *mn;
    bool comm = false;
    switch (i->op) {
    case IR_ADD: mn = "add"; comm = true; break; case IR_SUB: mn = "sub"; break;
    case IR_AND: mn = "and"; comm = true; break; case IR_OR: mn = "or"; comm = true; break; case IR_XOR: mn = "xor"; comm = true; break;
    case IR_SHL: mn = "shl"; break; case IR_SHR: mn = "shr"; break; case IR_SAR: mn = "sar"; break;
    default: die("internal error: gen_binop");
    }
    int d = dst_reg(i->dst);
    char *A = srcs(i->a, false, 0);
    char *B = bsrc(i);
    bool a_is_d = !vspilled(i->a) && vr(i->a) == d && !vspilled(i->dst);
    bool b_is_d = !i->bimm && !i->bmem && !vspilled(i->b) && vr(i->b) == d && !vspilled(i->dst);
    if (i->bmem == 3 && !a_is_d && !vspilled(i->b) && vr(i->b) == d) {      /* the base register is the destination: work in r0 */
        fprintf(O, "\tmov r0,%s\n\t%s r0,%s\n\tmov %s,r0\n", A, mn, B, rname(d));
        finish_dst(i->dst);
        return;
    }
    bool shift = i->op == IR_SHL || i->op == IR_SHR || i->op == IR_SAR;
    if (a_is_d) fprintf(O, "\t%s %s,%s\n", mn, rname(d), B);
    else if (b_is_d) {
        if (comm) fprintf(O, "\t%s %s,%s\n", mn, rname(d), A);
        else if (i->op == IR_SUB && opt_level >= 2) fprintf(O, "\tneg %s\n\tadd %s,%s\n", rname(d), rname(d), A);       /* d = a - d */
        else { fprintf(O, "\tmov r0,%s\n\t%s r0,%s\n\tmov %s,r0\n", A, mn, B, rname(d)); }
    } else {
        fprintf(O, "\tmov %s,%s\n\t%s %s,%s\n", rname(d), A, mn, rname(d), B);
    }
    (void)shift;
    finish_dst(i->dst);
}

static void gen_muldiv(ir_t *i)
{
    const char *mn;
    switch (i->op) {
    case IR_MUL: mn = "mul"; break; case IR_DIV: mn = "div"; break; case IR_UDIV: mn = "divu"; break;
    case IR_MOD: mn = "mod"; break; default: mn = "modu"; break;
    }
    /* -O2: rd may be any register, so compute in the destination itself unless it holds only the second operand */
    if (opt_level >= 2 && !vspilled(i->dst)) {
        int d = vr(i->dst), x = i->a, y = i->b;
        bool y_is_d = !i->bimm && !vspilled(y) && vr(y) == d;
        if (y_is_d && i->op == IR_MUL) { x = i->b; y = i->a; y_is_d = !vspilled(y) && vr(y) == d; }
        bool x_is_d = !vspilled(x) && vr(x) == d;
        if (x_is_d || !y_is_d) {
            if (!x_is_d) fprintf(O, "\tmov %s,%s\n", rname(d), srcs(x, false, 0));
            int r = 1;
            if (i->bimm) fprintf(O, "\tmov r1,#%d\n", i->k);
            else if (vspilled(y)) fprintf(O, "\tmov r1,%s\n", vmem(y));
            else r = vr(y);
            fprintf(O, "\t%s %s,%s\n", mn, rname(d), rname(r));
            return;
        }
    }
    /* b must be a register; compute in r0 always (a in r0, b in a register other than r0) */
    char *A = srcs(i->a, false, 0);
    fprintf(O, "\tmov r0,%s\n", A);
    int rb;
    if (i->bimm) { fprintf(O, "\tmov r1,#%d\n", i->k); rb = 1; }
    else if (vspilled(i->b)) { fprintf(O, "\tmov r1,%s\n", vmem(i->b)); rb = 1; }
    else rb = vr(i->b);
    fprintf(O, "\t%s r0,%s\n", mn, rname(rb));
    store_to_vreg(i->dst, 0);
}

static void gen_cmp(ir_t *i)
{
    int ra = ensure_reg(i->a, 0);
    char *B = bsrc(i);
    fprintf(O, "\tcmp %s,%s\n", rname(ra), B);
}

static void gen_load(ir_t *i)
{
    int d = dst_reg(i->dst);
    const char *mn = i->size == 2 ? "mov" : i->sign ? "ldbs" : "ldb";
    char loc[96];
    switch (i->op) {
    case IR_LOAD: {
        int base = ensure_reg(i->a, 1);
        char *m = mem_reg_sym(base, i->sym, i->imm);
        fprintf(O, "\t%s %s,%s%s\n", mn, rname(d), m, i->post ? "+" : "");
        if (i->post && vspilled(i->a)) fprintf(O, "\tst r1,%s\n", vmem(i->a));      /* the advanced pointer goes back to its slot */
        break;
    }
    case IR_LOADSYM:
        sym_off(loc, sizeof loc, i->sym, i->imm);
        fprintf(O, "\t%s %s,[%s]\n", mn, rname(d), loc);
        break;
    default:
        fprintf(O, "\t%s %s,%s\n", mn, rname(d), mem_slot(i->slot, i->imm));
        break;
    }
    finish_dst(i->dst);
}

static void gen_store(ir_t *i)
{
    const char *mn = i->size == 2 ? "st" : "stb";
    int vr_;
    if (i->bimm) { fprintf(O, "\tmov r0,#%d\n", i->k); vr_ = 0; }
    else vr_ = ensure_reg(i->b, 0);
    char loc[96];
    switch (i->op) {
    case IR_STORE: {
        int base = ensure_reg(i->a, 1);
        fprintf(O, "\t%s %s,%s%s\n", mn, rname(vr_), mem_reg_sym(base, i->sym, i->imm), i->post ? "+" : "");
        if (i->post && vspilled(i->a)) fprintf(O, "\tst r1,%s\n", vmem(i->a));
        break;
    }
    case IR_STORESYM:
        sym_off(loc, sizeof loc, i->sym, i->imm);
        fprintf(O, "\t%s %s,[%s]\n", mn, rname(vr_), loc);
        break;
    default:
        fprintf(O, "\t%s %s,%s\n", mn, rname(vr_), mem_slot(i->slot, i->imm));
        break;
    }
}

static void gen_call(ir_t *i)
{
    for (int k = 0; k < i->nargs; k++) {
        arg_t *a = &i->args[k];
        char *dst = k == 0 ? xstrdup("[sp]") : xsprintf("[sp+%d]", 2 * k);
        if (a->k) { fprintf(O, "\tmov r0,#%d\n\tst r0,%s\n", a->kv, dst); }
        else if (vspilled(a->v)) { fprintf(O, "\tmov r0,%s\n\tst r0,%s\n", vmem(a->v), dst); }
        else fprintf(O, "\tst %s,%s\n", rname(vr(a->v)), dst);
    }
    if (i->sym) fprintf(O, "\tcall %s\n", i->sym);
    else if (vspilled(i->a)) fprintf(O, "\tmov r0,%s\n\tcall r0\n", vmem(i->a));
    else fprintf(O, "\tcall %s\n", rname(vr(i->a)));
    if (i->dst >= 0) {
        if (i->dst2 >= 0) {
            /* avoid clobbering r1 when dst lives in r1 (never: r1 is not allocatable) */
            store_to_vreg(i->dst, 0);
            store_to_vreg(i->dst2, 1);
        } else store_to_vreg(i->dst, 0);
    }
}

static void gen_memop(ir_t *i)
{
    /* clobbers r0-r3; operands live in callee-saved regs or memory (guaranteed by allocation) */
    int n = i->imm;
    if (i->op == IR_MEMZERO) {
        fprintf(O, "\tmov r1,%s\n", srcs(i->a, false, 0));
        fprintf(O, "\tclr r0\n");
        if (n <= 16) {
            for (int o = 0; o + 1 < n; o += 2) fprintf(O, "\tst r0,[r1]+\n");
            if (n & 1) fprintf(O, "\tstb r0,[r1]\n");
        } else {
            int lbl_ = ir_new_label();
            fprintf(O, "\tmov r2,#%d\n.LM%d_%d:\n\tst r0,[r1]+\n\tdec r2\n\tbne .LM%d_%d\n", n / 2, fn_serial, lbl_, fn_serial, lbl_);
            if (n & 1) fprintf(O, "\tstb r0,[r1]\n");
        }
        return;
    }
    fprintf(O, "\tmov r1,%s\n\tmov r2,%s\n", srcs(i->a, false, 0), srcs(i->b, false, 0));   /* r1=dst r2=src */
    if (n <= 12 && !(n & 1)) {
        for (int o = 0; o < n; o += 2) fprintf(O, "\tmov r0,[r2]+\n\tst r0,[r1]+\n");
    } else {
        int lbl_ = ir_new_label();
        if (n / 2) fprintf(O, "\tmov r3,#%d\n.LM%d_%d:\n\tmov r0,[r2]+\n\tst r0,[r1]+\n\tdec r3\n\tbne .LM%d_%d\n", n / 2, fn_serial, lbl_, fn_serial, lbl_);
        if (n & 1) fprintf(O, "\tldb r0,[r2]\n\tstb r0,[r1]\n");
    }
}

static void gen_asm(ir_t *i)
{
    /* load inputs into their scratch registers */
    for (int k = 0; k < i->nops; k++) {
        asmop_t *p = &i->ops[k];
        if (p->kind == 'r' && (!p->out || p->rw) && p->vreg >= 0) {
            char *s = srcs(p->vreg, false, 0);
            fprintf(O, "\tmov %s,%s\n", rname(p->reg), s);
        }
        if (p->kind == 'm' && p->base >= 0) fprintf(O, "\tmov %s,%s\n", rname(p->reg), srcs(p->base, false, 0));
    }
    /* expand the template */
    buf_t b = {0};
    for (const char *t = i->text; *t; t++) {
        if (*t == '%') {
            t++;
            if (*t == '%') { buf_put8(&b, '%'); continue; }
            if (isdigit((unsigned char)*t)) {
                int n = *t - '0';
                if (n >= i->nops) die("asm: operand %%%d out of range", n);
                asmop_t *p = &i->ops[n];
                char tmp[128];
                switch (p->kind) {
                case 'r': snprintf(tmp, sizeof tmp, "%s", rname(p->reg)); break;
                case 'i': snprintf(tmp, sizeof tmp, "#%d", p->kv); break;
                default:
                    if (p->base >= 0) snprintf(tmp, sizeof tmp, "[%s%+d]", rname(p->reg), p->off);
                    else if (p->sym) { if (p->off) snprintf(tmp, sizeof tmp, "[%s%+d]", p->sym, p->off); else snprintf(tmp, sizeof tmp, "[%s]", p->sym); }
                    else snprintf(tmp, sizeof tmp, "%s", mem_slot(p->slot, p->off));
                }
                buf_put(&b, tmp, strlen(tmp));
                continue;
            }
            buf_put8(&b, '%'); buf_put8(&b, *t);
            continue;
        }
        buf_put8(&b, *t);
    }
    buf_put8(&b, 0);
    /* emit line by line (template may contain \n or ;-separated statements: pass verbatim) */
    char *s = (char *)b.p;
    fprintf(O, "\t; inline asm\n");
    char *line = s;
    for (;;) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        char *t = line;
        while (*t == ' ' || *t == '\t') t++;
        if (*t) {
            /* a label at the start of the line must not be indented in a way the assembler dislikes; it is fine */
            fprintf(O, "\t%s\n", t);
        }
        if (!nl) break;
        line = nl + 1;
    }
    for (int k = 0; k < i->nops; k++) {
        asmop_t *p = &i->ops[k];
        if (p->kind == 'r' && p->out) store_to_vreg(p->outv, p->reg);
    }
}

static void gen_instr(ir_t *i)
{
    char loc[96];
    switch (i->op) {
    case IR_NOP: break;
    case IR_LABEL: emit_label_name(i->label); break;
    case IR_CONST: {
        int d = dst_reg(i->dst);
        fprintf(O, "\tmov %s,#%d\n", rname(d), i->k);
        finish_dst(i->dst);
        break;
    }
    case IR_MOV: {
        if (!vspilled(i->dst)) {
            char *s = srcs(i->a, false, 0);
            if (!(!vspilled(i->a) && vr(i->a) == vr(i->dst))) fprintf(O, "\tmov %s,%s\n", rname(vr(i->dst)), s);
        } else {
            if (!vspilled(i->a)) fprintf(O, "\tst %s,%s\n", rname(vr(i->a)), vmem(i->dst));
            else fprintf(O, "\tmov r0,%s\n\tst r0,%s\n", vmem(i->a), vmem(i->dst));
        }
        break;
    }
    case IR_ADDRSYM: {
        int d = dst_reg(i->dst);
        sym_off(loc, sizeof loc, i->sym, i->imm);
        fprintf(O, "\tmov %s,#%s\n", rname(d), loc);
        finish_dst(i->dst);
        break;
    }
    case IR_ADDRFRM: {
        int d = dst_reg(i->dst);
        fprintf(O, "\tlea %s,%s\n", rname(d), mem_slot(i->slot, i->imm));
        finish_dst(i->dst);
        break;
    }
    case IR_LOAD: case IR_LOADSYM: case IR_LOADFRM: gen_load(i); break;
    case IR_STORE: case IR_STORESYM: case IR_STOREFRM: gen_store(i); break;
    case IR_ADD: case IR_SUB: case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SHR: case IR_SAR: gen_binop(i); break;
    case IR_MUL: case IR_DIV: case IR_UDIV: case IR_MOD: case IR_UMOD: gen_muldiv(i); break;
    case IR_NEG: case IR_NOT: case IR_SXT: case IR_ZXT: {
        const char *mn = i->op == IR_NEG ? "neg" : i->op == IR_NOT ? "not" : i->op == IR_SXT ? "sxt" : "zxt";
        int d = dst_reg(i->dst);
        char *A = srcs(i->a, false, 0);
        if (!(!vspilled(i->a) && vr(i->a) == d && !vspilled(i->dst))) fprintf(O, "\tmov %s,%s\n", rname(d), A);
        fprintf(O, "\t%s %s\n", mn, rname(d));
        finish_dst(i->dst);
        break;
    }
    case IR_SET: {
        gen_cmp(i);
        int d = dst_reg(i->dst);
        fprintf(O, "\tset%s %s\n", ccname(i->cc), rname(d));
        finish_dst(i->dst);
        break;
    }
    case IR_BR:
        gen_cmp(i);
        fprintf(O, "\tb%s %s\n", ccname(i->cc), lbl(i->label));
        break;
    case IR_JMP: fprintf(O, "\tbra %s\n", lbl(i->label)); break;
    case IR_CALL: gen_call(i); break;
    case IR_RET: {
        for (int k = 0; k < i->nargs; k++) {
            char *s = srcs(i->args[k].v, i->args[k].k, i->args[k].kv);
            fprintf(O, "\tmov r%d,%s\n", k, s);
        }
        if (i != last_ir) fprintf(O, "\tbra .LF%d_ret\n", fn_serial);
        break;
    }
    case IR_MEMCPY: case IR_MEMZERO: gen_memop(i); break;
    case IR_ASM: gen_asm(i); break;
    default: die("internal error: codegen of IR op %s", ir_op_name(i->op));
    }
}

void cg_function(ir_func_t *f, FILE *out)
{
    F = f; O = out;
    fn_serial++;
    callee_used = 0;
    interval_t *iv; int nv;
    allocate_registers(f, &iv, &nv);
    vreg_reg = xmalloc(sizeof(int) * (nv + 1));
    vreg_slot = xmalloc(sizeof(int) * (nv + 1));
    for (int v = 0; v < nv; v++) { vreg_reg[v] = iv[v].end < 0 ? 0 : iv[v].reg; vreg_slot[v] = iv[v].slot; }
    /* unused (never touched) vregs are mapped to r0 harmlessly */

    /* frame layout */
    int off = 0;
    for (int s = 0; s < f->nslots; s++) {
        slot_t *sl = &f->slots[s];
        if (sl->is_param) continue;
        int al = sl->align < 2 ? 2 : sl->align;
        off = (off + al - 1) / al * al;
        sl->off = off;
        off += sl->size;
    }
    /* the outgoing argument area: only the calls that are still there need it (inlining removes calls, but not their share of maxout) */
    if (opt_level >= 2) {
        f->maxout = 0;
        for (ir_t *i = f->head; i; i = i->next) if (i->op == IR_CALL && i->nargs * 2 > f->maxout) f->maxout = i->nargs * 2;
    }
    frame_size = f->maxout + ((off + 1) & ~1);
    if (frame_size & 1) frame_size++;
    if (f->is_naked) { frame_size = 0; callee_used = 0; }          /* naked: no prologue/epilogue, body is asm only */
    unsigned mask = f->is_interrupt ? 0x7FFF : callee_used;
    int nsaved = 0;
    for (int r = 0; r < 15; r++) if (mask & (1u << r)) nsaved++;
    saved_bytes = nsaved * 2;

    /* header */
    if (f->section) fprintf(out, "\t.section %s,\"x\"\n", f->section); else fprintf(out, "\t.text\n");
    fprintf(out, "\t.align 2\n");
    if (!f->is_static) fprintf(out, "\t.global %s\n", f->name);
    fprintf(out, "%s:\n", f->name);
    if (mask) fprintf(out, "\tpushm #0x%04X\n", mask);
    if (frame_size) fprintf(out, "\tsub sp,#%d\n", frame_size);
    last_ir = f->tail;
    for (ir_t *i = f->head; i; i = i->next) gen_instr(i);
    fprintf(out, ".LF%d_ret:\n", fn_serial);
    if (f->is_naked) { free(vreg_reg); free(vreg_slot); free(iv); return; }
    if (frame_size) fprintf(out, "\tadd sp,#%d\n", frame_size);
    if (mask) fprintf(out, "\tpopm #0x%04X\n", mask);
    fprintf(out, f->is_interrupt ? "\treti\n" : "\tret\n");
    free(vreg_reg); free(vreg_slot); free(iv);
}

/* ------------------------------------------------------------------ data */
void cg_global(obj_t *v, FILE *out)
{
    type_t *t = v->ty;
    int size = t->size;
    if (size <= 0) size = 0;
    bool init = v->has_init;
    if (!init) {
        if (v->is_static) {
            fprintf(out, "\t.lcomm %s,%d,%d\n", v->asmname, size ? size : 1, t->align < 1 ? 1 : t->align);
        } else if (v->section) {
            fprintf(out, "\t.section %s,\"wb\"\n\t.align %d\n\t.global %s\n%s:\n\t.space %d\n", v->section, t->align < 1 ? 1 : t->align, v->asmname, v->asmname, size);
        } else {
            fprintf(out, "\t.comm %s,%d,%d\n", v->asmname, size ? size : 1, t->align < 1 ? 1 : t->align);
        }
        return;
    }
    if (v->section) fprintf(out, "\t.section %s,\"w\"\n", v->section); else fprintf(out, "\t.data\n");
    fprintf(out, "\t.align %d\n", t->align < 1 ? 1 : t->align);
    if (!v->is_static) fprintf(out, "\t.global %s\n", v->asmname);
    fprintf(out, "%s:\n", v->asmname);
    int pos = 0;
    for (init_item_t *it = v->init; it; it = it->next) {
        if (it->offset > pos) { fprintf(out, "\t.space %d\n", it->offset - pos); pos = it->offset; }
        if (it->sym) {
            if (it->sym_off) fprintf(out, "\t.word %s%+lld\n", it->sym, (long long)it->sym_off); else fprintf(out, "\t.word %s\n", it->sym);
            pos += 2;
        } else if (it->size == 1) { fprintf(out, "\t.byte %d\n", (int)(it->val & 0xFF)); pos += 1; }
        else if (it->size == 2) { fprintf(out, "\t.word %d\n", (int)(it->val & 0xFFFF)); pos += 2; }
        else fprintf(out, "\t.space %d\n", it->size), pos += it->size;
    }
    if (size > pos) fprintf(out, "\t.space %d\n", size - pos);
}

void cg_strings(FILE *out)
{
    if (!strlits) return;
    fprintf(out, "\t.rodata\n");
    for (strlit_t *s = strlits; s; s = s->next) {
        if (s->len > 2) fprintf(out, "\t.align 2\n");          /* a string of some length starts on an even address: strcpy / strcmp (lib/strasm.s) go a word at a time then */
        fprintf(out, "%s:\n", s->label);
        for (int i = 0; i < s->len; i += 16) {
            fprintf(out, "\t.byte ");
            for (int j = i; j < i + 16 && j < s->len; j++) fprintf(out, "%s%d", j > i ? "," : "", (unsigned char)s->data[j]);
            fputc('\n', out);
        }
    }
}
