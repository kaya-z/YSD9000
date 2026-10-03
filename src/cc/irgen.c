/* ============================================================
 * YSD9000_poc  src/cc/irgen.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* ysd-cc: AST -> IR.
 * Scalars that never have their address taken live in virtual registers; everything else lives in
 * frame slots.  32-bit `long` values are lowered to (lo, hi) pairs of 16-bit values here. */
#include "ir.h"

typedef struct { int v; bool k; int32_t kv; } opd_t;
typedef struct { opd_t lo, hi; } val_t;

enum { LV_REG, LV_MEM, LV_SYM, LV_FRM };
typedef struct {
    int kind;
    int v, v2;              /* LV_REG: lo/hi vregs ; LV_MEM: base vreg in v */
    int32_t off;
    char *sym;
    int slot;
    type_t *ty;
    bool vol;
} lv_t;

static ir_func_t *F;
static obj_t *curfn;
static int ret_label;

/* ---- operand helpers ---- */
static opd_t R(int v) { opd_t o = { v, false, 0 }; return o; }
static opd_t K(int32_t k) { opd_t o = { -1, true, (int16_t)k }; return o; }
static val_t V1(opd_t o) { val_t v = { o, K(0) }; return v; }
static val_t V2(opd_t lo, opd_t hi) { val_t v = { lo, hi }; return v; }
static int newv(void) { return ir_new_vreg(F); }
static ir_t *emit(int op) { ir_t *i = ir_new(op); ir_append(F, i); return i; }
static void emit_label(int l) { ir_t *i = emit(IR_LABEL); i->label = l; }
static void emit_jmp(int l) { ir_t *i = emit(IR_JMP); i->label = l; }

static int to_reg(opd_t o)
{
    if (!o.k) return o.v;
    int v = newv();
    ir_t *i = emit(IR_CONST);
    i->dst = v; i->k = o.kv;
    return v;
}
static opd_t mov_new(opd_t o)         /* copy into a fresh vreg */
{
    int v = newv();
    if (o.k) { ir_t *i = emit(IR_CONST); i->dst = v; i->k = o.kv; }
    else { ir_t *i = emit(IR_MOV); i->dst = v; i->a = o.v; }
    return R(v);
}
static void mov_to(int dst, opd_t o)
{
    if (o.k) { ir_t *i = emit(IR_CONST); i->dst = dst; i->k = o.kv; }
    else if (o.v != dst) { ir_t *i = emit(IR_MOV); i->dst = dst; i->a = o.v; }
}

static bool commutative(int op) { return op == IR_ADD || op == IR_AND || op == IR_OR || op == IR_XOR || op == IR_MUL; }

static int16_t fold16(int op, int16_t a, int16_t b, bool *ok)
{
    uint16_t ua = a, ub = b;
    *ok = true;
    switch (op) {
    case IR_ADD: return (int16_t)(ua + ub);
    case IR_SUB: return (int16_t)(ua - ub);
    case IR_AND: return a & b;
    case IR_OR: return a | b;
    case IR_XOR: return a ^ b;
    case IR_SHL: return (int16_t)(ub >= 16 ? 0 : (uint16_t)(ua << ub));
    case IR_SHR: return (int16_t)(ub >= 16 ? 0 : (uint16_t)(ua >> ub));
    case IR_SAR: return (int16_t)(ub >= 16 ? (a < 0 ? -1 : 0) : (a >> ub));
    case IR_MUL: return (int16_t)(ua * ub);
    case IR_DIV: if (!b) break; return (int16_t)((int32_t)a / b);
    case IR_UDIV: if (!b) break; return (int16_t)(ua / ub);
    case IR_MOD: if (!b) break; return (int16_t)((int32_t)a % b);
    case IR_UMOD: if (!b) break; return (int16_t)(ua % ub);
    }
    *ok = false;
    return 0;
}

static opd_t bin(int op, opd_t a, opd_t b)
{
    bool ok;
    if (a.k && b.k) {
        int16_t r = fold16(op, a.kv, b.kv, &ok);
        if (ok) return K(r);
    }
    if (a.k) {
        if (commutative(op)) { opd_t t = a; a = b; b = t; }
        else a = R(to_reg(a));
    }
    ir_t *i = emit(op);
    i->dst = newv(); i->a = a.v;
    if (b.k) { i->bimm = true; i->k = b.kv; } else i->b = b.v;
    return R(i->dst);
}
static opd_t un(int op, opd_t a)
{
    if (a.k) {
        if (op == IR_NEG) return K(-a.kv);
        if (op == IR_NOT) return K(~a.kv);
        if (op == IR_SXT) return K((int8_t)a.kv);
        if (op == IR_ZXT) return K(a.kv & 0xFF);
    }
    ir_t *i = emit(op);
    i->dst = newv(); i->a = to_reg(a);
    return R(i->dst);
}
static opd_t setcc(int cc, opd_t a, opd_t b)
{
    if (a.k && b.k) {
        int16_t x = a.kv, y = b.kv; uint16_t ux = x, uy = y;
        int r = 0;
        switch (cc) {
        case C_EQ: r = x == y; break; case C_NE: r = x != y; break; case C_LT: r = x < y; break; case C_GE: r = x >= y; break;
        case C_GT: r = x > y; break; case C_LE: r = x <= y; break; case C_LO: r = ux < uy; break; case C_HS: r = ux >= uy; break;
        case C_HI: r = ux > uy; break; case C_LS: r = ux <= uy; break;
        }
        return K(r);
    }
    if (a.k) { opd_t t = a; a = b; b = t; cc = ir_cc_swap(cc); }
    ir_t *i = emit(IR_SET);
    i->dst = newv(); i->a = a.v; i->cc = cc;
    if (b.k) { i->bimm = true; i->k = b.kv; } else i->b = b.v;
    return R(i->dst);
}
static void branch(int cc, opd_t a, opd_t b, int label)
{
    if (a.k) { opd_t t = a; a = b; b = t; cc = ir_cc_swap(cc); }
    if (a.k) a = R(to_reg(a));
    ir_t *i = emit(IR_BR);
    i->a = a.v; i->cc = cc; i->label = label;
    if (b.k) { i->bimm = true; i->k = b.kv; } else i->b = b.v;
}

