/* ============================================================
 * YSD9000_poc  src/cc/ir.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* ysd-cc: IR utilities and textual dump (-emit-ir) */
#include "ir.h"

static int label_ctr = 100000;
int ir_new_label(void) { return ++label_ctr; }

ir_t *ir_new(int op)
{
    ir_t *i = xcalloc(1, sizeof *i);
    i->op = op; i->dst = i->dst2 = i->a = i->b = -1; i->size = 2; i->label = i->label2 = -1; i->slot = -1;
    return i;
}
void ir_append(ir_func_t *f, ir_t *i)
{
    i->prev = f->tail; i->next = NULL;
    if (f->tail) f->tail->next = i; else f->head = i;
    f->tail = i;
}
void ir_insert_before(ir_func_t *f, ir_t *pos, ir_t *i)
{
    if (!pos) { ir_append(f, i); return; }
    i->next = pos; i->prev = pos->prev;
    if (pos->prev) pos->prev->next = i; else f->head = i;
    pos->prev = i;
}
void ir_remove(ir_func_t *f, ir_t *i)
{
    if (i->prev) i->prev->next = i->next; else f->head = i->next;
    if (i->next) i->next->prev = i->prev; else f->tail = i->prev;
}
int ir_new_vreg(ir_func_t *f) { return f->nvregs++; }
int ir_new_slot(ir_func_t *f, int size, int align)
{
    if (f->nslots == f->capslots) { f->capslots = f->capslots ? f->capslots * 2 : 16; f->slots = xrealloc(f->slots, sizeof(slot_t) * f->capslots); }
    slot_t *s = &f->slots[f->nslots];
    memset(s, 0, sizeof *s);
    s->size = size; s->align = align < 2 ? 2 : align;
    return f->nslots++;
}

static const char *opn[IR_NOPS] = {
    "nop", "const", "mov", "addrsym", "addrfrm", "load", "loadsym", "loadfrm", "store", "storesym", "storefrm",
    "add", "sub", "and", "or", "xor", "shl", "shr", "sar", "mul", "div", "udiv", "mod", "umod",
    "neg", "not", "sxt", "zxt", "set", "br", "jmp", "label", "call", "ret", "memcpy", "memzero", "asm"
};
const char *ir_op_name(int op) { return opn[op]; }
static const char *ccn[] = { "eq", "ne", "lt", "ge", "gt", "le", "lo", "hs", "hi", "ls" };
const char *ir_cc_name(int cc) { return ccn[cc]; }
int ir_cc_invert(int cc)
{
    static const int inv[] = { C_NE, C_EQ, C_GE, C_LT, C_LE, C_GT, C_HS, C_LO, C_LS, C_HI };
    return inv[cc];
}
int ir_cc_swap(int cc)
{
    static const int sw[] = { C_EQ, C_NE, C_GT, C_LE, C_LT, C_GE, C_HI, C_LS, C_LO, C_HS };
    return sw[cc];
}

bool ir_is_branch(const ir_t *i) { return i->op == IR_BR || i->op == IR_JMP || i->op == IR_RET; }

bool ir_has_side_effect(const ir_t *i)
{
    switch (i->op) {
    case IR_STORE: case IR_STORESYM: case IR_STOREFRM: case IR_BR: case IR_JMP: case IR_LABEL: case IR_CALL:
    case IR_RET: case IR_MEMCPY: case IR_MEMZERO: case IR_ASM:
        return true;
    case IR_LOAD: case IR_LOADSYM: case IR_LOADFRM:
        return i->vol;
    case IR_DIV: case IR_UDIV: case IR_MOD: case IR_UMOD:
        return false;
    default: return false;
    }
}

int ir_uses(const ir_t *i, int *o, int max)
{
    int n = 0;
#define U(v) do { if ((v) >= 0 && n < max) o[n++] = (v); } while (0)
    switch (i->op) {
    case IR_MOV: case IR_NEG: case IR_NOT: case IR_SXT: case IR_ZXT: U(i->a); break;
    case IR_LOAD: U(i->a); break;
    case IR_STORE: U(i->a); if (!i->bimm) U(i->b); break;
    case IR_STORESYM: case IR_STOREFRM: if (!i->bimm) U(i->b); break;
    case IR_ADD: case IR_SUB: case IR_AND: case IR_OR: case IR_XOR: case IR_SHL: case IR_SHR: case IR_SAR:
    case IR_MUL: case IR_DIV: case IR_UDIV: case IR_MOD: case IR_UMOD: case IR_SET: case IR_BR:
        U(i->a); if (!i->bimm) U(i->b); break;
    case IR_CALL:
        if (!i->sym) U(i->a);
        for (int k = 0; k < i->nargs; k++) if (!i->args[k].k) U(i->args[k].v);
        break;
    case IR_RET: for (int k = 0; k < i->nargs; k++) if (!i->args[k].k) U(i->args[k].v); break;
    case IR_MEMCPY: U(i->a); U(i->b); break;
    case IR_MEMZERO: U(i->a); break;
    case IR_ASM:
        for (int k = 0; k < i->nops; k++) {
            asmop_t *p = &i->ops[k];
            if (p->kind == 'r' && (!p->out || p->rw)) U(p->vreg);
            if (p->kind == 'm' && p->base >= 0) U(p->base);
        }
        break;
    default: break;
    }
#undef U
    return n;
}

