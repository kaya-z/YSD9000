/* ============================================================
 * YSD9000_poc  src/as/as.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-24  tstz.
 * ============================================================ */
/* ysd-as : YSD9000_poc assembler.
 *
 * Features: labels (global/local/.L/numeric 1: 1b 1f), full expression evaluator with
 * forward references, relocatable output (YOF1), automatic short/long branch relaxation,
 * macros (.macro/.endm, .rept), conditional assembly, includes, .comm, .incbin,
 * register aliases (.reg).  The same engine is used as the "inline assembler" backend:
 * the C compiler and the Forth compiler emit assembly text which may contain
 * user-written asm()/CODE bodies verbatim.
 */
#include "../common/yof.h"
#include "../common/ysd_isa.h"
#include <ctype.h>

/* ------------------------------------------------------------------ types */
struct sym;
struct item;

typedef struct expr {
    char op;                /* 'n' number, 's' symbol, 'u' unary, 'b' binary */
    int  o2;                /* operator code for u/b */
    int32_t num;
    struct sym *sym;
    struct expr *l, *r;
} expr_t;

enum { SK_UNDEF, SK_LABEL, SK_EQU, SK_REG, SK_COMMON };
typedef struct sym {
    char *name;
    int kind;
    int sec;                /* section index for labels */
    uint32_t off;           /* offset in section (after layout) */
    expr_t *val;            /* for SK_EQU */
    int reg;                /* for SK_REG */
    int bind;               /* BIND_* */
    int busy;               /* recursion guard */
    int referenced;
    uint32_t csize, calign; /* common */
    int outidx;             /* index in output symtab, -1 if none */
    struct sym *next;
} sym_t;

enum { IT_LABEL, IT_BYTES, IT_EXPR, IT_SPACE, IT_ALIGN, IT_INSN, IT_ORG };
enum { EK_NONE, EK_ABS16, EK_PCREL16 };

typedef struct item {
    int kind, line;
    const char *file;
    uint32_t off, size;
    sym_t *label;
    uint8_t *bytes; int nbytes;
    expr_t *e, *e2;
    int width;
    int align;
    /* instruction */
    uint16_t w;
    int nw, ekind;
    expr_t *ext;
    int relax, long_form, cc;   /* relax: auto branch */
    int absconst;               /* ext must be a constant (pushm mask) */
} item_t;

typedef struct {
    char *name;
    uint32_t flags, align;
    item_t **items; int nitems, cap;
    uint32_t size;
    buf_t data;
    yof_rel_t *rel; int nrel;
    int secsym;
} sec_t;

/* ----------------------------------------------------------------- state */
static sec_t *secs; static int nsecs;
static int cur;                         /* current section */
static sym_t *symhead;
static int nerrors;
static const char *cur_file; static int cur_line;
static int opt_g;
static int numlab[10];                  /* numeric local label counters */

static void err(const char *fmt, ...)
{
    va_list ap;
    fprintf(stderr, "%s:%d: error: ", cur_file ? cur_file : "<asm>", cur_line);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    if (++nerrors >= 25) { fprintf(stderr, "too many errors\n"); exit(1); }
}

/* ----------------------------------------------------------- symbol table */
#define HASH 1024
static sym_t *htab[HASH];
static unsigned hash(const char *s) { unsigned h = 5381; while (*s) h = h * 33 + (unsigned char)*s++; return h % HASH; }

static sym_t *sym_find(const char *n)
{
    for (sym_t *s = htab[hash(n)]; s; s = s->next) if (!strcmp(s->name, n)) return s;
    return NULL;
}
static sym_t *sym_get(const char *n)
{
    sym_t *s = sym_find(n);
    if (s) return s;
    s = xcalloc(1, sizeof *s);
    s->name = xstrdup(n);
    s->outidx = -1;
    unsigned h = hash(n);
    s->next = htab[h]; htab[h] = s;
    return s;
}
/* iteration helper */
static void sym_foreach(void (*fn)(sym_t *, void *), void *ud)
{
    for (int i = 0; i < HASH; i++) for (sym_t *s = htab[i]; s; s = s->next) fn(s, ud);
}

static int reg_lookup(const char *n)
{
    if (n[0] == 'r' && isdigit((unsigned char)n[1])) {
        char *e; long v = strtol(n + 1, &e, 10);
        if (!*e && v >= 0 && v <= 15 && (n[1] != '0' || !n[2])) return (int)v;
    }
    if (!strcmp(n, "sp")) return 15;
    sym_t *s = sym_find(n);
    if (s && s->kind == SK_REG) return s->reg;
    return -1;
}

/* --------------------------------------------------------------- sections */
static int sec_find(const char *name, uint32_t flags, int create)
{
    for (int i = 0; i < nsecs; i++) if (!strcmp(secs[i].name, name)) return i;
    if (!create) return -1;
    secs = xrealloc(secs, sizeof(sec_t) * (nsecs + 1));
    sec_t *s = &secs[nsecs];
    memset(s, 0, sizeof *s);
    s->name = xstrdup(name);
    s->flags = flags;
    s->align = 2;
    s->secsym = -1;
    return nsecs++;
}
static void add_item(item_t *it)
{
    sec_t *s = &secs[cur];
    it->line = cur_line; it->file = cur_file;
    if (s->nitems == s->cap) { s->cap = s->cap ? s->cap * 2 : 64; s->items = xrealloc(s->items, sizeof(item_t *) * s->cap); }
    s->items[s->nitems++] = it;
}
static item_t *new_item(int kind) { item_t *it = xcalloc(1, sizeof *it); it->kind = kind; return it; }

static void define_label(sym_t *s)
{
    if (s->kind == SK_LABEL || s->kind == SK_EQU || s->kind == SK_COMMON) { err("symbol '%s' redefined", s->name); return; }
    s->kind = SK_LABEL;
    s->sec = cur;
    item_t *it = new_item(IT_LABEL);
    it->label = s;
    add_item(it);
}

/* ------------------------------------------------------------ expressions */
typedef struct { sym_t *sym; int32_t add; } val_t;
enum { T_OROR = 256, T_ANDAND, T_EQ, T_NE, T_LE, T_GE, T_SHL, T_SHR };

static const char *skipws(const char *p) { while (*p == ' ' || *p == '\t') p++; return p; }
static int isidc(int c) { return isalnum(c) || c == '_' || c == '.' || c == '$'; }
static int isids(int c) { return isalpha(c) || c == '_' || c == '.' || c == '$'; }

static expr_t *mk_num(int32_t v) { expr_t *e = xcalloc(1, sizeof *e); e->op = 'n'; e->num = v; return e; }
static expr_t *mk_sym(sym_t *s) { expr_t *e = xcalloc(1, sizeof *e); e->op = 's'; e->sym = s; s->referenced = 1; return e; }
static expr_t *mk_bin(int op, expr_t *l, expr_t *r) { expr_t *e = xcalloc(1, sizeof *e); e->op = 'b'; e->o2 = op; e->l = l; e->r = r; return e; }
static expr_t *mk_un(int op, expr_t *l) { expr_t *e = xcalloc(1, sizeof *e); e->op = 'u'; e->o2 = op; e->l = l; return e; }

static expr_t *parse_expr(const char **pp);

static int esc_char(const char **pp)
{
    const char *p = *pp;
    int c = *p++;
    if (c == '\\') {
        c = *p++;
        switch (c) {
        case 'n': c = '\n'; break; case 'r': c = '\r'; break; case 't': c = '\t'; break;
        case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7': {
            int v = c - '0', n = 1;
            while (n < 3 && *p >= '0' && *p <= '7') { v = v * 8 + (*p++ - '0'); n++; }
            c = v & 0xFF; break; }
        case 'x': { int v = 0; while (isxdigit((unsigned char)*p)) { v = v * 16 + (isdigit((unsigned char)*p) ? *p - '0' : (tolower(*p) - 'a' + 10)); p++; } c = v & 0xFF; break; }
        case 'a': c = 7; break; case 'b': c = 8; break; case 'f': c = 12; break; case 'v': c = 11; break;
        default: break;
        }
    }
    *pp = p;
    return c;
}