/* ------------------------------------------------------------ constants */
static bool const_value(node_t *n, int32_t *out)
{
    int32_t a, b;
    switch (n->kind) {
    case ND_NUM: *out = (int32_t)n->val; return true;
    case ND_CAST:
        if (!const_value(n->lhs, &a)) return false;
        if (n->ty->kind == TY_CHAR) a = n->ty->is_unsigned ? (a & 0xFF) : (int8_t)a;
        else if (n->ty->size == 2) a = n->ty->is_unsigned ? (uint16_t)a : (int16_t)a;
        *out = a; return true;
    case ND_ADD: case ND_SUB: case ND_MUL: case ND_AND: case ND_OR: case ND_XOR: case ND_SHL:
        if (n->ty->size > 2) return false;
        if (!const_value(n->lhs, &a) || !const_value(n->rhs, &b)) return false;
        switch (n->kind) {
        case ND_ADD: *out = (int16_t)(a + b); break; case ND_SUB: *out = (int16_t)(a - b); break; case ND_MUL: *out = (int16_t)(a * b); break;
        case ND_AND: *out = a & b; break; case ND_OR: *out = a | b; break; case ND_XOR: *out = a ^ b; break;
        default: *out = (int16_t)((uint16_t)a << (b & 15)); break;
        }
        return true;
    case ND_NEG: if (n->ty->size > 2 || !const_value(n->lhs, &a)) return false; *out = (int16_t)-a; return true;
    case ND_BITNOT: if (n->ty->size > 2 || !const_value(n->lhs, &a)) return false; *out = (int16_t)~a; return true;
    default: return false;
    }
}

/* ------------------------------------------------------------- lvalues */
static val_t gen_expr(node_t *n);
static void gen_stmt(node_t *n);
static lv_t gen_lvalue(node_t *n);

static opd_t lv_addr(lv_t *lv)
{
    switch (lv->kind) {
    case LV_MEM:
        if (!lv->off) return R(lv->v);
        return bin(IR_ADD, R(lv->v), K(lv->off));
    case LV_SYM: { ir_t *i = emit(IR_ADDRSYM); i->dst = newv(); i->sym = lv->sym; i->imm = lv->off; return R(i->dst); }
    case LV_FRM: { ir_t *i = emit(IR_ADDRFRM); i->dst = newv(); i->slot = lv->slot; i->imm = lv->off; F->slots[lv->slot].used = true; return R(i->dst); }
    default: die("internal error: address of register variable");
    }
}

static bool is_aggregate(type_t *t) { return t->kind == TY_ARRAY || t->kind == TY_STRUCT || t->kind == TY_UNION || t->kind == TY_FUNC; }

/* lvalue describing "the object pointed to by pointer expression p" */
static lv_t addr_lv(node_t *p, type_t *ty)
{
    lv_t lv = { .ty = ty };
    int32_t c;
    switch (p->kind) {
    case ND_ADDR: { lv = gen_lvalue(p->lhs); lv.ty = ty; return lv; }
    case ND_STR: lv.kind = LV_SYM; lv.sym = p->str; return lv;
    case ND_ADD:
        if (is_ptrlike(p->lhs->ty) && const_value(p->rhs, &c)) { lv = addr_lv(p->lhs, ty); lv.off += c; return lv; }
        if (is_ptrlike(p->rhs->ty) && const_value(p->lhs, &c)) { lv = addr_lv(p->rhs, ty); lv.off += c; return lv; }
        break;
    case ND_SUB:
        if (is_ptrlike(p->lhs->ty) && const_value(p->rhs, &c)) { lv = addr_lv(p->lhs, ty); lv.off -= c; return lv; }
        break;
    case ND_CAST:
        if (is_ptrlike(p->lhs->ty) && p->ty->kind == TY_PTR) return addr_lv(p->lhs, ty);
        break;
    case ND_VAR: case ND_MEMBER: case ND_DEREF:
        if (p->ty->kind == TY_ARRAY || p->ty->kind == TY_FUNC) { lv = gen_lvalue(p); lv.ty = ty; return lv; }
        break;
    default: break;
    }
    val_t v = gen_expr(p);
    lv.kind = LV_MEM; lv.v = to_reg(v.lo); lv.off = 0;
    return lv;
}