int ir_defs(const ir_t *i, int *o, int max)
{
    int n = 0;
    if (i->op == IR_ASM) {
        for (int k = 0; k < i->nops; k++) if (i->ops[k].kind == 'r' && i->ops[k].out && n < max) o[n++] = i->ops[k].outv;
        return n;
    }
    if (i->dst >= 0 && n < max) o[n++] = i->dst;
    if (i->dst2 >= 0 && n < max) o[n++] = i->dst2;
    return n;
}

static void pv(FILE *o, int v) { if (v >= 0) fprintf(o, "v%d", v); else fprintf(o, "_"); }
static void pb(FILE *o, const ir_t *i)
{
    if (i->bimm) fprintf(o, "#%d", i->k);
    else if (i->bmem == 1) fprintf(o, "[%s%+d]", i->sym, i->imm);
    else if (i->bmem == 2) fprintf(o, "[slot%d%+d]", i->slot, i->imm);
    else if (i->bmem == 3) { fputc('[', o); pv(o, i->b); if (i->sym) fprintf(o, "+%s", i->sym); fprintf(o, "%+d]", i->imm); }
    else pv(o, i->b);
}

void ir_dump(ir_func_t *f, FILE *o)
{
    fprintf(o, "function %s  (vregs=%d slots=%d maxout=%d)\n", f->name, f->nvregs, f->nslots, f->maxout);
    for (ir_t *i = f->head; i; i = i->next) {
        if (i->op == IR_LABEL) { fprintf(o, "L%d:\n", i->label); continue; }
        fprintf(o, "    ");
        switch (i->op) {
        case IR_CONST: pv(o, i->dst); fprintf(o, " = const %d\n", i->k); break;
        case IR_MOV: case IR_NEG: case IR_NOT: case IR_SXT: case IR_ZXT:
            pv(o, i->dst); fprintf(o, " = %s ", ir_op_name(i->op)); pv(o, i->a); fputc('\n', o); break;
        case IR_ADDRSYM: pv(o, i->dst); fprintf(o, " = &%s%+d\n", i->sym, i->imm); break;
        case IR_ADDRFRM: pv(o, i->dst); fprintf(o, " = &slot%d%+d\n", i->slot, i->imm); break;
        case IR_LOAD: pv(o, i->dst); fprintf(o, " = load%d%s [", i->size, i->size == 1 ? (i->sign ? "s" : "u") : ""); pv(o, i->a); if (i->sym) fprintf(o, "+%s", i->sym); fprintf(o, "%+d]%s%s\n", i->imm, i->post ? "+" : "", i->vol ? " volatile" : ""); break;
        case IR_LOADSYM: pv(o, i->dst); fprintf(o, " = load%d%s [%s%+d]%s\n", i->size, i->size == 1 ? (i->sign ? "s" : "u") : "", i->sym, i->imm, i->vol ? " volatile" : ""); break;
        case IR_LOADFRM: pv(o, i->dst); fprintf(o, " = load%d%s [slot%d%+d]\n", i->size, i->size == 1 ? (i->sign ? "s" : "u") : "", i->slot, i->imm); break;
        case IR_STORE: fprintf(o, "store%d [", i->size); pv(o, i->a); if (i->sym) fprintf(o, "+%s", i->sym); fprintf(o, "%+d]%s = ", i->imm, i->post ? "+" : ""); pb(o, i); fputc('\n', o); break;
        case IR_STORESYM: fprintf(o, "store%d [%s%+d] = ", i->size, i->sym, i->imm); pb(o, i); fputc('\n', o); break;
        case IR_STOREFRM: fprintf(o, "store%d [slot%d%+d] = ", i->size, i->slot, i->imm); pb(o, i); fputc('\n', o); break;
        case IR_SET: pv(o, i->dst); fprintf(o, " = set%s ", ir_cc_name(i->cc)); pv(o, i->a); fputc(' ', o); pb(o, i); fputc('\n', o); break;
        case IR_BR: fprintf(o, "br%s ", ir_cc_name(i->cc)); pv(o, i->a); fputc(' ', o); pb(o, i); fprintf(o, " -> L%d\n", i->label); break;
        case IR_JMP: fprintf(o, "jmp L%d\n", i->label); break;
        case IR_CALL:
            if (i->dst >= 0) { pv(o, i->dst); if (i->dst2 >= 0) { fputc(',', o); pv(o, i->dst2); } fprintf(o, " = "); }
            fprintf(o, "call ");
            if (i->sym) fprintf(o, "%s", i->sym); else pv(o, i->a);
            fputc('(', o);
            for (int k = 0; k < i->nargs; k++) { if (k) fputc(',', o); if (i->args[k].k) fprintf(o, "#%d", i->args[k].kv); else pv(o, i->args[k].v); }
            fprintf(o, ")\n");
            break;
        case IR_RET:
            fprintf(o, "ret");
            for (int k = 0; k < i->nargs; k++) { fputc(k ? ',' : ' ', o); if (i->args[k].k) fprintf(o, "#%d", i->args[k].kv); else pv(o, i->args[k].v); }
            fputc('\n', o); break;
        case IR_MEMCPY: fprintf(o, "memcpy "); pv(o, i->a); fputc(' ', o); pv(o, i->b); fprintf(o, " %d\n", i->imm); break;
        case IR_MEMZERO: fprintf(o, "memzero "); pv(o, i->a); fprintf(o, " %d\n", i->imm); break;
        case IR_ASM: fprintf(o, "asm \"%s\"\n", i->text); break;
        default:
            pv(o, i->dst); fprintf(o, " = %s ", ir_op_name(i->op)); pv(o, i->a); fputc(' ', o); pb(o, i); fputc('\n', o);
        }
    }
}
