/* ============================================================
 * YSD9000_poc  src/cc/inline.c
 * Version : 0.1.0
 * Date    : 2026-10-18
 * History :
 *   0.1.0  2026-10-18  Initial release (-O2).
 * ============================================================ */
/* ysd-cc: inlining of small functions (-O2).
 *
 * With -O2 the functions of a translation unit are collected, optimised, and then the calls to small functions of the same unit
 * (and to functions that are called only once) are replaced by a copy of the callee's IR; the callers are optimised again, and the
 * code is generated at the end.  A static function that is no longer referenced is not emitted.
 *
 * What is inlined: a callee whose parameters are only read (the prologue loads them from the argument slots: each load becomes a
 * move from the argument of the call), that has no inline assembly, is neither an interrupt handler nor naked, and does not call
 * itself.  Its local slots become slots of the caller, its vregs and labels are renumbered, and every RET becomes a move of the
 * result and a jump to the end of the copy.
 */
#include "optint.h"

#define MAXQ 4096
#define SMALL 16                    /* instructions of a callee that may be inlined at all (its body without the parameter loads and the returns) */
#define ONCE  120                   /* a static function that is called once, up to this size */
#define CALLER_MAX 900              /* instructions: stop growing a caller beyond this */

static ir_func_t *q[MAXQ];
static int nq;
static bool keep_statics;           /* top level assembly may refer to anything */
static const char **refs;           /* symbols referred to by initialised data */
static int nrefs, caprefs;

void inline_note_ref(const char *sym)
{
    if (!sym) return;
    if (nrefs == caprefs) { caprefs = caprefs ? caprefs * 2 : 64; refs = xrealloc(refs, sizeof(char *) * caprefs); }
    refs[nrefs++] = sym;
}
void inline_note_asm(void) { keep_statics = true; }
void inline_add(ir_func_t *f)
{
    if (nq == MAXQ) die("too many functions in one translation unit for -O2");
    q[nq++] = f;
}

static int size_of(ir_func_t *f)
{
    int n = 0;
    for (ir_t *i = f->head; i; i = i->next) if (i->op != IR_LABEL && i->op != IR_NOP) n++;
    return n;
}

/* the instructions that are left of a callee when it is copied into a caller: no parameter loads (they become moves that the
   optimiser removes) and no returns */
static int body_size(ir_func_t *g)
{
    int n = 0;
    for (ir_t *i = g->head; i; i = i->next) {
        if (i->op == IR_LABEL || i->op == IR_NOP || i->op == IR_RET) continue;
        if (i->op == IR_LOADFRM && g->slots[i->slot].is_param) continue;
        n++;
    }
    return n;
}

static ir_func_t *find(const char *name)
{
    for (int k = 0; k < nq; k++) if (q[k] && !strcmp(q[k]->name, name)) return q[k];
    return NULL;
}

/* how many times is the function called or referred to (in the whole unit) */
static int count_refs(ir_func_t *g)
{
    int n = 0;
    for (int k = 0; k < nq; k++) {
        if (!q[k]) continue;
        for (ir_t *i = q[k]->head; i; i = i->next) {
            if (i->op == IR_CALL && i->sym && !strcmp(i->sym, g->name)) n++;
            else if (i->sym && i->op != IR_CALL && !strcmp(i->sym, g->name)) n += 1000;      /* its address is taken */
        }
    }
    for (int r = 0; r < nrefs; r++) if (!strcmp(refs[r], g->name)) n += 1000;
    return n;
}

/* is g a function that can be copied into a caller? */
static bool inlinable(ir_func_t *g)
{
    if (g->is_interrupt || g->is_naked || g->section) return false;
    for (ir_t *i = g->head; i; i = i->next) {
        if (i->op == IR_ASM) return false;
        if (i->op == IR_CALL && i->sym && !strcmp(i->sym, g->name)) return false;          /* recursive */
        if ((i->op == IR_LOADFRM || i->op == IR_STOREFRM || i->op == IR_ADDRFRM || i->bmem == 2) && i->slot >= 0 && g->slots[i->slot].is_param) {
            if (i->op != IR_LOADFRM || i->size != 2 || ((g->slots[i->slot].param_off + i->imm) & 1)) return false;
        }
        if (i->post) return false;
    }
    return true;
}

typedef struct { int from, to; } lmap_t;

static ir_t *copy_instr(ir_t *s, int vbase, int *slotmap, lmap_t *lm, int nlm)
{
    ir_t *d = xmalloc(sizeof *d);
    *d = *s;
    d->next = d->prev = NULL;
    if (d->dst >= 0) d->dst += vbase;
    if (d->dst2 >= 0) d->dst2 += vbase;
    if (d->a >= 0) d->a += vbase;
    if (d->b >= 0 && !d->bimm) d->b += vbase;
    if (d->slot >= 0 && (d->op == IR_LOADFRM || d->op == IR_STOREFRM || d->op == IR_ADDRFRM || d->bmem == 2)) d->slot = slotmap[d->slot];
    if (s->args) {
        d->args = xmalloc(sizeof(arg_t) * (s->nargs ? s->nargs : 1));
        for (int k = 0; k < s->nargs; k++) { d->args[k] = s->args[k]; if (!d->args[k].k) d->args[k].v += vbase; }
    }
    if (d->op == IR_LABEL || d->op == IR_JMP || d->op == IR_BR) {
        for (int k = 0; k < nlm; k++) if (lm[k].from == d->label) { d->label = lm[k].to; break; }
    }
    return d;
}