static lv_t gen_lvalue(node_t *n)
{
    lv_t lv = { .ty = n->ty };
    lv.vol = n->ty->is_volatile;
    switch (n->kind) {
    case ND_VAR: {
        obj_t *v = n->var;
        if (v->is_volatile_obj || v->ty->is_volatile) lv.vol = true;
        if (v->vreg >= 0) { lv.kind = LV_REG; lv.v = v->vreg; lv.v2 = v->vreg2; return lv; }
        if (v->is_local && !v->is_static) {
            if (v->slot < 0) die("internal error: local '%s' has no storage", v->name);
            lv.kind = LV_FRM; lv.slot = v->slot; F->slots[v->slot].used = true; return lv;
        }
        lv.kind = LV_SYM; lv.sym = v->asmname; return lv;
    }
    case ND_DEREF: lv = addr_lv(n->lhs, n->ty); lv.vol = n->ty->is_volatile; return lv;
    case ND_MEMBER: {
        lv = gen_lvalue(n->lhs);
        if (lv.kind == LV_REG) die("internal error: member of register variable");
        lv.off += n->member->offset;
        lv.ty = n->ty;
        lv.vol = lv.vol || n->ty->is_volatile;
        return lv;
    }
    case ND_STR: lv.kind = LV_SYM; lv.sym = n->str; return lv;
    case ND_COMMA: gen_expr(n->lhs); return gen_lvalue(n->rhs);
    case ND_CAST:
        if (n->ty->size == n->lhs->ty->size && !is_aggregate(n->ty)) return gen_lvalue(n->lhs);
        break;
    default: break;
    }
    die("%d: not an lvalue (node kind %d)", n->line, n->kind);
}

static val_t load_word(lv_t *lv, int off, int size, bool sign)
{
    ir_t *i;
    switch (lv->kind) {
    case LV_MEM: i = emit(IR_LOAD); i->a = lv->v; break;
    case LV_SYM: i = emit(IR_LOADSYM); i->sym = lv->sym; break;
    default: i = emit(IR_LOADFRM); i->slot = lv->slot; F->slots[lv->slot].used = true; break;
    }
    i->dst = newv(); i->imm = lv->off + off; i->size = size; i->sign = sign; i->vol = lv->vol;
    return V1(R(i->dst));
}
static val_t load_lv(lv_t *lv)
{
    type_t *t = lv->ty;
    if (is_aggregate(t)) return V1(lv_addr(lv));
    if (lv->kind == LV_REG) {
        if (t->size == 4) return V2(R(lv->v), R(lv->v2));
        return V1(R(lv->v));
    }
    if (t->size == 4) {
        val_t lo = load_word(lv, 0, 2, false), hi = load_word(lv, 2, 2, false);
        return V2(lo.lo, hi.lo);
    }
    return load_word(lv, 0, t->size == 1 ? 1 : 2, t->kind == TY_CHAR && !t->is_unsigned);
}

static void store_word(lv_t *lv, int off, int size, opd_t v)
{
    ir_t *i;
    switch (lv->kind) {
    case LV_MEM: i = emit(IR_STORE); i->a = lv->v; break;
    case LV_SYM: i = emit(IR_STORESYM); i->sym = lv->sym; break;
    default: i = emit(IR_STOREFRM); i->slot = lv->slot; F->slots[lv->slot].used = true; break;
    }
    i->imm = lv->off + off; i->size = size; i->vol = lv->vol;
    if (v.k) { i->bimm = true; i->k = v.kv; } else i->b = v.v;
}
static void store_lv(lv_t *lv, val_t v)
{
    type_t *t = lv->ty;
    if (lv->kind == LV_REG) {
        mov_to(lv->v, v.lo);
        if (t->size == 4) mov_to(lv->v2, v.hi);
        return;
    }
    if (t->size == 4) { store_word(lv, 0, 2, v.lo); store_word(lv, 2, 2, v.hi); return; }
    store_word(lv, 0, t->size == 1 ? 1 : 2, v.lo);
}

/* ------------------------------------------------------------ conversions */
static val_t convert(val_t v, type_t *from, type_t *to)
{
    if (to->kind == TY_VOID) return v;
    if (is_aggregate(from)) { /* array/function decay: value is the address */ from = pointer_to(ty_char); }
    bool fl = from->size == 4, tl = to->size == 4;
    if (!tl) {
        opd_t lo = v.lo;
        if (to->kind == TY_CHAR && !(from->kind == TY_CHAR && from->is_unsigned == to->is_unsigned)) lo = un(to->is_unsigned ? IR_ZXT : IR_SXT, lo);
        else if (to->kind == TY_SHORT || to->kind == TY_INT || to->kind == TY_PTR || to->kind == TY_ENUM) { /* nothing */ }
        (void)fl;
        return V1(lo);
    }
    if (fl) return v;
    /* 16 -> 32 */
    bool sgn = !from->is_unsigned && from->kind != TY_PTR;
    opd_t hi = sgn ? bin(IR_SAR, v.lo, K(15)) : K(0);
    return V2(v.lo, hi);
}

static val_t convert_node(node_t *n, type_t *to)
{
    val_t v = gen_expr(n);
    return convert(v, n->ty, to);
}

/* -------------------------------------------------------- long arithmetic */
static val_t helper2(const char *name, val_t a, val_t b)       /* long op long -> long */
{
    ir_t *i = emit(IR_CALL);
    i->sym = (char *)name;
    i->args = xcalloc(4, sizeof(arg_t));
    opd_t w[4] = { a.lo, a.hi, b.lo, b.hi };
    for (int k = 0; k < 4; k++) {
        if (w[k].k) { i->args[k].k = true; i->args[k].kv = w[k].kv; } else i->args[k].v = w[k].v;
    }
    i->nargs = 4;
    i->dst = newv(); i->dst2 = newv();
    F->has_call = true;
    if (8 > F->maxout) F->maxout = 8;
    return V2(R(i->dst), R(i->dst2));
}
static val_t helper_shift(const char *name, val_t a, opd_t cnt)  /* long, int -> long */
{
    ir_t *i = emit(IR_CALL);
    i->sym = (char *)name;
    i->args = xcalloc(3, sizeof(arg_t));
    opd_t w[3] = { a.lo, a.hi, cnt };
    for (int k = 0; k < 3; k++) {
        if (w[k].k) { i->args[k].k = true; i->args[k].kv = w[k].kv; } else i->args[k].v = w[k].v;
    }
    i->nargs = 3;
    i->dst = newv(); i->dst2 = newv();
    F->has_call = true;
    if (6 > F->maxout) F->maxout = 6;
    return V2(R(i->dst), R(i->dst2));
}