static expr_t *parse_primary(const char **pp)
{
    const char *p = skipws(*pp);
    expr_t *e;
    if (*p == '(') {
        p++;
        e = parse_expr(&p);
        p = skipws(p);
        if (*p != ')') err("missing ')'"); else p++;
    } else if (*p == '-' || *p == '~' || *p == '!' || *p == '+') {
        int op = *p++;
        expr_t *l = parse_primary(&p);
        e = op == '+' ? l : mk_un(op, l);
    } else if (*p == '\'') {
        p++;
        int c = esc_char(&p);
        if (*p == '\'') p++; else err("bad character constant");
        e = mk_num(c);
    } else if (isdigit((unsigned char)*p) || (*p == '$' && isxdigit((unsigned char)p[1]))) {
        char *end; long v;
        if (*p == '$') { v = strtol(p + 1, &end, 16); }
        else if (p[0] == '0' && (p[1] == 'b' || p[1] == 'B') && (p[2] == '0' || p[2] == '1')) v = strtol(p + 2, &end, 2);
        else if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) v = strtol(p + 2, &end, 16);
        else v = strtol(p, &end, 10);
        /* numeric local label reference: 1b / 1f */
        if (*end && (*end == 'b' || *end == 'f') && !isidc((unsigned char)end[1]) && p[1] != 'x' && v >= 0 && v <= 9 && end == p + 1) {
            char nm[32];
            snprintf(nm, sizeof nm, ".Ln%ld$%d", v, numlab[v] + (*end == 'f' ? 1 : 0));
            e = mk_sym(sym_get(nm));
            end++;
        } else e = mk_num((int32_t)v);
        p = end;
    } else if (isids((unsigned char)*p)) {
        const char *s = p;
        while (isidc((unsigned char)*p)) p++;
        char *nm = xstrndup(s, p - s);
        if (nm[0] == '.' && nm[1] == 0) {
            /* current location: anonymous label */
            static int dotn;
            char t[32]; snprintf(t, sizeof t, ".Ldot%d", dotn++);
            sym_t *ds = sym_get(t);
            define_label(ds);
            e = mk_sym(ds);
        } else e = mk_sym(sym_get(nm));
        free(nm);
    } else {
        err("syntax error in expression near '%.12s'", p);
        e = mk_num(0);
        if (*p) p++;
    }
    *pp = p;
    return e;
}

static int binop_at(const char *p, int *len)
{
    *len = 1;
    switch (*p) {
    case '|': if (p[1] == '|') { *len = 2; return T_OROR; } return '|';
    case '&': if (p[1] == '&') { *len = 2; return T_ANDAND; } return '&';
    case '^': return '^';
    case '=': if (p[1] == '=') { *len = 2; return T_EQ; } return 0;
    case '!': if (p[1] == '=') { *len = 2; return T_NE; } return 0;
    case '<': if (p[1] == '<') { *len = 2; return T_SHL; } if (p[1] == '=') { *len = 2; return T_LE; } return '<';
    case '>': if (p[1] == '>') { *len = 2; return T_SHR; } if (p[1] == '=') { *len = 2; return T_GE; } return '>';
    case '+': case '-': case '*': case '/': case '%': return *p;
    }
    return 0;
}
static int prec(int op)
{
    switch (op) {
    case T_OROR: return 1; case T_ANDAND: return 2; case '|': return 3; case '^': return 4; case '&': return 5;
    case T_EQ: case T_NE: return 6; case '<': case '>': case T_LE: case T_GE: return 7;
    case T_SHL: case T_SHR: return 8; case '+': case '-': return 9; case '*': case '/': case '%': return 10;
    }
    return 0;
}
static expr_t *parse_binary(const char **pp, int minp)
{
    expr_t *l = parse_primary(pp);
    for (;;) {
        const char *p = skipws(*pp);
        int len, op = binop_at(p, &len);
        if (!op || prec(op) < minp) break;
        *pp = p + len;
        expr_t *r = parse_binary(pp, prec(op) + 1);
        l = mk_bin(op, l, r);
    }
    return l;
}
static expr_t *parse_expr(const char **pp) { return parse_binary(pp, 1); }

/* evaluation. final=0: TRY (only pure constants succeed, no layout use) */
static int phase_laid_out;
static int eval(expr_t *e, val_t *v, int final);

static int eval_sym(sym_t *s, val_t *v, int final)
{
    switch (s->kind) {
    case SK_EQU: {
        if (s->busy) { if (final) err("circular definition of '%s'", s->name); return -1; }
        s->busy = 1;
        int r = eval(s->val, v, final);
        s->busy = 0;
        return r;
    }
    case SK_REG:
        if (final) err("register '%s' used in expression", s->name);
        return -1;
    default:
        v->sym = s; v->add = 0;
        return 0;
    }
}

static int eval(expr_t *e, val_t *v, int final)
{
    val_t a, b;
    switch (e->op) {
    case 'n': v->sym = NULL; v->add = e->num; return 0;
    case 's': return eval_sym(e->sym, v, final);
    case 'u':
        if (eval(e->l, &a, final)) return -1;
        if (a.sym) { if (final) err("invalid operation on relocatable value"); return -1; }
        v->sym = NULL;
        v->add = e->o2 == '-' ? -a.add : e->o2 == '~' ? ~a.add : !a.add;
        return 0;
    case 'b': {
        if (eval(e->l, &a, final) || eval(e->r, &b, final)) return -1;
        int op = e->o2;
        v->sym = NULL;
        if (op == '+') {
            if (a.sym && b.sym) { if (final) err("cannot add two relocatable values"); return -1; }
            v->sym = a.sym ? a.sym : b.sym; v->add = a.add + b.add; return 0;
        }
        if (op == '-') {
            if (b.sym) {
                if (a.sym && a.sym->kind == SK_LABEL && b.sym->kind == SK_LABEL && a.sym->sec == b.sym->sec && phase_laid_out) {
                    v->add = (int32_t)(a.sym->off + a.add) - (int32_t)(b.sym->off + b.add); return 0;
                }
                if (final) err("invalid subtraction of relocatable values");
                return -1;
            }
            v->sym = a.sym; v->add = a.add - b.add; return 0;
        }
        if (a.sym || b.sym) { if (final) err("invalid operation on relocatable value"); return -1; }
        switch (op) {
        case '*': v->add = a.add * b.add; break;
        case '/': if (!b.add) { if (final) err("division by zero"); return -1; } v->add = a.add / b.add; break;
        case '%': if (!b.add) { if (final) err("division by zero"); return -1; } v->add = a.add % b.add; break;
        case '&': v->add = a.add & b.add; break; case '|': v->add = a.add | b.add; break; case '^': v->add = a.add ^ b.add; break;
        case T_SHL: v->add = (int32_t)((uint32_t)a.add << (b.add & 31)); break;
        case T_SHR: v->add = (int32_t)((uint32_t)a.add >> (b.add & 31)); break;
        case T_EQ: v->add = a.add == b.add; break; case T_NE: v->add = a.add != b.add; break;
        case '<': v->add = a.add < b.add; break; case '>': v->add = a.add > b.add; break;
        case T_LE: v->add = a.add <= b.add; break; case T_GE: v->add = a.add >= b.add; break;
        case T_ANDAND: v->add = a.add && b.add; break; case T_OROR: v->add = a.add || b.add; break;
        }
        return 0;
    }
    }
    return -1;
}
/* constant needed right now (for .if, .space, .align ...) */
static int const_now(expr_t *e, int32_t *out)
{
    val_t v;
    if (eval(e, &v, 1)) return -1;
    if (v.sym) { err("constant expression required"); return -1; }
    *out = v.add;
    return 0;
}

/* ----------------------------------------------------------------- operands */
enum { OPK_NONE, OPK_REG, OPK_IMM, OPK_IND, OPK_IDX, OPK_POST, OPK_PRE, OPK_ABS, OPK_BARE, OPK_LIST };
typedef struct { int kind, reg, force16, mask; expr_t *e; } opnd_t;

static int parse_reg_at(const char **pp)
{
    const char *p = skipws(*pp);
    if (!isids((unsigned char)*p)) return -1;
    const char *s = p;
    while (isidc((unsigned char)*p)) p++;
    char *nm = xstrndup(s, p - s);
    int r = reg_lookup(nm);
    free(nm);
    if (r >= 0) *pp = p;
    return r;
}