/* replace the call c (in f) by a copy of g */
static void inline_call(ir_func_t *f, ir_t *c, ir_func_t *g)
{
    int vbase = f->nvregs;
    f->nvregs += g->nvregs;
    int *slotmap = xmalloc(sizeof(int) * (g->nslots + 1));
    for (int s = 0; s < g->nslots; s++) {
        if (g->slots[s].is_param) { slotmap[s] = -1; continue; }
        int ns = ir_new_slot(f, g->slots[s].size, g->slots[s].align);
        f->slots[ns].used = g->slots[s].used;
        slotmap[s] = ns;
    }
    /* labels of the copy */
    int nlm = 0;
    for (ir_t *i = g->head; i; i = i->next) if (i->op == IR_LABEL) nlm++;
    lmap_t *lm = xmalloc(sizeof(lmap_t) * (nlm + 1));
    nlm = 0;
    for (ir_t *i = g->head; i; i = i->next) if (i->op == IR_LABEL) { lm[nlm].from = i->label; lm[nlm].to = ir_new_label(); nlm++; }
    int endl = ir_new_label();
    ir_t *last_real = NULL;
    for (ir_t *i = g->head; i; i = i->next) if (i->op != IR_LABEL && i->op != IR_NOP) last_real = i;
    for (ir_t *i = g->head; i; i = i->next) {
        if (i->op == IR_NOP) continue;
        if (i->op == IR_LOADFRM && g->slots[i->slot].is_param) {              /* a parameter: the argument of the call */
            int w = (g->slots[i->slot].param_off + i->imm) / 2;
            ir_t *m;
            if (w < c->nargs && c->args[w].k) { m = ir_new(IR_CONST); m->k = (int16_t)c->args[w].kv; }
            else if (w < c->nargs) { m = ir_new(IR_MOV); m->a = c->args[w].v; }
            else { m = ir_new(IR_CONST); m->k = 0; }
            m->dst = i->dst + vbase;
            ir_insert_before(f, c, m);
            continue;
        }
        if (i->op == IR_RET) {
            for (int k = 0; k < i->nargs && k < 2; k++) {
                int dv = k == 0 ? c->dst : c->dst2;
                if (dv < 0) continue;
                ir_t *m;
                if (i->args[k].k) { m = ir_new(IR_CONST); m->k = (int16_t)i->args[k].kv; }
                else { m = ir_new(IR_MOV); m->a = i->args[k].v + vbase; }
                m->dst = dv;
                ir_insert_before(f, c, m);
            }
            for (int k = i->nargs; k < 2; k++) {                  /* the caller expects a result that this return does not give: 0 */
                int dv = k == 0 ? c->dst : c->dst2;
                if (dv < 0) continue;
                ir_t *m = ir_new(IR_CONST); m->k = 0; m->dst = dv;
                ir_insert_before(f, c, m);
            }
            if (i != last_real) { ir_t *j = ir_new(IR_JMP); j->label = endl; ir_insert_before(f, c, j); }
            continue;
        }
        ir_insert_before(f, c, copy_instr(i, vbase, slotmap, lm, nlm));
    }
    ir_t *el = ir_new(IR_LABEL); el->label = endl;
    ir_insert_before(f, c, el);
    if (g->maxout > f->maxout) f->maxout = g->maxout;
    if (g->has_call) f->has_call = true;
    ir_remove(f, c);
    free(slotmap); free(lm);
}

static void emit_ir_dump(ir_func_t *f, const char *what, FILE *e) { fprintf(e, "---- %s (%s)\n", what, f->name); ir_dump(f, e); }

void inline_flush(FILE *out, bool dump_ir)
{
    for (int k = 0; k < nq; k++) opt_generic(q[k]);
    for (int round = 0; round < 3; round++) {
        bool any = false;
        for (int k = 0; k < nq; k++) {
            ir_func_t *f = q[k];
            if (!f || f->is_interrupt || f->is_naked) continue;
            int fsize = size_of(f);
            bool grew = false;
            for (ir_t *c = f->head; c; ) {
                ir_t *nx = c->next;
                if (c->op == IR_CALL && c->sym) {
                    ir_func_t *g = find(c->sym);
                    if (g && g != f && inlinable(g) && fsize < CALLER_MAX) {
                        int gs = size_of(g), bs = body_size(g);
                        /* a copy must not be bigger than the call it replaces (the arguments, the call, the result) by more than an instruction;
                           the programs of the system are in fixed areas, and the unit of a small function is a bad place to grow */
                        int call_cost = c->nargs + 1 + (c->dst >= 0 ? 1 : 0);
                        bool ok = bs <= SMALL && bs <= call_cost + 1;
                        if (!ok && g->is_static && gs <= ONCE && count_refs(g) == 1) ok = true;
                        if (ok) {
                            ir_t *after = nx;
                            inline_call(f, c, g);
                            fsize += gs;
                            grew = any = true;
                            nx = after;
                        }
                    }
                }
                c = nx;
            }
            if (grew) opt_generic(f);
        }
        if (!any) break;
    }
    for (int k = 0; k < nq; k++) opt_lower(q[k]);
    /* a static function that nobody refers to any more is not emitted (and neither is what only it referred to) */
    ir_func_t **keep = xcalloc(nq + 1, sizeof(ir_func_t *));
    int nk = nq;
    for (int k = 0; k < nq; k++) keep[k] = q[k];
    if (!keep_statics)
        for (bool again = true; again; ) {
            again = false;
            for (int k = 0; k < nq; k++) {
                ir_func_t *f = q[k];
                if (f && f->is_static && !f->is_interrupt && !f->section && count_refs(f) == 0) { q[k] = NULL; again = true; }
            }
        }
    for (int k = 0; k < nk; k++) {
        ir_func_t *f = q[k];                       /* (the order of the source is kept) */
        if (!f) continue;
        if (dump_ir) emit_ir_dump(f, "after optimisation and inlining", stderr);
        cg_function(f, out);
    }
    free(keep);
    nq = 0;
}