static val_t long_binop(int kind, val_t a, val_t b, bool uns)
{
    switch (kind) {
    case ND_ADD: {
        opd_t lo = bin(IR_ADD, a.lo, b.lo);
        opd_t c = setcc(C_LO, lo, a.lo);
        opd_t hi = bin(IR_ADD, a.hi, b.hi);
        hi = bin(IR_ADD, hi, c);
        return V2(lo, hi);
    }
    case ND_SUB: {
        opd_t lo = bin(IR_SUB, a.lo, b.lo);
        opd_t br = setcc(C_LO, a.lo, b.lo);
        opd_t hi = bin(IR_SUB, a.hi, b.hi);
        hi = bin(IR_SUB, hi, br);
        return V2(lo, hi);
    }
    case ND_AND: return V2(bin(IR_AND, a.lo, b.lo), bin(IR_AND, a.hi, b.hi));
    case ND_OR:  return V2(bin(IR_OR, a.lo, b.lo), bin(IR_OR, a.hi, b.hi));
    case ND_XOR: return V2(bin(IR_XOR, a.lo, b.lo), bin(IR_XOR, a.hi, b.hi));
    case ND_MUL: return helper2("___mulsi3", a, b);
    case ND_DIV: return helper2(uns ? "___udivsi3" : "___divsi3", a, b);
    case ND_MOD: return helper2(uns ? "___umodsi3" : "___modsi3", a, b);
    }
    die("internal error: long op %d", kind);
}

static val_t long_shift(int kind, val_t a, opd_t cnt, bool uns)
{
    if (cnt.k) {
        int c = cnt.kv & 31;
        if (c == 0) return a;
        if (kind == ND_SHL) {
            if (c >= 16) return V2(K(0), bin(IR_SHL, a.lo, K(c - 16)));
            opd_t hi = bin(IR_OR, bin(IR_SHL, a.hi, K(c)), bin(IR_SHR, a.lo, K(16 - c)));
            return V2(bin(IR_SHL, a.lo, K(c)), hi);
        }
        int shr = uns ? IR_SHR : IR_SAR;
        if (c >= 16) return V2(bin(shr, a.hi, K(c - 16)), uns ? K(0) : bin(IR_SAR, a.hi, K(15)));
        opd_t lo = bin(IR_OR, bin(IR_SHR, a.lo, K(c)), bin(IR_SHL, a.hi, K(16 - c)));
        return V2(lo, bin(shr, a.hi, K(c)));
    }
    return helper_shift(kind == ND_SHL ? "___ashlsi3" : uns ? "___lshrsi3" : "___ashrsi3", a, cnt);
}

/* a < b for long operands */
static opd_t long_lt(val_t a, val_t b, bool uns)
{
    opd_t hlt = setcc(uns ? C_LO : C_LT, a.hi, b.hi);
    opd_t heq = setcc(C_EQ, a.hi, b.hi);
    opd_t llo = setcc(C_LO, a.lo, b.lo);
    return bin(IR_OR, hlt, bin(IR_AND, heq, llo));
}
static opd_t long_cmp(int kind, val_t a, val_t b, bool uns)
{
    switch (kind) {
    case ND_EQ: return setcc(C_EQ, bin(IR_OR, bin(IR_XOR, a.lo, b.lo), bin(IR_XOR, a.hi, b.hi)), K(0));
    case ND_NE: return setcc(C_NE, bin(IR_OR, bin(IR_XOR, a.lo, b.lo), bin(IR_XOR, a.hi, b.hi)), K(0));
    case ND_LT: return long_lt(a, b, uns);
    case ND_GT: return long_lt(b, a, uns);
    case ND_LE: return bin(IR_XOR, long_lt(b, a, uns), K(1));
    case ND_GE: return bin(IR_XOR, long_lt(a, b, uns), K(1));
    }
    die("internal error: long cmp");
}

/* -------------------------------------------------------- binary operators */
static int ir_of(int kind, bool uns)
{
    switch (kind) {
    case ND_ADD: return IR_ADD; case ND_SUB: return IR_SUB; case ND_MUL: return IR_MUL;
    case ND_DIV: return uns ? IR_UDIV : IR_DIV; case ND_MOD: return uns ? IR_UMOD : IR_MOD;
    case ND_AND: return IR_AND; case ND_OR: return IR_OR; case ND_XOR: return IR_XOR;
    case ND_SHL: return IR_SHL; case ND_SHR: return uns ? IR_SHR : IR_SAR;
    }
    die("internal error: binary op %d", kind);
}

static opd_t mul_strength(opd_t a, opd_t b)
{
    return bin(IR_MUL, a, b);
}

static val_t arith(int kind, val_t a, val_t b, type_t *ty)
{
    bool uns = ty->is_unsigned || ty->kind == TY_PTR;
    if (ty->size == 4) {
        if (kind == ND_SHL || kind == ND_SHR) return long_shift(kind, a, b.lo, uns);
        return long_binop(kind, a, b, uns);
    }
    if (kind == ND_MUL) return V1(mul_strength(a.lo, b.lo));
    return V1(bin(ir_of(kind, uns), a.lo, b.lo));
}