static int parse_operand(const char **pp, opnd_t *o)
{
    const char *p = skipws(*pp);
    memset(o, 0, sizeof *o);
    o->reg = -1;
    if (!*p) { o->kind = OPK_NONE; return 0; }
    if (*p == '{') {
        p++;
        o->kind = OPK_LIST;
        for (;;) {
            int r = parse_reg_at(&p);
            if (r < 0) { err("register expected in list"); break; }
            int r2 = r;
            p = skipws(p);
            if (*p == '-') { p++; r2 = parse_reg_at(&p); if (r2 < 0) { err("register expected"); break; } }
            for (int i = r; i <= r2; i++) o->mask |= 1 << i;
            p = skipws(p);
            if (*p == ',') { p++; continue; }
            break;
        }
        p = skipws(p);
        if (*p == '}') p++; else err("missing '}'");
    } else if (*p == '#') {
        p++;
        if (*p == '#') { o->force16 = 1; p++; }
        o->kind = OPK_IMM;
        o->e = parse_expr(&p);
    } else if (*p == '-' && *skipws(p + 1) == '[') {
        p = skipws(p + 1) + 1;
        int r = parse_reg_at(&p);
        if (r < 0) err("register expected in -[...]");
        p = skipws(p);
        if (*p == ']') p++; else err("missing ']'");
        o->kind = OPK_PRE; o->reg = r;
    } else if (*p == '[') {
        p++;
        const char *q = p;
        int r = parse_reg_at(&q);
        if (r >= 0) {
            p = skipws(q);
            o->reg = r;
            if (*p == '+' || *p == '-') {
                if (*p == '+') p++;
                o->e = parse_expr(&p);          /* a leading '-' is parsed as unary minus */
                o->kind = OPK_IDX;
            } else o->kind = OPK_IND;
            p = skipws(p);
            if (*p == ']') p++; else err("missing ']'");
            if (o->kind == OPK_IND) {
                p = skipws(p);
                if (*p == '+') { p++; o->kind = OPK_POST; }
            }
        } else {
            o->kind = OPK_ABS;
            o->e = parse_expr(&p);
            p = skipws(p);
            if (*p == ']') p++; else err("missing ']'");
        }
    } else {
        int r = parse_reg_at(&p);
        if (r >= 0) { o->kind = OPK_REG; o->reg = r; }
        else { o->kind = OPK_BARE; o->e = parse_expr(&p); }
    }
    *pp = p;
    return 0;
}

/* ------------------------------------------------------------ instructions */
typedef enum {
    K_ALU, K_SHIFT, K_LDB, K_ST, K_MULDIV, K_UNARY, K_JMP, K_LEA, K_XCHG, K_CTL, K_TRAP,
    K_MFSR, K_MTSR, K_MAPW, K_MAPR, K_LDU, K_STU, K_PUSHM, K_POPM, K_PUSH, K_POP, K_CLR,
    K_SETCC, K_BCC, K_TSTR
} kind_t;
typedef struct { const char *name; kind_t k; int op, sub; } mn_t;
static const mn_t mntab[] = {
    {"mov", K_ALU, OP_MOV, 0}, {"ld", K_ALU, OP_MOV, 0}, {"add", K_ALU, OP_ADD, 0}, {"adc", K_ALU, OP_ADC, 0},
    {"sub", K_ALU, OP_SUB, 0}, {"sbc", K_ALU, OP_SBC, 0}, {"and", K_ALU, OP_AND, 0}, {"or", K_ALU, OP_OR, 0},
    {"xor", K_ALU, OP_XOR, 0}, {"cmp", K_ALU, OP_CMP, 0}, {"tst", K_TSTR, OP_TST, 0},
    {"shl", K_SHIFT, OP_SHL, 0}, {"shr", K_SHIFT, OP_SHR, 0}, {"sar", K_SHIFT, OP_SAR, 0},
    {"ldb", K_LDB, OP_LDB, 0}, {"ldbs", K_LDB, OP_LDBS, 0},
    {"st", K_ST, OP_ST, 0}, {"stb", K_ST, OP_STB, 0},
    {"mul", K_MULDIV, 0, MD_MUL}, {"mulh", K_MULDIV, 0, MD_MULH}, {"mulhu", K_MULDIV, 0, MD_MULHU},
    {"div", K_MULDIV, 0, MD_DIV}, {"divu", K_MULDIV, 0, MD_DIVU}, {"mod", K_MULDIV, 0, MD_MOD}, {"modu", K_MULDIV, 0, MD_MODU},
    {"not", K_UNARY, 0, U_NOT}, {"neg", K_UNARY, 0, U_NEG}, {"sxt", K_UNARY, 0, U_SXT}, {"zxt", K_UNARY, 0, U_ZXT},
    {"swab", K_UNARY, 0, U_SWAB}, {"rol", K_UNARY, 0, U_ROL}, {"ror", K_UNARY, 0, U_ROR}, {"rcl", K_UNARY, 0, U_RCL},
    {"rcr", K_UNARY, 0, U_RCR}, {"inc", K_UNARY, 0, U_INC}, {"dec", K_UNARY, 0, U_DEC}, {"tstz", K_UNARY, 0, U_TSTZ},
    {"jmp", K_JMP, OP_JMP, 0}, {"call", K_JMP, OP_CALL, 0},
    {"jmpr", K_JMP, OP_JMP, 1}, {"callr", K_JMP, OP_CALL, 1},
    {"lea", K_LEA, 0, 0}, {"xchg", K_XCHG, 0, 0},
    {"nop", K_CTL, 0, CTL_NOP}, {"halt", K_CTL, 0, CTL_HALT}, {"ret", K_CTL, 0, CTL_RET}, {"reti", K_CTL, 0, CTL_RETI},
    {"ei", K_CTL, 0, CTL_EI}, {"di", K_CTL, 0, CTL_DI}, {"brk", K_CTL, 0, CTL_BRK}, {"wait", K_CTL, 0, CTL_WAIT},
    {"clc", K_CTL, 0, CTL_CLC}, {"sec", K_CTL, 0, CTL_SEC}, {"clv", K_CTL, 0, CTL_CLV},
    {"trap", K_TRAP, 0, 0}, {"mfsr", K_MFSR, 0, 0}, {"mtsr", K_MTSR, 0, 0},
    {"mapw", K_MAPW, 0, 0}, {"mapr", K_MAPR, 0, 0}, {"ldu", K_LDU, 0, 0}, {"stu", K_STU, 0, 0},
    {"pushm", K_PUSHM, 0, 0}, {"popm", K_POPM, 0, 0}, {"push", K_PUSH, 0, 0}, {"pop", K_POP, 0, 0},
    {"clr", K_CLR, 0, 0},
    {NULL, 0, 0, 0}
};

static int cc_lookup(const char *n)
{
    for (int i = 0; i < 16; i++) if (!strcmp(n, ysd_cc_names[i])) return i;
    if (!strcmp(n, "hs")) return CC_CS;
    if (!strcmp(n, "lo")) return CC_CC;
    if (!strcmp(n, "z")) return CC_EQ;
    if (!strcmp(n, "nz")) return CC_NE;
    if (!strcmp(n, "c")) return CC_CS;
    if (!strcmp(n, "nc")) return CC_CC;
    if (!strcmp(n, "ra") || !strcmp(n, "mp")) return CC_AL;
    return -1;
}

static item_t *emit_insn(uint16_t w, int nw, int ekind, expr_t *ext)
{
    item_t *it = new_item(IT_INSN);
    it->w = w; it->nw = nw; it->ekind = ekind; it->ext = ext;
    add_item(it);
    return it;
}

static int try_const(expr_t *e, int32_t *out)
{
    val_t v;
    if (eval(e, &v, 0) || v.sym) return -1;
    *out = v.add;
    return 0;
}
static expr_t *ext_neg(expr_t *e) { return mk_un('-', e); }

/* encode a "source"-style operand into (x, b, ext, ekind) */
static int enc_src(const opnd_t *o, int shift, int *x, int *b, expr_t **ext, int *ekind)
{
    *ext = NULL; *ekind = EK_NONE; *b = 0;
    switch (o->kind) {
    case OPK_REG:  *x = M_REG; *b = o->reg; return 0;
    case OPK_IMM: {
        int32_t v;
        if (!o->force16 && try_const(o->e, &v)==0) {
            int16_t s = (int16_t)(v & 0xFFFF);
            if (shift ? (v >= 0 && v <= 15) : (s >= -8 && s <= 7)) { *x = M_IMM4; *b = shift ? (v & 15) : (s & 15); return 0; }
        }
        *x = M_IMM16; *ext = o->e; *ekind = EK_ABS16; return 0;
    }
    case OPK_IND:  *x = M_IND; *b = o->reg; return 0;
    case OPK_IDX:  *x = M_IDX; *b = o->reg; *ext = o->e; *ekind = EK_ABS16; return 0;
    case OPK_POST: *x = M_POSTINC; *b = o->reg; return 0;
    case OPK_PRE:  *x = M_PREDEC; *b = o->reg; return 0;
    case OPK_ABS:  *x = M_ABS; *ext = o->e; *ekind = EK_ABS16; return 0;
    }
    return -1;
}