static int cc_of(int kind, bool uns)
{
    switch (kind) {
    case ND_EQ: return C_EQ; case ND_NE: return C_NE;
    case ND_LT: return uns ? C_LO : C_LT; case ND_LE: return uns ? C_LS : C_LE;
    case ND_GT: return uns ? C_HI : C_GT; case ND_GE: return uns ? C_HS : C_GE;
    }
    return C_NE;
}

/* ------------------------------------------------------------ conditions */
static opd_t truth(val_t v, type_t *ty)       /* nonzero test -> 16-bit value usable with "!= 0" */
{
    if (ty->size == 4) return bin(IR_OR, v.lo, v.hi);
    return v.lo;
}

static void gen_cond(node_t *n, int lt, int lf, int next)
{
    int32_t c;
    switch (n->kind) {
    case ND_NOT: gen_cond(n->lhs, lf, lt, next); return;
    case ND_LOGAND: {
        int mid = ir_new_label();
        gen_cond(n->lhs, mid, lf, mid);
        emit_label(mid);
        gen_cond(n->rhs, lt, lf, next);
        return;
    }
    case ND_LOGOR: {
        int mid = ir_new_label();
        gen_cond(n->lhs, lt, mid, mid);
        emit_label(mid);
        gen_cond(n->rhs, lt, lf, next);
        return;
    }
    case ND_EQ: case ND_NE: case ND_LT: case ND_LE: case ND_GT: case ND_GE:
        if (n->lhs->ty->size <= 2) {
            bool uns = n->lhs->ty->is_unsigned || n->lhs->ty->kind == TY_PTR;
            val_t a = gen_expr(n->lhs), b = gen_expr(n->rhs);
            int cc = cc_of(n->kind, uns);
            if (lt == next) { branch(ir_cc_invert(cc), a.lo, b.lo, lf); }
            else { branch(cc, a.lo, b.lo, lt); if (lf != next) emit_jmp(lf); }
            return;
        }
        break;
    case ND_NUM:
        if (const_value(n, &c)) { int l = c ? lt : lf; if (l != next) emit_jmp(l); return; }
        break;
    default: break;
    }
    val_t v = gen_expr(n);
    opd_t t = truth(v, n->ty);
    if (t.k) { int l = t.kv ? lt : lf; if (l != next) emit_jmp(l); return; }
    if (lt == next) branch(C_EQ, t, K(0), lf);
    else { branch(C_NE, t, K(0), lt); if (lf != next) emit_jmp(lf); }
}

/* ------------------------------------------------------------ expressions */
static val_t gen_call(node_t *n)
{
    ir_t *c = ir_new(IR_CALL);
    int nargs = 0;
    for (node_t *a = n->args; a; a = a->next) nargs += a->ty->size == 4 ? 2 : 1;
    c->args = xcalloc(nargs + 1, sizeof(arg_t));
    /* evaluate callee first, then arguments left to right; the call instruction is appended last */
    opd_t callee = R(-1);
    if (n->lhs->kind == ND_VAR && n->lhs->var->is_function) c->sym = n->lhs->var->asmname;
    else callee = R(to_reg(gen_expr(n->lhs).lo));
    int k = 0;
    for (node_t *a = n->args; a; a = a->next) {
        val_t v = gen_expr(a);
        opd_t w[2] = { v.lo, v.hi };
        for (int j = 0; j < (a->ty->size == 4 ? 2 : 1); j++) {
            if (w[j].k) { c->args[k].k = true; c->args[k].kv = w[j].kv; } else c->args[k].v = w[j].v;
            k++;
        }
    }
    c->nargs = k;
    if (!c->sym) c->a = callee.v;
    type_t *rt = n->ty;
    if (rt->kind != TY_VOID) { c->dst = newv(); if (rt->size == 4) c->dst2 = newv(); }
    ir_append(F, c);
    F->has_call = true;
    if (k * 2 > F->maxout) F->maxout = k * 2;
    if (rt->kind == TY_VOID) return V1(K(0));
    if (rt->size == 4) return V2(R(c->dst), R(c->dst2));
    /* a call returning char must canonicalise */
    return V1(R(c->dst));
}

static val_t gen_incdec(node_t *n, bool pre, bool inc)
{
    lv_t lv = gen_lvalue(n->lhs);
    type_t *t = n->lhs->ty;
    val_t old = load_lv(&lv);
    val_t cur = old;
    if (!pre) {                 /* keep the old value in fresh vregs for post-ops on register variables */
        if (lv.kind == LV_REG) { cur.lo = mov_new(old.lo); if (t->size == 4) cur.hi = mov_new(old.hi); old = cur; }
    }
    int step = (int)n->val;
    val_t nv;
    if (t->size == 4) {
        val_t one = V2(K(step), K(0));
        nv = long_binop(inc ? ND_ADD : ND_SUB, old, one, t->is_unsigned);
    } else {
        opd_t r = bin(inc ? IR_ADD : IR_SUB, old.lo, K(step));
        if (t->kind == TY_CHAR) r = un(t->is_unsigned ? IR_ZXT : IR_SXT, r);
        nv = V1(r);
    }
    store_lv(&lv, nv);
    return pre ? nv : old;
}

static val_t gen_opassign(node_t *n)
{
    lv_t lv = gen_lvalue(n->lhs);
    type_t *lt = n->lhs->ty, *rt = n->rhs->ty;
    int kind = n->op;
    type_t *ct;
    if (kind == ND_SHL || kind == ND_SHR) ct = promote_type(lt);
    else if (is_ptrlike(lt)) ct = ty_int;
    else ct = common_type(lt, rt);
    val_t cur = load_lv(&lv);
    if (lv.kind == LV_REG) { /* the register itself is read before the op; fine */ }
    val_t a = convert(cur, lt, ct);
    val_t b = (kind == ND_SHL || kind == ND_SHR) ? convert(gen_expr(n->rhs), rt, ty_int) : convert(gen_expr(n->rhs), rt, ct);
    val_t r = arith(kind, a, b, ct);
    r = convert(r, ct, lt);
    store_lv(&lv, r);
    return r;
}

static val_t gen_logical_value(node_t *n)
{
    int lt = ir_new_label(), lf = ir_new_label(), le = ir_new_label();
    int r = newv();
    gen_cond(n, lt, lf, lt);
    emit_label(lt);
    { ir_t *i = emit(IR_CONST); i->dst = r; i->k = 1; }
    emit_jmp(le);
    emit_label(lf);
    { ir_t *i = emit(IR_CONST); i->dst = r; i->k = 0; }
    emit_label(le);
    return V1(R(r));
}

static val_t gen_asm_expr(node_t *n);

static val_t gen_expr(node_t *n)
{
    int32_t c;
    switch (n->kind) {
    case ND_NUM:
        if (n->ty->size == 4) return V2(K((uint16_t)n->val), K((uint16_t)((uint32_t)n->val >> 16)));
        return V1(K((int16_t)n->val));
    case ND_STR: { ir_t *i = emit(IR_ADDRSYM); i->dst = newv(); i->sym = n->str; return V1(R(i->dst)); }
    case ND_VAR: case ND_MEMBER: case ND_DEREF: {
        if (n->kind == ND_VAR && n->var->is_function) { ir_t *i = emit(IR_ADDRSYM); i->dst = newv(); i->sym = n->var->asmname; return V1(R(i->dst)); }
        if (n->kind == ND_DEREF && n->ty->kind == TY_FUNC) return gen_expr(n->lhs);
        lv_t lv = gen_lvalue(n);
        return load_lv(&lv);
    }
    case ND_ADDR: {
        node_t *o = n->lhs;
        if (o->kind == ND_VAR && o->var->is_function) { ir_t *i = emit(IR_ADDRSYM); i->dst = newv(); i->sym = o->var->asmname; return V1(R(i->dst)); }
        if (o->kind == ND_DEREF && o->ty->kind == TY_FUNC) return gen_expr(o->lhs);
        lv_t lv = gen_lvalue(o);
        return V1(lv_addr(&lv));
    }
    case ND_CAST: {
        if (n->ty->kind == TY_VOID) { gen_expr(n->lhs); return V1(K(0)); }
        if (const_value(n, &c) && n->ty->size <= 2) return V1(K(c));
        return convert_node(n->lhs, n->ty);
    }
    case ND_COMMA:
        gen_expr(n->lhs);
        return gen_expr(n->rhs);
    case ND_NOP: return V1(K(0));
    case ND_MEMZERO: {
        obj_t *v = n->var;
        if (v->vreg >= 0) { mov_to(v->vreg, K(0)); if (v->vreg2 >= 0) mov_to(v->vreg2, K(0)); return V1(K(0)); }
        lv_t lv = { .ty = v->ty };
        if (v->is_local && !v->is_static) { lv.kind = LV_FRM; lv.slot = v->slot; } else { lv.kind = LV_SYM; lv.sym = v->asmname; }
        opd_t a = lv_addr(&lv);
        ir_t *i = emit(IR_MEMZERO);
        i->a = to_reg(a); i->imm = v->ty->size;
        return V1(K(0));
    }
    case ND_ASSIGN: {
        if (n->ty->kind == TY_STRUCT || n->ty->kind == TY_UNION) {
            lv_t dl = gen_lvalue(n->lhs);
            opd_t da = lv_addr(&dl);
            val_t s = gen_expr(n->rhs);
            ir_t *i = emit(IR_MEMCPY);
            i->a = to_reg(da); i->b = to_reg(s.lo); i->imm = n->ty->size;
            return V1(da);
        }
        lv_t lv = gen_lvalue(n->lhs);
        val_t v = gen_expr(n->rhs);
        store_lv(&lv, v);
        return v;
    }
    case ND_OPASSIGN: return gen_opassign(n);
    case ND_PREINC: return gen_incdec(n, true, true);
    case ND_PREDEC: return gen_incdec(n, true, false);
    case ND_POSTINC: return gen_incdec(n, false, true);
    case ND_POSTDEC: return gen_incdec(n, false, false);
    case ND_CALL: return gen_call(n);
    case ND_ASM: return gen_asm_expr(n);
    case ND_NEG: {
        val_t v = gen_expr(n->lhs);
        if (n->ty->size == 4) return long_binop(ND_SUB, V2(K(0), K(0)), v, false);
        return V1(un(IR_NEG, v.lo));
    }
    case ND_BITNOT: {
        val_t v = gen_expr(n->lhs);
        if (n->ty->size == 4) return V2(un(IR_NOT, v.lo), un(IR_NOT, v.hi));
        return V1(un(IR_NOT, v.lo));
    }
    case ND_NOT: case ND_LOGAND: case ND_LOGOR: {
        if (n->kind == ND_NOT && n->lhs->ty->size <= 2) { val_t v = gen_expr(n->lhs); return V1(setcc(C_EQ, v.lo, K(0))); }
        return gen_logical_value(n);
    }
    case ND_EQ: case ND_NE: case ND_LT: case ND_LE: case ND_GT: case ND_GE: {
        type_t *ot = n->lhs->ty;
        bool uns = ot->is_unsigned || ot->kind == TY_PTR;
        val_t a = gen_expr(n->lhs), b = gen_expr(n->rhs);
        if (ot->size == 4) return V1(long_cmp(n->kind, a, b, uns));
        return V1(setcc(cc_of(n->kind, uns), a.lo, b.lo));
    }
    case ND_COND: {
        int lt = ir_new_label(), lf = ir_new_label(), le = ir_new_label();
        gen_cond(n->cond, lt, lf, lt);
        type_t *t = n->ty;
        int r = -1, r2 = -1;
        if (t->kind != TY_VOID && !is_aggregate(t)) { r = newv(); if (t->size == 4) r2 = newv(); }
        emit_label(lt);
        { val_t v = gen_expr(n->then); if (r >= 0) { mov_to(r, v.lo); if (r2 >= 0) mov_to(r2, v.hi); } }
        emit_jmp(le);
        emit_label(lf);
        { val_t v = gen_expr(n->els); if (r >= 0) { mov_to(r, v.lo); if (r2 >= 0) mov_to(r2, v.hi); } }
        emit_label(le);
        if (r < 0) return V1(K(0));
        return r2 >= 0 ? V2(R(r), R(r2)) : V1(R(r));
    }
    case ND_ADD: case ND_SUB: case ND_MUL: case ND_DIV: case ND_MOD: case ND_AND: case ND_OR: case ND_XOR: case ND_SHL: case ND_SHR: {
        val_t a = gen_expr(n->lhs), b = gen_expr(n->rhs);
        return arith(n->kind, a, b, n->ty);
    }
    default: break;
    }
    die("internal error: cannot generate expression kind %d (line %d)", n->kind, n->line);
}