static void need_reg(const opnd_t *o, const char *m)
{
    if (o->kind != OPK_REG) err("%s: register operand expected", m);
}

static void assemble_insn(const char *mn, const char *args)
{
    const mn_t *m = NULL;
    for (const mn_t *t = mntab; t->name; t++) if (!strcmp(t->name, mn)) { m = t; break; }
    int cc = -1;
    kind_t kind;
    int op = 0, sub = 0;
    if (m) { kind = m->k; op = m->op; sub = m->sub; }
    else {
        size_t n = strlen(mn);
        if (n > 1 && mn[0] == 'j' && (cc = cc_lookup(mn + 1)) >= 0) { kind = K_JMP; op = OP_JMP; }
        else if (n > 4 && !strncmp(mn, "call", 4) && (cc = cc_lookup(mn + 4)) >= 0) { kind = K_JMP; op = OP_CALL; }
        else if (n > 3 && !strncmp(mn, "set", 3) && (cc = cc_lookup(mn + 3)) >= 0) { kind = K_SETCC; }
        else if (n > 1 && mn[0] == 'b' && (cc = cc_lookup(mn + 1)) >= 0) { kind = K_BCC; }
        else { err("unknown instruction '%s'", mn); return; }
    }
    opnd_t o1, o2;
    const char *p = args;
    parse_operand(&p, &o1);
    p = skipws(p);
    if (*p == ',') { p++; parse_operand(&p, &o2); } else memset(&o2, 0, sizeof o2);
    p = skipws(p);
    if (*p) err("junk after operands: '%s'", p);
    int x, b, ek;
    expr_t *ext;

    switch (kind) {
    case K_ALU: case K_SHIFT: case K_LDB: {
        if (op == OP_MOV && o1.kind >= OPK_IND && o1.kind <= OPK_ABS && o2.kind == OPK_REG) {   /* mov [mem],reg == st reg,[mem] */
            enc_src(&o1, 0, &x, &b, &ext, &ek);
            emit_insn(I_ENC(OP_ST, o2.reg, b, x), ext ? 2 : 1, ek, ext);
            break;
        }
        need_reg(&o1, mn);
        if (o2.kind == OPK_NONE || o2.kind == OPK_BARE || o2.kind == OPK_LIST) { err("%s: bad source operand", mn); return; }
        if (enc_src(&o2, kind == K_SHIFT, &x, &b, &ext, &ek)) { err("%s: bad source operand", mn); return; }
        if (kind == K_LDB && x == M_IMM4) { x = M_IMM16; ext = o2.e; ek = EK_ABS16; }
        emit_insn(I_ENC(op, o1.reg, b, x), ext ? 2 : 1, ek, ext);
        break;
    }
    case K_TSTR:   /* tst rd[,src] */
        need_reg(&o1, mn);
        if (o2.kind == OPK_NONE) { emit_insn(I_ENC(OP_TST, o1.reg, o1.reg, M_REG), 1, EK_NONE, NULL); break; }
        if (enc_src(&o2, 0, &x, &b, &ext, &ek)) { err("%s: bad source operand", mn); return; }
        emit_insn(I_ENC(OP_TST, o1.reg, b, x), ext ? 2 : 1, ek, ext);
        break;
    case K_ST: {
        need_reg(&o1, mn);
        if (o2.kind < OPK_IND || o2.kind > OPK_ABS || o2.kind == OPK_BARE) { err("%s: memory destination expected", mn); return; }
        enc_src(&o2, 0, &x, &b, &ext, &ek);
        emit_insn(I_ENC(op, o1.reg, b, x), ext ? 2 : 1, ek, ext);
        break;
    }
    case K_PUSH:
        need_reg(&o1, mn);
        emit_insn(I_ENC(OP_ST, o1.reg, 15, M_PREDEC), 1, EK_NONE, NULL);
        break;
    case K_POP:
        need_reg(&o1, mn);
        emit_insn(I_ENC(OP_MOV, o1.reg, 15, M_POSTINC), 1, EK_NONE, NULL);
        break;
    case K_CLR:
        need_reg(&o1, mn);
        emit_insn(I_ENC(OP_MOV, o1.reg, 0, M_IMM4), 1, EK_NONE, NULL);
        break;
    case K_MULDIV:
        need_reg(&o1, mn); need_reg(&o2, mn);
        emit_insn(I_ENC(OP_MULDIV, o1.reg < 0 ? 0 : o1.reg, o2.reg < 0 ? 0 : o2.reg, sub), 1, EK_NONE, NULL);
        break;
    case K_UNARY:
        need_reg(&o1, mn);
        emit_insn(I_ENC(OP_UNARY, o1.reg < 0 ? 0 : o1.reg, sub, 0), 1, EK_NONE, NULL);
        break;
    case K_JMP: {
        int acc = cc >= 0 ? cc : CC_AL;
        if (sub == 1 || o1.kind == OPK_BARE) {      /* jmpr / callr / label */
            if (o1.kind != OPK_BARE) { err("%s: label expected", mn); return; }
            if (sub == 1) emit_insn(I_ENC(op, acc, 0, M_PCREL), 2, EK_PCREL16, o1.e);
            else emit_insn(I_ENC(op, acc, 0, M_IMM16), 2, EK_ABS16, o1.e);
            break;
        }
        if (o1.kind == OPK_IMM) { emit_insn(I_ENC(op, acc, 0, M_IMM16), 2, EK_ABS16, o1.e); break; }
        if (o1.kind == OPK_NONE || o1.kind == OPK_LIST || enc_src(&o1, 0, &x, &b, &ext, &ek)) { err("%s: bad target", mn); return; }
        emit_insn(I_ENC(op, acc, b, x), ext ? 2 : 1, ek, ext);
        break;
    }
    case K_BCC: {
        if (o1.kind != OPK_BARE) { err("%s: label expected", mn); return; }
        item_t *it = emit_insn(I_ENC_BCC(cc, 0), 1, EK_NONE, o1.e);
        it->relax = 1; it->cc = cc;
        break;
    }
    case K_SETCC:
        need_reg(&o1, mn);
        emit_insn(I_ENC(OP_SCC, o1.reg, cc, 0), 1, EK_NONE, NULL);
        break;
    case K_LEA:
        need_reg(&o1, mn);
        if (o2.kind == OPK_BARE) { emit_insn(I_ENC(OP_LEA, o1.reg, 0, M_PCREL), 2, EK_PCREL16, o2.e); break; }
        if (o2.kind == OPK_IND) { emit_insn(I_ENC(OP_LEA, o1.reg, o2.reg, M_IND), 1, EK_NONE, NULL); break; }
        if (o2.kind == OPK_IDX) { emit_insn(I_ENC(OP_LEA, o1.reg, o2.reg, M_IDX), 2, EK_ABS16, o2.e); break; }
        err("lea: [reg], [reg+disp] or label expected");
        break;
    case K_XCHG:
        need_reg(&o1, mn);
        if (o2.kind == OPK_REG) { emit_insn(I_ENC(OP_XCHG, o1.reg, o2.reg, M_REG), 1, EK_NONE, NULL); break; }
        if (o2.kind >= OPK_IND && o2.kind <= OPK_ABS) {
            enc_src(&o2, 0, &x, &b, &ext, &ek);
            emit_insn(I_ENC(OP_XCHG, o1.reg, b, x), ext ? 2 : 1, ek, ext);
            break;
        }
        err("xchg: register or memory operand expected");
        break;
    case K_CTL:
        emit_insn(I_ENC(OP_SYS, sub, 0, SYS_CTL), 1, EK_NONE, NULL);
        break;
    case K_TRAP: {
        int32_t v;
        if (o1.kind != OPK_IMM || const_now(o1.e, &v) || v < 0 || v > 15) { err("trap #n (0..15) expected"); return; }
        emit_insn(I_ENC(OP_SYS, v, 0, SYS_TRAP), 1, EK_NONE, NULL);
        break;
    }
    case K_MFSR: case K_MTSR: {
        /* mfsr rd,sr / mtsr sr,rs */
        opnd_t *rr = kind == K_MFSR ? &o1 : &o2, *sr = kind == K_MFSR ? &o2 : &o1;
        need_reg(rr, mn);
        int srn = -1;
        if (sr->kind == OPK_BARE && sr->e->op == 's') {
            for (int i = 0; i < 16; i++) if (!strcmp(sr->e->sym->name, ysd_sr_names[i])) srn = i;
        }
        if (srn < 0) {
            int32_t v;
            if (sr->kind == OPK_NONE || sr->e == NULL || const_now(sr->e, &v) || v < 0 || v > 15) { err("%s: special register expected", mn); return; }
            srn = v;
        }
        emit_insn(I_ENC(OP_SYS, rr->reg, srn, kind == K_MFSR ? SYS_MFSR : SYS_MTSR), 1, EK_NONE, NULL);
        break;
    }
    case K_MAPW: case K_MAPR:
        need_reg(&o1, mn); need_reg(&o2, mn);
        emit_insn(I_ENC(OP_SYS, o1.reg, o2.reg, kind == K_MAPW ? SYS_MAPW : SYS_MAPR), 1, EK_NONE, NULL);
        break;
    case K_LDU: case K_STU:
        need_reg(&o1, mn);
        if (o2.kind != OPK_IND) { err("%s: [reg] expected", mn); return; }
        emit_insn(I_ENC(OP_SYS, o1.reg, o2.reg, kind == K_LDU ? SYS_LDU : SYS_STU), 1, EK_NONE, NULL);
        break;
    case K_PUSHM: case K_POPM: {
        item_t *it;
        if (o1.kind == OPK_LIST) it = emit_insn(I_ENC(kind == K_PUSHM ? OP_PUSHM : OP_POPM, 0, 0, 0), 2, EK_ABS16, mk_num(o1.mask & 0x7FFF));
        else if (o1.kind == OPK_IMM) { it = emit_insn(I_ENC(kind == K_PUSHM ? OP_PUSHM : OP_POPM, 0, 0, 0), 2, EK_ABS16, o1.e); }
        else { err("%s: #mask or {reglist} expected", mn); return; }
        it->absconst = 1;
        break;
    }
    }
}