/* --------------------------------------------------------------- inline asm */
static val_t gen_asm_expr(node_t *n)
{
    ir_t *a = ir_new(IR_ASM);
    a->text = n->str;
    int nout = n->naouts, nin = n->nains;
    a->nops = nout + nin;
    a->ops = xcalloc(a->nops + 1, sizeof(asmop_t));
    asm_op_t *outs = (asm_op_t *)n->aouts, *ins = (asm_op_t *)n->ains;
    lv_t *olv = xcalloc(nout + 1, sizeof(lv_t));
    int nreg = 0;
    for (int k = 0; k < nout; k++) {
        asmop_t *p = &a->ops[k];
        const char *cs = outs[k].constraint;
        p->out = true;
        p->rw = strchr(cs, '+') != NULL;
        olv[k] = gen_lvalue(outs[k].expr);
        if (strchr(cs, 'm')) {
            p->kind = 'm';
            lv_t *lv = &olv[k];
            p->off = lv->off; p->base = -1;
            if (lv->kind == LV_SYM) p->sym = lv->sym;
            else if (lv->kind == LV_FRM) { p->slot = lv->slot; F->slots[lv->slot].used = true; }
            else if (lv->kind == LV_MEM) p->base = lv->v;
            else die("asm: 'm' constraint on a register variable");
        } else {
            p->kind = 'r';
            p->outv = newv();
            p->reg = nreg++;
            if (p->rw) { val_t v = load_lv(&olv[k]); p->vreg = to_reg(v.lo); }
            else p->vreg = -1;
        }
    }
    for (int k = 0; k < nin; k++) {
        asmop_t *p = &a->ops[nout + k];
        const char *cs = ins[k].constraint;
        if (strchr(cs, 'm')) {
            p->kind = 'm';
            lv_t lv = gen_lvalue(ins[k].expr);
            p->off = lv.off; p->base = -1;
            if (lv.kind == LV_SYM) p->sym = lv.sym;
            else if (lv.kind == LV_FRM) { p->slot = lv.slot; F->slots[lv.slot].used = true; }
            else if (lv.kind == LV_MEM) p->base = lv.v;
            else die("asm: 'm' constraint on a register variable");
            continue;
        }
        val_t v = gen_expr(ins[k].expr);
        int32_t cv;
        if ((strchr(cs, 'i') || strchr(cs, 'n')) && v.lo.k) { p->kind = 'i'; p->kv = v.lo.kv; continue; }
        if ((strchr(cs, 'i') || strchr(cs, 'n')) && const_value(ins[k].expr, &cv)) { p->kind = 'i'; p->kv = cv; continue; }
        p->kind = 'r';
        p->vreg = to_reg(v.lo);
        p->reg = nreg++;
    }
    if (nreg > 4) die("%d: asm statement uses more than 4 register operands", n->line);
    for (int k = 0; k < a->nops; k++) {
        asmop_t *p = &a->ops[k];
        if (p->kind == 'm' && p->base >= 0) { if (nreg >= 4) die("asm: too many operands"); p->reg = nreg++; }
    }
    ir_append(F, a);
    F->has_call = true;                     /* asm may clobber caller-saved registers */
    for (int k = 0; k < nout; k++) {
        asmop_t *p = &a->ops[k];
        if (p->kind == 'r') store_lv(&olv[k], V1(R(p->outv)));
    }
    return V1(K(0));
}

/* ------------------------------------------------------------- statements */
static void gen_loop_stmt(node_t *n)
{
    int lbody = ir_new_label(), lcond = ir_new_label();
    if (n->kind == ND_DO) {
        emit_label(lbody);
        gen_stmt(n->then);
        emit_label(n->cont_label);
        gen_cond(n->cond, lbody, n->brk_label, n->brk_label);
        emit_label(n->brk_label);
        return;
    }
    if (n->init) gen_stmt(n->init);
    if (n->cond) emit_jmp(lcond);
    emit_label(lbody);
    gen_stmt(n->then);
    emit_label(n->cont_label);
    if (n->inc) gen_expr(n->inc);
    emit_label(lcond);
    if (n->cond) gen_cond(n->cond, lbody, n->brk_label, n->brk_label);
    else emit_jmp(lbody);
    emit_label(n->brk_label);
}

static void gen_stmt(node_t *n)
{
    if (!n) return;
    switch (n->kind) {
    case ND_BLOCK: for (node_t *s = n->body; s; s = s->next) gen_stmt(s); return;
    case ND_EXPR_STMT: gen_expr(n->lhs); return;
    case ND_NOP: return;
    case ND_RETURN: {
        val_t v = { K(0), K(0) };
        int nw = 0;
        if (n->lhs) { v = gen_expr(n->lhs); nw = n->lhs->ty->size == 4 ? 2 : 1; }
        ir_t *r = emit(IR_RET);
        if (nw) {
            r->args = xcalloc(2, sizeof(arg_t));
            opd_t w[2] = { v.lo, v.hi };
            for (int k = 0; k < nw; k++) {
                if (w[k].k) { r->args[k].k = true; r->args[k].kv = w[k].kv; } else r->args[k].v = w[k].v;
            }
            r->nargs = nw;
        }
        return;
    }
    case ND_IF: {
        int lt = ir_new_label(), lf = ir_new_label();
        int32_t c;
        if (const_value(n->cond, &c)) {                 /* constant condition: only the live arm is generated */
            if (c) gen_stmt(n->then); else if (n->els) gen_stmt(n->els);
            return;
        }
        if (n->els) {
            int le = ir_new_label();
            gen_cond(n->cond, lt, lf, lt);
            emit_label(lt); gen_stmt(n->then); emit_jmp(le);
            emit_label(lf); gen_stmt(n->els);
            emit_label(le);
        } else {
            gen_cond(n->cond, lt, lf, lt);
            emit_label(lt); gen_stmt(n->then);
            emit_label(lf);
        }
        return;
    }
    case ND_FOR: case ND_DO: gen_loop_stmt(n); return;
    case ND_SWITCH: {
        val_t v = gen_expr(n->cond);
        if (n->cond->ty->size > 2) die("%d: switch on a long expression is not supported", n->line);
        opd_t sel = R(to_reg(v.lo));
        for (node_t *c = n->case_next; c; c = c->case_next) branch(C_EQ, sel, K((int16_t)c->val), c->label);
        emit_jmp(n->default_case ? n->default_case->label : n->brk_label);
        gen_stmt(n->then);
        emit_label(n->brk_label);
        return;
    }
    case ND_CASE: emit_label(n->label); gen_stmt(n->lhs); return;
    case ND_BREAK: case ND_CONTINUE: emit_jmp(n->label); return;
    case ND_GOTO: emit_jmp(n->label); return;
    case ND_LABEL: emit_label(n->label); gen_stmt(n->lhs); return;
    case ND_ASM: gen_expr(n); return;
    default: gen_expr(n); return;
    }
}

/* ------------------------------------------------------------ function entry */
static bool reg_candidate(obj_t *v)
{
    return is_scalar(v->ty) && !v->addr_taken && !v->ty->is_volatile && !v->is_volatile_obj;
}

ir_func_t *irgen_function(obj_t *fn)
{
    F = xcalloc(1, sizeof *F);
    curfn = fn;
    F->name = fn->asmname;
    F->obj = fn;
    F->is_interrupt = fn->is_interrupt;
    F->is_naked = fn->is_naked;
    F->is_static = fn->is_static;
    F->section = fn->section;
    /* storage for parameters and locals */
    for (obj_t *v = fn->locals; v; v = v->next) {
        if (v->is_param) {
            int sl = ir_new_slot(F, (v->ty->size + 1) & ~1, 2);
            F->slots[sl].is_param = true; F->slots[sl].param_off = v->param_index;
            v->slot = sl;
            if (reg_candidate(v)) {
                v->vreg = newv();
                if (v->ty->size == 4) v->vreg2 = newv();
                lv_t lv = { .kind = LV_FRM, .slot = sl, .ty = v->ty };
                val_t val = load_word(&lv, 0, 2, false);
                mov_to(v->vreg, val.lo);
                if (v->ty->size == 4) { val_t hi = load_word(&lv, 2, 2, false); mov_to(v->vreg2, hi.lo); }
                /* unused param slot is not "used" for frame purposes (it is in the caller's area) */
            } else F->slots[sl].used = true;
        } else {
            if (reg_candidate(v)) { v->vreg = newv(); if (v->ty->size == 4) v->vreg2 = newv(); }
            else if (!v->is_static) {
                int sz = v->ty->size < 1 ? 1 : v->ty->size;
                v->slot = ir_new_slot(F, (sz + 1) & ~1, v->ty->align);
            }
        }
    }
    /* the load instructions above were emitted before any label: fine */
    gen_stmt(fn->body);
    /* implicit return at the end */
    ir_t *r = emit(IR_RET);
    if (strcmp(fn->asmname, "_main") == 0 && fn->ty->base->kind != TY_VOID) { r->args = xcalloc(1, sizeof(arg_t)); r->args[0].k = true; r->args[0].kv = 0; r->nargs = 1; }
    return F;
}