/* ---------------------------------------------------------------- directives */
typedef struct { char *name; char **params; char **defs; int np; char **body; int nbody; } macro_t;
static macro_t *macros; static int nmacros;

typedef struct src {
    char **lines; int n, i;
    const char *file; int line0;
    int is_macro;
    struct src *up;
} src_t;
static src_t *srcstk;

static void push_lines(char **lines, int n, const char *file, int line0, int is_macro)
{
    src_t *s = xcalloc(1, sizeof *s);
    s->lines = lines; s->n = n; s->file = file; s->line0 = line0; s->is_macro = is_macro; s->up = srcstk;
    srcstk = s;
}
static void push_file(const char *path, const char **incdirs, int ninc)
{
    size_t len;
    char *txt = NULL;
    if (!strcmp(path, "-")) {
        buf_t b = {0}; char tmp[4096]; size_t n;
        while ((n = fread(tmp, 1, sizeof tmp, stdin)) > 0) buf_put(&b, tmp, n);
        buf_put8(&b, 0);
        txt = (char *)b.p; len = b.len;
    } else txt = read_file(path, &len);
    char *full = NULL;
    if (!txt) {
        for (int i = 0; i < ninc && !txt; i++) {
            full = xsprintf("%s/%s", incdirs[i], path);
            txt = read_file(full, &len);
        }
    }
    if (!txt) { err("cannot open '%s'", path); return; }
    char **lines = NULL; int n = 0, cap = 0;
    for (char *p = txt; *p;) {
        char *e = strchr(p, '\n');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (n == cap) { cap = cap ? cap * 2 : 256; lines = xrealloc(lines, sizeof(char *) * cap); }
        if (l && p[l - 1] == '\r') l--;
        lines[n++] = xstrndup(p, l);
        p += e ? l + (p[l] == '\r' ? 2 : 1) : l;
        if (!e) break;
    }
    push_lines(lines, n, xstrdup(full ? full : path), 1, 0);
}

static char *strip_comment(char *s)
{
    int q = 0;
    for (char *p = s; *p; p++) {
        if (q) { if (*p == '\\' && p[1]) p++; else if (*p == q) q = 0; continue; }
        if (*p == '"' || *p == '\'') { q = *p; continue; }
        if (*p == ';') { *p = 0; break; }
        if (*p == '/' && p[1] == '/') { *p = 0; break; }
    }
    return s;
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) *--e = 0;
    return s;
}

static int parse_string(const char **pp, buf_t *out)
{
    const char *p = skipws(*pp);
    if (*p != '"') { err("string expected"); return -1; }
    p++;
    while (*p && *p != '"') { int c = esc_char(&p); buf_put8(out, c); }
    if (*p == '"') p++; else err("unterminated string");
    *pp = p;
    return 0;
}

static macro_t *macro_find(const char *n)
{
    for (int i = 0; i < nmacros; i++) if (!strcmp(macros[i].name, n)) return &macros[i];
    return NULL;
}

/* split args by comma at top level (respect quotes / brackets) */
static int split_args(const char *s, char ***out)
{
    char **v = NULL; int n = 0;
    const char *p = s;
    while (*p) {
        const char *st = p; int depth = 0, q = 0;
        while (*p && (q || depth || *p != ',')) {
            if (q) { if (*p == '\\' && p[1]) p++; else if (*p == q) q = 0; }
            else if (*p == '"' || *p == '\'') q = *p;
            else if (*p == '(' || *p == '[' || *p == '{') depth++;
            else if (*p == ')' || *p == ']' || *p == '}') depth--;
            p++;
        }
        char *a = xstrndup(st, p - st);
        v = xrealloc(v, sizeof(char *) * (n + 1));
        v[n++] = xstrdup(trim(a));
        free(a);
        if (*p == ',') p++;
    }
    *out = v;
    return n;
}

static int macro_uniq;
static char *subst_macro(const char *line, macro_t *m, char **args, int na, int uid)
{
    buf_t b = {0};
    for (const char *p = line; *p;) {
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == '@') { char t[16]; snprintf(t, sizeof t, "%d", uid); buf_put(&b, t, strlen(t)); p++; continue; }
            if (isdigit((unsigned char)*p)) {
                int k = *p - '1';
                if (k >= 0 && k < na) buf_put(&b, args[k], strlen(args[k]));
                p++;
                continue;
            }
            const char *s = p;
            while (isidc((unsigned char)*p)) p++;
            int found = 0;
            for (int i = 0; i < m->np; i++) {
                if (strlen(m->params[i]) == (size_t)(p - s) && !strncmp(m->params[i], s, p - s)) {
                    const char *val = i < na ? args[i] : (m->defs[i] ? m->defs[i] : "");
                    buf_put(&b, val, strlen(val));
                    found = 1;
                    break;
                }
            }
            if (!found) { buf_put8(&b, '\\'); buf_put(&b, s, p - s); }
            continue;
        }
        buf_put8(&b, *p++);
    }
    buf_put8(&b, 0);
    return (char *)b.p;
}

#define MAXCOND 64
static int condstk[MAXCOND], condtop;     /* each: 1 active, 0 inactive-searching, 2 done/inactive */

static int is_active(void) { for (int i = 0; i < condtop; i++) if (condstk[i] != 1) return 0; return 1; }

static const char **incdirs; static int nincdirs;

static void set_section(const char *name, uint32_t flags)
{
    cur = sec_find(name, flags, 1);
}

static void do_directive(char *dir, const char *args);
static void process_line(char *line);

static void collect_block(const char *begin1, const char *begin2, const char *end1, const char *end2, char ***body, int *nbody)
{
    int depth = 1; char **v = NULL; int n = 0;
    while (srcstk) {
        src_t *s = srcstk;
        if (s->i >= s->n) { srcstk = s->up; continue; }
        char *l = xstrdup(s->lines[s->i++]);
        char *t = trim(strip_comment(xstrdup(l)));
        char w[32]; int k = 0;
        while (t[k] && !isspace((unsigned char)t[k]) && k < 31) { w[k] = t[k]; k++; }
        w[k] = 0;
        if (!strcmp(w, begin1) || (begin2 && !strcmp(w, begin2))) depth++;
        else if (!strcmp(w, end1) || (end2 && !strcmp(w, end2))) { if (--depth == 0) break; }
        v = xrealloc(v, sizeof(char *) * (n + 1));
        v[n++] = l;
    }
    if (depth) err("missing %s", end1);
    *body = v; *nbody = n;
}

static void do_directive(char *dir, const char *args)
{
    const char *p = args;
    if (!strcmp(dir, ".text")) { set_section(".text", SF_EXEC); return; }
    if (!strcmp(dir, ".data")) { set_section(".data", SF_WRITE); return; }
    if (!strcmp(dir, ".bss"))  { set_section(".bss", SF_WRITE | SF_BSS); return; }
    if (!strcmp(dir, ".rodata")) { set_section(".rodata", 0); return; }
    if (!strcmp(dir, ".section")) {
        p = skipws(p);
        const char *s = p;
        while (*p && *p != ',' && !isspace((unsigned char)*p)) p++;
        char *nm = xstrndup(s, p - s);
        uint32_t fl = 0;
        p = skipws(p);
        if (*p == ',') {
            p = skipws(p + 1);
            if (*p == '"') p++;
            for (; *p && *p != '"'; p++) { if (*p == 'x') fl |= SF_EXEC; else if (*p == 'w') fl |= SF_WRITE; else if (*p == 'b') fl |= SF_BSS; }
        } else if (!strcmp(nm, ".bss")) fl = SF_WRITE | SF_BSS;
        else if (!strncmp(nm, ".text", 5)) fl = SF_EXEC;
        else if (!strncmp(nm, ".data", 5)) fl = SF_WRITE;
        set_section(nm, fl);
        return;
    }
    if (!strcmp(dir, ".global") || !strcmp(dir, ".globl") || !strcmp(dir, ".extern") || !strcmp(dir, ".weak")) {
        int bind = !strcmp(dir, ".weak") ? BIND_WEAK : BIND_GLOBAL;
        for (;;) {
            p = skipws(p);
            const char *s = p;
            while (isidc((unsigned char)*p)) p++;
            if (p == s) { err("symbol name expected"); return; }
            char *nm = xstrndup(s, p - s);
            sym_t *y = sym_get(nm);
            if (!(!strcmp(dir, ".extern") && y->bind)) y->bind = bind;
            y->referenced = 1;
            free(nm);
            p = skipws(p);
            if (*p == ',') { p++; continue; }
            break;
        }
        return;
    }
    if (!strcmp(dir, ".equ") || !strcmp(dir, ".set")) {
        p = skipws(p);
        const char *s = p;
        while (isidc((unsigned char)*p)) p++;
        char *nm = xstrndup(s, p - s);
        p = skipws(p);
        if (*p != ',') { err(".equ name,expr"); return; }
        p++;
        sym_t *y = sym_get(nm);
        free(nm);
        if (y->kind != SK_UNDEF && y->kind != SK_EQU) { err("symbol '%s' redefined", y->name); return; }
        y->kind = SK_EQU;
        y->val = parse_expr(&p);
        return;
    }
    if (!strcmp(dir, ".reg")) {
        p = skipws(p);
        const char *s = p;
        while (isidc((unsigned char)*p)) p++;
        char *nm = xstrndup(s, p - s);
        p = skipws(p);
        if (*p == ',') p++;
        int r = parse_reg_at(&p);
        if (r < 0) { err(".reg alias,rN"); return; }
        sym_t *y = sym_get(nm);
        y->kind = SK_REG; y->reg = r;
        free(nm);
        return;
    }
    if (!strcmp(dir, ".word") || !strcmp(dir, ".short") || !strcmp(dir, ".byte")) {
        int w = !strcmp(dir, ".byte") ? 1 : 2;
        for (;;) {
            p = skipws(p);
            if (!*p) break;
            if (*p == '"' && w == 1) {
                buf_t b = {0};
                parse_string(&p, &b);
                item_t *it = new_item(IT_BYTES); it->bytes = b.p; it->nbytes = b.len; add_item(it);
            } else {
                item_t *it = new_item(IT_EXPR);
                it->e = parse_expr(&p); it->width = w;
                add_item(it);
            }
            p = skipws(p);
            if (*p == ',') { p++; continue; }
            break;
        }
        return;
    }
    if (!strcmp(dir, ".ascii") || !strcmp(dir, ".asciz") || !strcmp(dir, ".string")) {
        for (;;) {
            buf_t b = {0};
            if (parse_string(&p, &b)) return;
            if (strcmp(dir, ".ascii")) buf_put8(&b, 0);
            item_t *it = new_item(IT_BYTES); it->bytes = b.p; it->nbytes = b.len; add_item(it);
            p = skipws(p);
            if (*p == ',') { p++; continue; }
            break;
        }
        return;
    }
    if (!strcmp(dir, ".space") || !strcmp(dir, ".skip") || !strcmp(dir, ".fill")) {
        item_t *it = new_item(IT_SPACE);
        it->e = parse_expr(&p);
        p = skipws(p);
        if (*p == ',') { p++; it->e2 = parse_expr(&p); }
        add_item(it);
        return;
    }
    if (!strcmp(dir, ".align") || !strcmp(dir, ".even")) {
        int32_t v = 2;
        if (!strcmp(dir, ".align")) { expr_t *e = parse_expr(&p); if (const_now(e, &v)) return; }
        if (v < 1 || (v & (v - 1))) { err(".align needs a power of two"); return; }
        item_t *it = new_item(IT_ALIGN);
        it->align = v;
        if ((uint32_t)v > secs[cur].align) secs[cur].align = v;
        add_item(it);
        return;
    }
    if (!strcmp(dir, ".org")) {
        item_t *it = new_item(IT_ORG);
        it->e = parse_expr(&p);
        add_item(it);
        return;
    }
    if (!strcmp(dir, ".comm") || !strcmp(dir, ".lcomm")) {
        p = skipws(p);
        const char *s = p;
        while (isidc((unsigned char)*p)) p++;
        char *nm = xstrndup(s, p - s);
        p = skipws(p);
        if (*p == ',') p++;
        int32_t sz = 0, al = 2;
        expr_t *e = parse_expr(&p);
        if (const_now(e, &sz)) return;
        p = skipws(p);
        if (*p == ',') { p++; e = parse_expr(&p); if (const_now(e, &al)) return; }
        sym_t *y = sym_get(nm);
        free(nm);
        if (!strcmp(dir, ".lcomm")) {
            int save = cur;
            cur = sec_find(".bss", SF_WRITE | SF_BSS, 1);
            item_t *a = new_item(IT_ALIGN); a->align = al < 1 ? 1 : al; add_item(a);
            if ((uint32_t)al > secs[cur].align) secs[cur].align = al;
            define_label(y);
            item_t *it = new_item(IT_SPACE); it->e = mk_num(sz); add_item(it);
            cur = save;
        } else {
            if (y->kind == SK_UNDEF) { y->kind = SK_COMMON; y->csize = sz; y->calign = al; y->bind = BIND_GLOBAL; }
            else if (y->kind == SK_COMMON) { if ((uint32_t)sz > y->csize) y->csize = sz; }
            else err("symbol '%s' redefined", y->name);
        }
        return;
    }
    if (!strcmp(dir, ".incbin")) {
        buf_t nm = {0};
        if (parse_string(&p, &nm)) return;
        buf_put8(&nm, 0);
        size_t len;
        char *d = read_file((char *)nm.p, &len);
        char *full = NULL;
        for (int i = 0; !d && i < nincdirs; i++) { full = xsprintf("%s/%s", incdirs[i], (char *)nm.p); d = read_file(full, &len); }
        if (!d) { err("cannot read '%s'", (char *)nm.p); return; }
        item_t *it = new_item(IT_BYTES); it->bytes = (uint8_t *)d; it->nbytes = len; add_item(it);
        return;
    }
    if (!strcmp(dir, ".include")) {
        buf_t nm = {0};
        if (parse_string(&p, &nm)) return;
        buf_put8(&nm, 0);
        push_file((char *)nm.p, incdirs, nincdirs);
        return;
    }
    if (!strcmp(dir, ".macro")) {
        p = skipws(p);
        const char *s = p;
        while (isidc((unsigned char)*p)) p++;
        macro_t m = {0};
        m.name = xstrndup(s, p - s);
        for (char *t = m.name; *t; t++) *t = tolower((unsigned char)*t);
        char **pa; int np = split_args(p, &pa);
        m.params = xcalloc(np + 1, sizeof(char *)); m.defs = xcalloc(np + 1, sizeof(char *)); m.np = np;
        for (int i = 0; i < np; i++) {
            char *eq = strchr(pa[i], '=');
            if (eq) { *eq = 0; m.defs[i] = xstrdup(trim(eq + 1)); }
            m.params[i] = xstrdup(trim(pa[i]));
        }
        collect_block(".macro", NULL, ".endm", ".endmacro", &m.body, &m.nbody);
        macros = xrealloc(macros, sizeof(macro_t) * (nmacros + 1));
        macros[nmacros++] = m;
        return;
    }
    if (!strcmp(dir, ".rept")) {
        expr_t *e = parse_expr(&p);
        int32_t n;
        char **body; int nb;
        collect_block(".rept", NULL, ".endr", NULL, &body, &nb);
        if (const_now(e, &n)) return;
        for (int k = 0; k < n; k++) {
            char **cp = xmalloc(sizeof(char *) * (nb + 1));
            for (int i = 0; i < nb; i++) cp[i] = xstrdup(body[i]);
            push_lines(cp, nb, cur_file, cur_line, 1);
        }
        return;
    }
    if (!strcmp(dir, ".error")) { buf_t b = {0}; const char *q = p; parse_string(&q, &b); buf_put8(&b, 0); err("%s", (char *)b.p); return; }
    if (!strcmp(dir, ".end")) { srcstk = NULL; return; }
    err("unknown directive '%s'", dir);
}

static void process_line(char *raw)
{
    char *line = trim(strip_comment(raw));
    if (!*line) return;

    /* conditionals are handled first, even in inactive regions */
    {
        char w[16]; int k = 0;
        while (line[k] && !isspace((unsigned char)line[k]) && k < 15) { w[k] = line[k]; k++; }
        w[k] = 0;
        const char *rest = skipws(line + k);
        if (!strcmp(w, ".if") || !strcmp(w, ".ifdef") || !strcmp(w, ".ifndef")) {
            if (condtop >= MAXCOND) { err("conditionals nested too deeply"); return; }
            int val = 0;
            if (!is_active()) val = 2;
            else if (!strcmp(w, ".if")) { const char *q = rest; expr_t *e = parse_expr(&q); int32_t v = 0; const_now(e, &v); val = v ? 1 : 0; }
            else {
                sym_t *y = sym_find(rest);
                int def = y && (y->kind != SK_UNDEF);
                val = (!strcmp(w, ".ifdef") ? def : !def) ? 1 : 0;
            }
            condstk[condtop++] = val;
            return;
        }
        if (!strcmp(w, ".else") || !strcmp(w, ".elseif") || !strcmp(w, ".elif")) {
            if (!condtop) { err(".else without .if"); return; }
            int *c = &condstk[condtop - 1];
            int outer = 1;
            for (int i = 0; i < condtop - 1; i++) if (condstk[i] != 1) outer = 0;
            if (!outer) { *c = 2; return; }
            if (*c == 1) *c = 2;
            else if (*c == 0) {
                if (!strcmp(w, ".else")) *c = 1;
                else { const char *q = rest; expr_t *e = parse_expr(&q); int32_t v = 0; const_now(e, &v); *c = v ? 1 : 0; }
            }
            return;
        }
        if (!strcmp(w, ".endif")) { if (!condtop) err(".endif without .if"); else condtop--; return; }
    }
    if (!is_active()) {
        /* still need to skip macro/rept bodies */
        if (!strncmp(line, ".macro", 6) || !strncmp(line, ".rept", 5)) {
            char **b; int n;
            collect_block(".macro", ".rept", ".endm", ".endr", &b, &n);
        }
        return;
    }

    /* label(s) */
    for (;;) {
        char *p = line;
        if (isdigit((unsigned char)*p)) {
            char *q = p; while (isdigit((unsigned char)*q)) q++;
            if (*skipws(q) == ':' && q == p + 1) {
                int n = *p - '0';
                numlab[n]++;
                char nm[32]; snprintf(nm, sizeof nm, ".Ln%d$%d", n, numlab[n]);
                define_label(sym_get(nm));
                line = trim((char *)skipws(q) + 1);
                if (!*line) return;
                continue;
            }
            break;
        }
        if (!isids((unsigned char)*p)) break;
        char *q = p; while (isidc((unsigned char)*q)) q++;
        char *c = (char *)skipws(q);
        if (*c == ':' && c[1] != ':') {
            char *nm = xstrndup(p, q - p);
            define_label(sym_get(nm));
            free(nm);
            line = trim(c + 1);
            if (!*line) return;
            continue;
        }
        /* name = expr */
        if (*c == '=' && c[1] != '=') {
            char *nm = xstrndup(p, q - p);
            sym_t *y = sym_get(nm); free(nm);
            const char *e = c + 1;
            if (y->kind != SK_UNDEF && y->kind != SK_EQU) { err("symbol '%s' redefined", y->name); return; }
            y->kind = SK_EQU; y->val = parse_expr(&e);
            return;
        }
        break;
    }

    /* mnemonic / directive / macro */
    char *p = line;
    char *s = p;
    while (*p && !isspace((unsigned char)*p)) p++;
    char *mn = xstrndup(s, p - s);
    const char *args = skipws(p);
    for (char *t = mn; *t; t++) *t = tolower((unsigned char)*t);
    macro_t *m = macro_find(mn);
    if (m) {
        char **a; int na = split_args(args, &a);
        int uid = macro_uniq++;
        char **cp = xmalloc(sizeof(char *) * (m->nbody + 1));
        for (int i = 0; i < m->nbody; i++) cp[i] = subst_macro(m->body[i], m, a, na, uid);
        push_lines(cp, m->nbody, cur_file, cur_line, 1);
        return;
    }
    if (mn[0] == '.') do_directive(mn, args);
    else assemble_insn(mn, args);
    free(mn);
}

/* ------------------------------------------------------------------ layout */
static uint32_t item_size(item_t *it, uint32_t off)
{
    switch (it->kind) {
    case IT_LABEL: return 0;
    case IT_BYTES: return it->nbytes;
    case IT_EXPR:  return it->width;
    case IT_SPACE: { int32_t n = 0; if (const_now(it->e, &n)) return 0; if (n < 0) { err("negative .space"); return 0; } return n; }
    case IT_ALIGN: return (it->align - (off % it->align)) % it->align;
    case IT_ORG:   { int32_t n = 0; if (const_now(it->e, &n)) return 0; if ((uint32_t)n < off) { err(".org moves backwards"); return 0; } return n - off; }
    case IT_INSN:
        if (it->relax) return it->long_form ? 4 : 2;
        return it->nw * 2;
    }
    return 0;
}

static void layout(void)
{
    for (int s = 0; s < nsecs; s++) {
        uint32_t off = 0;
        for (int i = 0; i < secs[s].nitems; i++) {
            item_t *it = secs[s].items[i];
            cur_file = it->file; cur_line = it->line;
            it->off = off;
            if (it->kind == IT_LABEL) it->label->off = off;
            it->size = item_size(it, off);
            off += it->size;
        }
        secs[s].size = off;
    }
}

static void relax_all(void)
{
    for (int iter = 0; iter < 64; iter++) {
        phase_laid_out = 1;
        layout();
        int changed = 0;
        for (int s = 0; s < nsecs; s++)
            for (int i = 0; i < secs[s].nitems; i++) {
                item_t *it = secs[s].items[i];
                if (it->kind != IT_INSN || !it->relax || it->long_form) continue;
                cur_file = it->file; cur_line = it->line;
                val_t v;
                int ok = 0;
                if (!eval(it->ext, &v, 0) && v.sym && v.sym->kind == SK_LABEL && v.sym->sec == s) {
                    int32_t tgt = (int32_t)v.sym->off + v.add;
                    int32_t d = tgt - (int32_t)(it->off + 2);
                    if (!(d & 1) && d / 2 >= -256 && d / 2 <= 255) ok = 1;
                } else if (!eval(it->ext, &v, 0) && !v.sym) ok = 0;
                if (!ok) { it->long_form = 1; changed = 1; }
            }
        if (!changed) return;
    }
    die("branch relaxation did not converge");
}

/* ------------------------------------------------------------------ output */
static yof_sym_t *osym; static int nosym, cosym;

static int out_sym(sym_t *s)
{
    if (s->outidx >= 0) return s->outidx;
    if (nosym == cosym) { cosym = cosym ? cosym * 2 : 64; osym = xrealloc(osym, sizeof(yof_sym_t) * cosym); }
    yof_sym_t *y = &osym[nosym];
    memset(y, 0, sizeof *y);
    y->name = xstrdup(s->name);
    y->bind = s->bind;
    if (s->kind == SK_UNDEF && !y->bind) y->bind = BIND_GLOBAL;
    switch (s->kind) {
    case SK_LABEL: y->sect = s->sec; y->value = s->off; break;
    case SK_COMMON: y->sect = SYM_COMMON; y->value = s->calign; y->size = s->csize; break;
    case SK_EQU: {
        val_t v;
        if (!eval(s->val, &v, 1) && !v.sym) { y->sect = SYM_ABS; y->value = v.add; }
        else y->sect = SYM_UNDEF;
        break;
    }
    default: y->sect = SYM_UNDEF; break;
    }
    s->outidx = nosym;
    return nosym++;
}

static int sec_symbol(int sidx)
{
    sec_t *sc = &secs[sidx];
    if (sc->secsym >= 0) return sc->secsym;
    if (nosym == cosym) { cosym = cosym ? cosym * 2 : 64; osym = xrealloc(osym, sizeof(yof_sym_t) * cosym); }
    yof_sym_t *y = &osym[nosym];
    memset(y, 0, sizeof *y);
    y->name = xstrdup(sc->name);
    y->bind = BIND_LOCAL; y->sect = sidx; y->value = 0;
    sc->secsym = nosym;
    return nosym++;
}

static void add_reloc(int sidx, uint32_t off, int type, val_t *v)
{
    sec_t *sc = &secs[sidx];
    sc->rel = xrealloc(sc->rel, sizeof(yof_rel_t) * (sc->nrel + 1));
    yof_rel_t *r = &sc->rel[sc->nrel++];
    r->sect = sidx; r->off = off; r->type = type;
    sym_t *s = v->sym;
    if (s->kind == SK_LABEL && s->bind == BIND_LOCAL) { r->sym = sec_symbol(s->sec); r->addend = (int32_t)s->off + v->add; }
    else { r->sym = out_sym(s); r->addend = v->add; }
}

static void put16le(uint8_t *p, uint16_t v) { p[0] = v & 0xFF; p[1] = v >> 8; }

static void encode_all(void)
{
    for (int s = 0; s < nsecs; s++) {
        sec_t *sc = &secs[s];
        sc->data.len = 0;
        buf_put(&sc->data, NULL, sc->size);
        int bss = sc->flags & SF_BSS;
        for (int i = 0; i < sc->nitems; i++) {
            item_t *it = sc->items[i];
            cur_file = it->file; cur_line = it->line;
            uint8_t *d = sc->data.p + it->off;
            val_t v;
            switch (it->kind) {
            case IT_BYTES:
                if (bss) { err("initialised data in bss section '%s'", sc->name); break; }
                memcpy(d, it->bytes, it->nbytes);
                break;
            case IT_SPACE: {
                int32_t fill = 0;
                if (it->e2) const_now(it->e2, &fill);
                if (bss && fill) err("initialised data in bss section");
                memset(d, fill, it->size);
                break;
            }
            case IT_ALIGN:
                /* NOP words in code sections (0x0000 is NOP), zero elsewhere */
                memset(d, 0, it->size);
                break;
            case IT_EXPR:
                if (bss) { err("initialised data in bss section '%s'", sc->name); break; }
                if (eval(it->e, &v, 1)) break;
                if (v.sym) {
                    if (v.sym->kind == SK_UNDEF) v.sym->referenced = 1;
                    add_reloc(s, it->off, it->width == 1 ? R_ABS8 : R_ABS16, &v);
                } else {
                    if (it->width == 1) { if (v.add < -128 || v.add > 255) err("byte value %d out of range", v.add); d[0] = v.add & 0xFF; }
                    else { if (v.add < -32768 || v.add > 65535) err("word value %d out of range", v.add); put16le(d, v.add & 0xFFFF); }
                }
                break;
            case IT_INSN: {
                if (it->relax) {
                    if (!it->long_form) {
                        eval(it->ext, &v, 1);
                        int32_t dd = ((int32_t)v.sym->off + v.add - (int32_t)(it->off + 2)) / 2;
                        put16le(d, I_ENC_BCC(it->cc, dd));
                    } else {
                        put16le(d, I_ENC(OP_JMP, it->cc, 0, M_IMM16));
                        if (eval(it->ext, &v, 1)) break;
                        if (v.sym) add_reloc(s, it->off + 2, R_ABS16, &v);
                        else put16le(d + 2, v.add & 0xFFFF);
                    }
                    break;
                }
                put16le(d, it->w);
                if (it->nw == 2) {
                    if (eval(it->ext, &v, 1)) break;
                    if (it->ekind == EK_ABS16) {
                        if (v.sym) { if (it->absconst) err("constant required"); else add_reloc(s, it->off + 2, R_ABS16, &v); }
                        else {
                            if (v.add < -32768 || v.add > 65535) err("value %d does not fit in 16 bits", v.add);
                            put16le(d + 2, v.add & 0xFFFF);
                        }
                    } else if (it->ekind == EK_PCREL16) {
                        if (!v.sym) err("pc-relative operand must be a label");
                        else if (v.sym->kind == SK_LABEL && v.sym->sec == s) put16le(d + 2, ((int32_t)v.sym->off + v.add - (int32_t)(it->off + 4)) & 0xFFFF);
                        else add_reloc(s, it->off + 2, R_PCREL16, &v);
                    }
                }
                break;
            }
            default: break;
            }
        }
    }
}

static void collect_syms(sym_t *s, void *ud)
{
    (void)ud;
    if (s->kind == SK_REG) return;
    if (s->name[0] == '.' && s->name[1] == 'L' && !s->bind) return;
    if (s->bind == BIND_LOCAL && !opt_g) return;
    if (s->kind == SK_UNDEF) return;   /* imports are created by relocations */
    if (s->kind == SK_EQU) { if (s->bind) out_sym(s); return; }
    out_sym(s);
}

static void write_object(const char *path)
{
    yof_t o;
    memset(&o, 0, sizeof o);
    o.name = (char *)path;
    /* only referenced undefined symbols become imports; reloc creation already did out_sym */
    sym_foreach(collect_syms, NULL);
    /* promote local labels used by relocations were handled via section symbols */
    o.nsec = nsecs;
    o.sec = xcalloc(nsecs + 1, sizeof(yof_sec_t));
    int nrel = 0;
    for (int i = 0; i < nsecs; i++) {
        o.sec[i].name = secs[i].name; o.sec[i].flags = secs[i].flags;
        o.sec[i].align = secs[i].align; o.sec[i].size = secs[i].size; o.sec[i].data = secs[i].data.p;
        nrel += secs[i].nrel;
    }
    o.nsym = nosym; o.sym = osym;
    o.rel = xcalloc(nrel + 1, sizeof(yof_rel_t));
    for (int i = 0; i < nsecs; i++) for (int j = 0; j < secs[i].nrel; j++) o.rel[o.nrel++] = secs[i].rel[j];
    FILE *f = strcmp(path, "-") ? fopen(path, "wb") : stdout;
    if (!f) die("cannot write %s", path);
    yof_write(f, &o);
    if (f != stdout) fclose(f);
}

int main(int argc, char **argv)
{
    ysd_version_check(argc, argv, "ysd-as");
    const char *outp = "a.o";
    const char **inputs = NULL; int nin = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) outp = argv[++i];
        else if (!strcmp(argv[i], "-g")) opt_g = 1;
        else if (!strncmp(argv[i], "-I", 2)) { const char *d = argv[i][2] ? argv[i] + 2 : argv[++i]; incdirs = xrealloc(incdirs, sizeof(char *) * (nincdirs + 1)); incdirs[nincdirs++] = d; }
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            printf("usage: ysd-as [-V] [-g] [-I dir] [-o out.o] file.s ...   (use '-' for stdin)\n");
            return 0;
        } else { inputs = xrealloc(inputs, sizeof(char *) * (nin + 1)); inputs[nin++] = argv[i]; }
    }
    if (!nin) die("usage: ysd-as [-o out.o] file.s");
    set_section(".text", SF_EXEC);
    sec_find(".data", SF_WRITE, 1);
    sec_find(".bss", SF_WRITE | SF_BSS, 1);
    cur = 0;
    for (int k = nin - 1; k >= 0; k--) push_file(inputs[k], incdirs, nincdirs);
    while (srcstk) {
        src_t *s = srcstk;
        if (s->i >= s->n) { srcstk = s->up; continue; }
        cur_file = s->file; cur_line = s->line0 + s->i;
        if (s->is_macro) cur_line = s->line0;
        char *l = xstrdup(s->lines[s->i++]);
        process_line(l);
        free(l);
    }
    if (condtop) err("missing .endif");
    relax_all();
    encode_all();
    if (nerrors) return 1;
    write_object(outp);
    return nerrors ? 1 : 0;
}
