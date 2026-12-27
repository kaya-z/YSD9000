/* ============================================================
 * YSD9000_poc  mk09/dev/pas1.c
 * Version : 0.1.0
 * Date    : 2026-10-26
 * History :
 *   0.1.0  2026-10-26  Initial release.
 *   0.1.0  2026-12-26  abs of a longint: the call has one argument, not two (the compiler stopped with "the expression is too big").
 * ============================================================ */
/* pas1 : the Pascal front end of MK09 (it writes the intermediate language of cdef.h, like cc1).   pas1 [-o out.ir] file.pas
 *
 * The language is a subset of Pascal in the spirit of Pascal-S, with a few additions:
 *   program name[(files)];   label-less (no goto);   const (numbers, characters, strings), type, var, procedure, function (nested, with var parameters, forward);
 *   types: integer (16 bit), longint (32 bit), char, boolean, enumerations, subranges, array [a..b, ...] of t (also packed), record ... end (no variants),
 *          ^t (pointers: new, dispose, nil);   no real, set, file, string types, no procedures as parameters, no with
 *   statements: :=  begin..end  if  while  repeat  for to/downto  case (labels, ranges, else/otherwise)  procedure calls
 *   standard procedures: write writeln read readln new dispose halt;  functions: abs sqr odd ord chr succ pred eof eoln
 *   operators: + - * div mod and or xor not = <> < > <= >= (and, or, xor, not work on integers bit by bit)
 * A nested procedure reaches the variables of the procedures around it through a static link (the first, hidden parameter); a procedure that has nested
 * procedures keeps all its variables in one record in its frame.  Names: a global is _p_name, a procedure _p_name (nested: _p_name_n), the run time _pr_...
 * (lib/mk_pasrt.c).  The memory holds the declarations and the text of one statement at a time. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "a9lib.h"

/* ================================================================ memory */
typedef struct blk { struct blk *next; } blk_t;
typedef struct { blk_t *head; char *cur; unsigned left; } pool_t;
static pool_t perm, tmpp;

static void *xm(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) { fputs("pas1: out of memory\n", stderr); exit(1); }
    return p;
}
static void *palloc(pool_t *p, size_t n)
{
    char *r;
    n = (n + 1) & ~(size_t)1;
    if (n > p->left) {
        size_t sz = n > 1000 ? n : 1000;
        blk_t *b = xm(sizeof(blk_t) + sz);
        b->next = p->head; p->head = b;
        p->cur = (char *)(b + 1); p->left = sz;
    }
    r = p->cur; p->cur += n; p->left -= n;
    memset(r, 0, n);
    return r;
}
static void pfree(pool_t *p)
{
    while (p->head) { blk_t *n = p->head->next; free(p->head); p->head = n; }
    p->cur = NULL; p->left = 0;
}
static char *pstr(pool_t *p, const char *s) { return strcpy(palloc(p, strlen(s) + 1), s); }

/* ================================================================ errors */
static const char *cur_file = "?";
static int cur_line = 1, nerr;
static void err(const char *fmt, ...)
{
    va_list ap;
    char m[160];
    a9_snprintf(m, sizeof m, "%s:%d: error: ", cur_file, cur_line);
    fputs(m, stderr);
    va_start(ap, fmt); a9_vsn(m, sizeof m, fmt, ap); va_end(ap);
    fputs(m, stderr);
    fputc('\n', stderr);
    if (++nerr >= 10) { fputs("too many errors\n", stderr); exit(1); }
}
static void fatal(const char *fmt, ...)
{
    va_list ap;
    char m[160];
    a9_snprintf(m, sizeof m, "%s:%d: error: ", cur_file, cur_line);
    fputs(m, stderr);
    va_start(ap, fmt); a9_vsn(m, sizeof m, fmt, ap); va_end(ap);
    fputs(m, stderr);
    fputc('\n', stderr);
    exit(1);
}

/* ================================================================ lexer */
enum {
    T_EOF = 0, T_ID = 256, T_NUM, T_STR, T_ASSIGN, T_DOTDOT, T_LE, T_GE, T_NE,
    K_AND, K_ARRAY, K_BEGIN, K_CASE, K_CONST, K_DIV, K_DO, K_DOWNTO, K_ELSE, K_END, K_FOR, K_FORWARD, K_FUNCTION, K_IF, K_MOD, K_NIL, K_NOT, K_OF, K_OR,
    K_OTHERWISE, K_PACKED, K_PROCEDURE, K_PROGRAM, K_RECORD, K_REPEAT, K_THEN, K_TO, K_TYPE, K_UNTIL, K_VAR, K_WHILE, K_XOR
};
static const char *const kwnames[] = {
    "and", "array", "begin", "case", "const", "div", "do", "downto", "else", "end", "for", "forward", "function", "if", "mod", "nil", "not", "of", "or",
    "otherwise", "packed", "procedure", "program", "record", "repeat", "then", "to", "type", "until", "var", "while", "xor", 0
};
static int tk;                                    /* the current token */
static long tv;                                   /* its value (a number) */
static char tname[34];                            /* an identifier (lower case) */
static char tstr[258]; static int tslen;          /* a string */
static FILE *inf;
static int ch, ch2;                               /* the next characters */

static int rd(void)
{
    int c = fgetc(inf);
    if (c == '\n') cur_line++;
    return c;
}
static void adv(void) { ch = ch2; ch2 = rd(); }
static void next(void)
{
    for (;;) {
        while (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') adv();
        if (ch == '{') { while (ch != '}' && ch != EOF) adv(); if (ch == EOF) fatal("a comment is not closed"); adv(); continue; }
        if (ch == '(' && ch2 == '*') {
            adv(); adv();
            while (!(ch == '*' && ch2 == ')') && ch != EOF) adv();
            if (ch == EOF) fatal("a comment is not closed");
            adv(); adv();
            continue;
        }
        break;
    }
    if (ch == EOF) { tk = T_EOF; return; }
    if (isalpha(ch) || ch == '_') {
        int n = 0, i;
        while (isalnum(ch) || ch == '_') { if (n < 32) tname[n++] = tolower(ch); adv(); }
        tname[n] = 0;
        tk = T_ID;
        for (i = 0; kwnames[i]; i++) if (!strcmp(kwnames[i], tname)) { tk = K_AND + i; break; }
        return;
    }
    if (isdigit(ch) || ch == '$') {
        long v = 0;
        if (ch == '$') {
            adv();
            while (isxdigit(ch)) { v = v * 16 + (isdigit(ch) ? ch - '0' : tolower(ch) - 'a' + 10); adv(); }
        } else {
            while (isdigit(ch)) { v = v * 10 + ch - '0'; if (v > 2147483647L) fatal("the number is too big"); adv(); }
        }
        tk = T_NUM; tv = v;
        return;
    }
    if (ch == '\'') {
        int n = 0;
        adv();
        for (;;) {
            if (ch == EOF || ch == '\n') fatal("a string is not closed");
            if (ch == '\'') { adv(); if (ch == '\'') { if (n < 256) tstr[n++] = '\''; adv(); continue; } break; }
            if (n < 256) tstr[n++] = ch;
            adv();
        }
        tstr[n] = 0; tslen = n;
        tk = T_STR;
        return;
    }
    {
        int c = ch;
        adv();
        if (c == ':' && ch == '=') { adv(); tk = T_ASSIGN; return; }
        if (c == '.' && ch == '.') { adv(); tk = T_DOTDOT; return; }
        if (c == '<' && ch == '=') { adv(); tk = T_LE; return; }
        if (c == '>' && ch == '=') { adv(); tk = T_GE; return; }
        if (c == '<' && ch == '>') { adv(); tk = T_NE; return; }
        tk = c;
    }
}
static void expect(int t, const char *what)
{
    if (tk != t) { err("%s expected", what); return; }
    next();
}
static int accept(int t) { if (tk == t) { next(); return 1; } return 0; }

/* ================================================================ types and symbols */
typedef struct sym sym_t;
typedef struct ty {
    char k;                 /* i integer, l longint, c char, B boolean, e enumeration, s subrange, a array, r record, p pointer, n nil */
    char ir;                /* the letter of the stored scalar (c b i l u), 0 for an array or a record */
    int size;
    long lo, hi;            /* the range (ordinal types, index of an array) */
    struct ty *base;        /* the base of a subrange, the element of an array, the object of a pointer */
    struct ty *idx;         /* the index type of an array */
    sym_t *fields;          /* a record */
    char *fwd;              /* a pointer to a type that is not declared yet */
} ty_t;
struct sym {
    sym_t *next;            /* the scope list */
    sym_t *pnext;           /* the next formal parameter of a procedure; the next field of a record */
    char *name;
    char k;                 /* c constant, t type, v variable, p procedure, f function, F field */
    char where;             /* variable: g global, l local (in the frame), p parameter */
    char byref, fwdp;       /* var parameter; a forward procedure waiting for its body */
    char copied;            /* a parameter that is copied into the frame by the first statements */
    int poff;               /* the offset of a parameter (P poff) */
    ty_t *t;                /* the type (of a function: the type of the result) */
    long v;                 /* constant value; offset */
    char *str;              /* a string constant */
    int level;              /* the level of the procedure that owns a variable / of a procedure */
    char *label;            /* a procedure */
    sym_t *formals;         /* a procedure */
    int nformals;
    int pwords;             /* words of the parameters (without the static link) */
};
static ty_t ty_int, ty_long, ty_char, ty_bool, ty_nil;
static sym_t *syms;                               /* the scope list: the innermost first */

static ty_t *new_ty(char k, char ir, int size)
{
    ty_t *t = palloc(&perm, sizeof(ty_t));
    t->k = k; t->ir = ir; t->size = size;
    return t;
}
static sym_t *new_sym(const char *name, char k)
{
    sym_t *s = palloc(&perm, sizeof(sym_t));
    s->name = pstr(&perm, name); s->k = k;
    s->next = syms; syms = s;
    return s;
}
static sym_t *lookup(const char *name)
{
    sym_t *s;
    for (s = syms; s; s = s->next) if (s->k != 'F' && !strcmp(s->name, name)) return s;
    return NULL;
}
static int is_ord(const ty_t *t) { return t->k == 'i' || t->k == 'l' || t->k == 'c' || t->k == 'B' || t->k == 'e' || t->k == 's'; }
static int is_scalar(const ty_t *t) { return t->ir != 0; }
static int is_long(const ty_t *t) { return t->k == 'l' || (t->k == 's' && t->base->k == 'l'); }
static int is_intlike(const ty_t *t) { return t->k == 'i' || t->k == 'l' || (t->k == 's' && (t->base->k == 'i' || t->base->k == 'l')); }
static int is_bool(const ty_t *t) { return t->k == 'B' || (t->k == 's' && t->base->k == 'B'); }
static int is_char(const ty_t *t) { return t->k == 'c' || (t->k == 's' && t->base->k == 'c'); }
static int is_ptr(const ty_t *t) { return t->k == 'p' || t->k == 'n'; }
static char vlet(const ty_t *t) { return is_long(t) ? 'l' : is_ptr(t) ? 'u' : 'i'; }   /* the letter of the value in a register */
static const ty_t *root(const ty_t *t) { while (t->k == 's') t = t->base; return t; }
static int compat(const ty_t *a, const ty_t *b)       /* may values of these simple types be assigned or compared */
{
    a = root(a); b = root(b);
    if (is_intlike(a) && is_intlike(b)) return 1;
    return a == b;
}
static int talign(const ty_t *t)
{
    if (t->k == 'a') return talign(t->base);
    if (t->k == 'r') return 2;
    return t->size >= 2 ? 2 : 1;
}
static ty_t *make_sub(ty_t *base, long lo, long hi)
{
    ty_t *t = new_ty('s', 'i', 2);
    while (base->k == 's') base = base->base;
    t->base = base; t->lo = lo; t->hi = hi;
    if (lo > hi) err("empty range");
    if (base->k == 'l') { t->ir = 'l'; t->size = 4; }
    else if (lo >= 0 && hi <= 255) { t->ir = 'b'; t->size = 1; }
    else if (base->k == 'i' && lo >= -128 && hi <= 127) { t->ir = 'c'; t->size = 1; }
    else { t->ir = 'i'; t->size = 2; }
    return t;
}
static ty_t *str_type(int n)
{
    ty_t *t = new_ty('a', 0, n);
    t->base = &ty_char; t->idx = make_sub(&ty_int, 1, n);
    t->lo = 1; t->hi = n;
    return t;
}

/* ================================================================ output and expressions */
static FILE *outf;                                /* the intermediate file */
static FILE *body;                                /* the statements of the procedure that is compiled */
static char outname[120], bodyname[120];
static int labn, strn, procn;
static char fmtbuf[2000];

static char *fmt_(const char *fmt, ...)               /* a string in the pool of the statement */
{
    va_list ap;
    int r;
    va_start(ap, fmt); r = a9_vsn(fmtbuf, sizeof fmtbuf, fmt, ap); va_end(ap);
    if (r >= (int)sizeof fmtbuf - 1) fatal("the expression is too complicated");
    return pstr(&tmpp, fmtbuf);
}
static void ir(const char *fmt, ...)                 /* a line of the procedure */
{
    va_list ap;
    int r;
    va_start(ap, fmt); r = a9_vsn(fmtbuf, sizeof fmtbuf, fmt, ap); va_end(ap);
    if (r >= (int)sizeof fmtbuf - 1) fatal("the statement is too complicated");
    fputs(fmtbuf, body); fputc('\n', body);
}
static int newlab(void) { return ++labn; }

typedef struct ex { ty_t *t; int lv; int cst; long cv; char *s; } ex_s;
typedef ex_s *ex_t;      /* (a pointer: the compiler of MK09 does not pass structures by value) */
static ex_t new_ex(void) { return palloc(&tmpp, sizeof(ex_s)); }   /* lv: s is the address of a variable; else s is the value (cst: a constant, cv) */

static ex_t mk_const(ty_t *t, long v)
{
    ex_t e = new_ex();
    e->t = t; e->lv = 0; e->cst = 1; e->cv = v;
    e->s = fmt_("K%c %ld", is_long(t) ? 'l' : 'i', v);
    return e;
}
static ex_t mk_val(ty_t *t, char *s) { ex_t e = new_ex(); e->t = t; e->lv = 0; e->cst = 0; e->cv = 0; e->s = s; return e; }

/* the variables of the procedure that is compiled */
typedef struct {
    int level;              /* 0: the program */
    int loff;               /* bytes of the frame */
    int nested;             /* has nested procedures: all the variables are in the frame record at L 0 */
    int nv;                 /* the scalar variables that the code generator may put into registers */
    int voff[48]; char vlet_[48];
    sym_t *proc;            /* the procedure (NULL for the program) */
    int res;                /* the offset of the result of a function */
} ctx_t;
static ctx_t *cx;

static int alloc_local(int size)
{
    int o = cx->loff;
    cx->loff += (size + 1) & ~1;
    return o;
}
static int alloc_temp(char letter)
{
    int o = alloc_local(letter == 'l' ? 4 : 2);
    if (cx->nv < 48) { cx->voff[cx->nv] = o; cx->vlet_[cx->nv++] = letter; }
    return o;
}

/* the address of the frame record of the procedure of level k, as seen from the procedure that is compiled */
static char *frame_base(int k)
{
    char *s;
    int lev;
    if (k == cx->level) return fmt_("L 0");
    s = fmt_("Mu P 0");
    for (lev = cx->level - 1; lev > k; lev--) s = fmt_("Mu %s", s);
    return s;
}
static ex_t var_ref(sym_t *s)
{
    ex_t e = new_ex();
    char *a;
    e->t = s->t; e->lv = 1; e->cst = 0; e->cv = 0;
    if (s->where == 'g') a = fmt_("G %s 0", s->label);
    else if (s->level == cx->level) a = s->where == 'p' ? fmt_("P %ld", s->v) : fmt_("L %ld", s->v);
    else a = fmt_("+u %s Ki %ld", frame_base(s->level), s->v);
    if (s->byref) a = fmt_("Mu %s", a);
    e->s = a;
    return e;
}

static ex_t rvalue(ex_t e)                           /* the value of a variable */
{
    if (e->lv && is_scalar(e->t)) {
        e->s = fmt_("M%c %s", e->t->ir, e->s);
        e->lv = 0;
    }
    return e;
}
static ex_t to_long(ex_t e)
{
    if (is_long(e->t)) return e;
    if (e->cst) return mk_const(&ty_long, e->cv);
    return mk_val(&ty_long, fmt_("Xli %s", e->s));
}
/* a value for a variable (or a parameter) of the type t */
static char *coerce(ex_t e, ty_t *t, const char *what)
{
    e = rvalue(e);
    if (t->k == 'p') {
        if (e->t->k == 'n') return fmt_("Ku 0");
        if (e->t->k == 'p' && (e->t->base == t->base || !e->t->base || !t->base)) return e->s;
        err("%s: a pointer of another type", what);
        return e->s;
    }
    if (!is_scalar(t) || !is_scalar(e->t) || e->t->k == 'p' || e->t->k == 'n') { err("%s: the types do not fit", what); return e->s; }
    if (!compat(t, e->t)) { err("%s: the types do not fit", what); return e->s; }
    if (is_long(t)) return to_long(e)->s;
    if (is_long(e->t)) {
        if (e->cst) return fmt_("Ki %ld", e->cv);
        return fmt_("Xil %s", e->s);
    }
    return e->s;
}

/* ---- the constants: folded */
static int is_cst_ord(ex_t e) { return e->cst && is_ord(e->t); }

static ex_t expr(void);
static ex_t simple_expr(void);

static void ir_string(const char *s, int n, int lab)
{
    int i;
    fprintf(outf, "S .rodata\nS .align 2\nS .LP%d:\nS .byte ", lab);
    for (i = 0; i < n; i++) fprintf(outf, "%d,", (unsigned char)s[i]);
    fputs("0\nS .text\n", outf);
}
static ex_t string_ref(const char *s, int n)           /* the address of a string literal */
{
    ex_t e = new_ex();
    int lab = ++strn;
    ir_string(s, n, lab);
    e->t = str_type(n); e->lv = 1; e->cst = 0; e->cv = 0;
    e->s = fmt_("G .LP%d 0", lab);
    return e;
}

static const char *cmpop(int op, int *swap)
{
    *swap = 0;
    switch (op) { case '=': return "="; case T_NE: return "#"; case '<': return "<"; case '>': return ">"; case T_LE: return "{"; default: return "}"; }
}

static ex_t binary(int op, ex_t a, ex_t b)
{
    char l;
    int isrel = op == '=' || op == T_NE || op == '<' || op == '>' || op == T_LE || op == T_GE;
    a = rvalue(a); b = rvalue(b);
    if (isrel) {
        int sw;
        const char *o = cmpop(op, &sw);
        if (is_ptr(a->t) || is_ptr(b->t)) {
            if (!(is_ptr(a->t) && is_ptr(b->t)) || (op != '=' && op != T_NE)) err("pointers can only be compared with = and <>");
            return mk_val(&ty_bool, fmt_("%s%c %s %s", o, 'u', a->s, b->s));
        }
        if (!is_scalar(a->t) || !is_scalar(b->t)) { err("these values cannot be compared"); return mk_const(&ty_bool, 0); }
        if (a->cst && b->cst) {
            long x = a->cv, y = b->cv, r;
            r = op == '=' ? x == y : op == T_NE ? x != y : op == '<' ? x < y : op == '>' ? x > y : op == T_LE ? x <= y : x >= y;
            return mk_const(&ty_bool, r);
        }
        if (!compat(a->t, b->t)) err("these values cannot be compared (the types do not fit)");
        l = is_long(a->t) || is_long(b->t) ? 'l' : 'i';
        if (l == 'l') { a = to_long(a); b = to_long(b); }
        return mk_val(&ty_bool, fmt_("%s%c %s %s", o, l, a->s, b->s));
    }
    if (op == K_AND || op == K_OR || op == K_XOR) {
        const char *o = op == K_AND ? "&" : op == K_OR ? "|" : "^";
        if (is_bool(a->t) && is_bool(b->t)) {
            if (a->cst && b->cst) return mk_const(&ty_bool, op == K_AND ? (a->cv & b->cv) : op == K_OR ? (a->cv | b->cv) : (a->cv ^ b->cv));
            return mk_val(&ty_bool, fmt_("%si %s %s", o, a->s, b->s));
        }
        if (!is_intlike(a->t) || !is_intlike(b->t)) { err("and / or / xor need booleans or integers"); return a; }
        l = is_long(a->t) || is_long(b->t) ? 'l' : 'i';
        if (l == 'l') { a = to_long(a); b = to_long(b); }
        if (a->cst && b->cst) return mk_const(l == 'l' ? &ty_long : &ty_int, op == K_AND ? (a->cv & b->cv) : op == K_OR ? (a->cv | b->cv) : (a->cv ^ b->cv));
        return mk_val(l == 'l' ? &ty_long : &ty_int, fmt_("%s%c %s %s", o, l, a->s, b->s));
    }
    if (!is_intlike(a->t) || !is_intlike(b->t)) { err("an integer is needed here"); return mk_const(&ty_int, 0); }
    l = is_long(a->t) || is_long(b->t) ? 'l' : 'i';
    if (a->cst && b->cst) {
        long x = a->cv, y = b->cv, r = 0;
        switch (op) {
        case '+': r = x + y; break;
        case '-': r = x - y; break;
        case '*': r = x * y; break;
        case K_DIV: if (!y) { err("division by zero"); y = 1; } r = x / y; break;
        default: if (!y) { err("division by zero"); y = 1; } r = x % y; break;
        }
        return mk_const(r > 32767 || r < -32768 ? &ty_long : &ty_int, r);
    }
    if (l == 'l') { a = to_long(a); b = to_long(b); }
    {
        const char *o = op == '+' ? "+" : op == '-' ? "-" : op == '*' ? "*" : op == K_DIV ? "/" : "%";
        return mk_val(l == 'l' ? &ty_long : &ty_int, fmt_("%s%c %s %s", o, l, a->s, b->s));
    }
}

/* a call of a procedure or function: the arguments */
static ex_t call_proc(sym_t *p);
static ex_t designator(sym_t *s);

static ex_t std_function(const char *nm)
{
    ex_t a, r;
    int n = 0;
    if (tk != '(' && (!strcmp(nm, "eof") || !strcmp(nm, "eoln"))) return mk_val(&ty_bool, fmt_("Ci 0 G _pr_%s 0", nm));
    expect('(', "(");
    if (!strcmp(nm, "eof") || !strcmp(nm, "eoln")) {
        if (tk == '(') { next(); if (tk != ')') a = expr(); expect(')', ")"); }
        return mk_val(&ty_bool, fmt_("Ci 0 G _pr_%s 0", nm));
    }
    a = rvalue(expr());
    expect(')', ")");
    (void)n;
    if (!strcmp(nm, "abs")) {
        if (!is_intlike(a->t)) { err("abs needs an integer"); return a; }
        if (a->cst) return mk_const(a->cv < 0 ? (a->cv < -32768 ? &ty_long : &ty_int) : a->t, a->cv < 0 ? -a->cv : a->cv);
        if (is_long(a->t)) return mk_val(&ty_long, fmt_("Cl 1 G _pr_absl 0 %s", a->s));
        return mk_val(&ty_int, fmt_("Ci 1 G _pr_abs 0 %s", a->s));
    }
    if (!strcmp(nm, "sqr")) {
        if (!is_intlike(a->t)) { err("sqr needs an integer"); return a; }
        if (a->cst) return mk_const(&ty_int, a->cv * a->cv);
        {
            char l = vlet(a->t);
            int t = alloc_temp(l);
            return mk_val(is_long(a->t) ? &ty_long : &ty_int, fmt_(",%c A%c L %d %s *%c M%c L %d M%c L %d", l, l, t, a->s, l, l, t, l, t));
        }
    }
    if (!strcmp(nm, "odd")) {
        if (!is_intlike(a->t)) { err("odd needs an integer"); return a; }
        if (is_long(a->t)) a = mk_val(&ty_int, fmt_("Xil %s", a->s));
        if (a->cst) return mk_const(&ty_bool, a->cv & 1);
        return mk_val(&ty_bool, fmt_("&i %s Ki 1", a->s));
    }
    if (!strcmp(nm, "ord")) {
        if (!is_ord(a->t)) { err("ord needs an ordinal value"); return a; }
        if (a->cst) return mk_const(&ty_int, a->cv);
        a->t = is_long(a->t) ? &ty_long : &ty_int;
        return a;
    }
    if (!strcmp(nm, "chr")) {
        if (!is_intlike(a->t)) { err("chr needs an integer"); return a; }
        if (is_long(a->t) && !a->cst) a = mk_val(&ty_int, fmt_("Xil %s", a->s));
        if (a->cst) return mk_const(&ty_char, a->cv);
        a->t = &ty_char;
        return a;
    }
    /* succ, pred */
    if (!is_ord(a->t)) { err("%s needs an ordinal value", nm); return a; }
    if (a->cst) return mk_const(a->t, a->cv + (nm[0] == 's' ? 1 : -1));
    r = mk_val(is_long(a->t) ? &ty_long : a->t, fmt_("%ci %s %s", nm[0] == 's' ? '+' : '-', a->s, is_long(a->t) ? "Kl 1" : "Ki 1"));
    r->s = fmt_("%c%c %s %s", nm[0] == 's' ? '+' : '-', vlet(a->t), a->s, is_long(a->t) ? "Kl 1" : "Ki 1");
    return r;
}

static ex_t factor(void)
{
    ex_t e;
    if (tk == T_NUM) { e = mk_const(tv > 32767 ? &ty_long : &ty_int, tv); next(); return e; }
    if (tk == T_STR) {
        if (tslen == 1) { e = mk_const(&ty_char, (unsigned char)tstr[0]); next(); return e; }
        if (tslen == 0) { err("an empty string"); next(); return mk_const(&ty_char, 32); }
        e = string_ref(tstr, tslen); next(); return e;
    }
    if (tk == '(') { next(); e = expr(); expect(')', ")"); return e; }
    if (tk == K_NOT) {
        next();
        e = rvalue(factor());
        if (is_bool(e->t)) { if (e->cst) return mk_const(&ty_bool, !e->cv); return mk_val(&ty_bool, fmt_("!i %s", e->s)); }
        if (!is_intlike(e->t)) { err("not needs a boolean or an integer"); return e; }
        if (e->cst) return mk_const(e->t, ~e->cv);
        return mk_val(e->t, fmt_("~%c %s", vlet(e->t), e->s));
    }
    if (tk == K_NIL) { next(); e = mk_val(&ty_nil, fmt_("Ku 0")); return e; }
    if (tk == T_ID) {
        sym_t *s = lookup(tname);
        char nm[34];
        strcpy(nm, tname);
        if (!s) {
            if (!strcmp(nm, "abs") || !strcmp(nm, "sqr") || !strcmp(nm, "odd") || !strcmp(nm, "ord") || !strcmp(nm, "chr") || !strcmp(nm, "succ") ||
                !strcmp(nm, "pred") || !strcmp(nm, "eof") || !strcmp(nm, "eoln")) {
                next();
                return std_function(nm);
            }
            err("%s is not declared", nm);
            next();
            return mk_const(&ty_int, 0);
        }
        next();
        if (s->k == 'c') {
            if (s->str) return string_ref(s->str, (int)strlen(s->str));
            return mk_const(s->t, s->v);
        }
        if (s->k == 'f') return call_proc(s);
        if (s->k == 'p') { err("%s is a procedure, it has no value", nm); return mk_const(&ty_int, 0); }
        if (s->k == 't') { err("%s is a type", nm); return mk_const(&ty_int, 0); }
        return designator(s);
    }
    err("an expression is expected");
    if (tk != T_EOF) next();
    return mk_const(&ty_int, 0);
}

/* variable [ index ] .field ^ */
static ex_t designator(sym_t *s)
{
    ex_t e = var_ref(s);
    for (;;) {
        if (tk == '[') {
            next();
            do {
                ex_t ix;
                ty_t *at = e->t;
                if (at->k != 'a') { err("this is not an array"); break; }
                if (!e->lv) { err("this is not a variable"); break; }
                ix = rvalue(expr());
                if (!is_ord(ix->t)) err("the index must be ordinal");
                if (is_long(ix->t)) ix = mk_val(&ty_int, ix->cst ? fmt_("Ki %ld", ix->cv) : fmt_("Xil %s", ix->s));
                if (ix->cst && (ix->cv < at->lo || ix->cv > at->hi)) err("the index is out of range");
                {
                    int esz = at->base->size;
                    if (ix->cst) {
                        long off = (ix->cv - at->lo) * esz;
                        e->s = off ? fmt_("+u %s Ki %ld", e->s, off) : e->s;
                    } else {
                        char *x = at->lo ? fmt_("-i %s Ki %ld", ix->s, at->lo) : ix->s;
                        e->s = esz == 1 ? fmt_("+u %s %s", e->s, x) : fmt_("+u %s *i %s Ki %d", e->s, x, esz);
                    }
                    e->t = at->base;
                }
            } while (accept(','));
            expect(']', "]");
        } else if (tk == '.') {
            sym_t *f;
            next();
            if (tk != T_ID) { err("a field name is expected"); break; }
            if (e->t->k != 'r') { err("this is not a record"); next(); break; }
            for (f = e->t->fields; f; f = f->pnext) if (!strcmp(f->name, tname)) break;
            if (!f) { err("%s is not a field", tname); next(); break; }
            next();
            e->s = f->v ? fmt_("+u %s Ki %ld", e->s, f->v) : e->s;
            e->t = f->t;
        } else if (tk == '^') {
            next();
            if (e->t->k != 'p') { err("this is not a pointer"); break; }
            if (!e->t->base) { err("the type of the object is not declared"); break; }
            e = rvalue(e);
            e->t = e->t->base; e->lv = 1;
        } else break;
    }
    return e;
}

static ex_t term(void)
{
    ex_t a = factor();
    while (tk == '*' || tk == K_DIV || tk == K_MOD || tk == K_AND) {
        int op = tk;
        ex_t b;
        next();
        b = factor();
        a = binary(op, a, b);
    }
    return a;
}
static ex_t simple_expr(void)
{
    ex_t a;
    int neg = 0;
    if (tk == '-') { neg = 1; next(); } else if (tk == '+') next();
    a = term();
    if (neg) {
        a = rvalue(a);
        if (!is_intlike(a->t)) err("a minus needs an integer");
        else if (a->cst) a = mk_const(a->cv < -32768 || a->cv > 32767 ? &ty_long : &ty_int, -a->cv);
        else a = mk_val(is_long(a->t) ? &ty_long : &ty_int, fmt_("n%c %s", vlet(a->t), a->s));
    }
    while (tk == '+' || tk == '-' || tk == K_OR || tk == K_XOR) {
        int op = tk;
        ex_t b;
        next();
        b = term();
        a = binary(op, a, b);
    }
    return a;
}
static ex_t expr(void)
{
    ex_t a = simple_expr();
    if (tk == '=' || tk == T_NE || tk == '<' || tk == '>' || tk == T_LE || tk == T_GE) {
        int op = tk;
        ex_t b;
        next();
        b = simple_expr();
        a = binary(op, a, b);
    }
    return a;
}
static long const_expr(ty_t **t)
{
    ex_t e = expr();
    if (!e->cst) { err("a constant is needed here"); if (t) *t = &ty_int; return 0; }
    if (t) *t = e->t;
    return e->cv;
}

/* ---- calls */
static ex_t call_proc(sym_t *p)
{
    char *args = fmt_("");
    int words = 0;
    sym_t *f;
    char rl = p->k == 'f' ? vlet(p->t) : 'v';
    if (p->level >= 2) { args = fmt_(" %s", frame_base(p->level - 1)); words++; }
    if (p->nformals) {
        if (tk != '(') err("the arguments of %s are missing", p->name);
        else next();
        for (f = p->formals; f; f = f->pnext) {
            ex_t a = expr();
            if (f->byref) {
                if (!a->lv) err("a variable is needed for the parameter %s", f->name);
                else if (a->t != f->t && !(a->t->k == f->t->k && is_scalar(a->t) && a->t->size == f->t->size && a->t->ir == f->t->ir)) err("the type of the variable for %s does not fit", f->name);
                args = fmt_("%s %s", args, a->s); words++;
            } else if (!is_scalar(f->t)) {
                if (!a->lv || a->t != f->t) {
                    if (!(a->lv && a->t->k == f->t->k && a->t->size == f->t->size)) err("the type of the argument for %s does not fit", f->name);
                }
                args = fmt_("%s %s", args, a->s); words++;
            } else {
                args = fmt_("%s %s", args, coerce(a, f->t, f->name));
                words++;
            }
            if (f->pnext) expect(',', ",");
        }
        expect(')', ")");
    }
    {
        ex_t e = mk_val(p->k == 'f' ? p->t : &ty_int, fmt_("C%c %d G %s 0%s", rl, words, p->label, args));
        if (p->k == 'f') e->t = p->t;
        return e;
    }
}

/* ================================================================ statements */
static void statement(void);

static void store(ex_t lv, ex_t v, const char *what)
{
    if (!lv->lv) { err("this cannot be assigned to"); return; }
    if (is_scalar(lv->t)) {
        char *val = coerce(v, lv->t, what);
        ir("X A%c %s %s", lv->t->ir, lv->s, val);
    } else {
        if (!v->lv || !(v->t == lv->t || (v->t->k == lv->t->k && v->t->size == lv->t->size && (lv->t->k == 'a' ? v->t->base == lv->t->base : 1)))) { err("%s: the types do not fit", what); return; }
        ir("X Q %d %s %s", lv->t->size, lv->s, v->s);
    }
}

static sym_t *cur_proc_sym(void) { return cx->proc; }

static void cond_jump(ex_t c, int label, int when_true)     /* a jump to the label if the condition is true / false */
{
    c = rvalue(c);
    if (!is_bool(c->t)) err("a boolean expression is needed");
    ir("%c %s .L%d", when_true ? 'T' : 'U', c->s, label);
}

static void write_args(int ln)
{
    if (tk == '(') {
        next();
        for (;;) {
            ex_t a = expr(), w;
            char *ws = "Ki 0";
            if (accept(':')) { w = rvalue(expr()); if (!is_intlike(w->t)) err("the width must be an integer"); ws = w->s; }
            if (a->lv && a->t->k == 'a' && is_char(a->t->base)) ir("X Cv 3 G _pr_ws 0 %s Ki %d %s", a->s, a->t->size, ws);
            else {
                a = rvalue(a);
                if (is_long(a->t)) ir("X Cv 2 G _pr_wl 0 %s %s", to_long(a)->s, ws);
                else if (is_char(a->t)) ir("X Cv 2 G _pr_wc 0 %s %s", a->s, ws);
                else if (is_bool(a->t)) ir("X Cv 2 G _pr_wb 0 %s %s", a->s, ws);
                else if (is_intlike(a->t) || a->t->k == 'e') ir("X Cv 2 G _pr_wi 0 %s %s", a->s, ws);
                else err("this value cannot be written");
            }
            if (!accept(',')) break;
        }
        expect(')', ")");
    }
    if (ln) ir("X Cv 0 G _pr_nl 0");
}
static void read_args(int ln)
{
    if (tk == '(') {
        next();
        for (;;) {
            ex_t v = expr();
            if (!v->lv || !is_scalar(v->t)) err("read needs a variable");
            else if (is_long(v->t)) ir("X A%c %s Cl 0 G _pr_rl 0", v->t->ir, v->s);
            else if (is_char(v->t)) ir("X A%c %s Ci 0 G _pr_rc 0", v->t->ir, v->s);
            else if (is_intlike(v->t) || v->t->k == 'e') ir("X A%c %s Ci 0 G _pr_ri 0", v->t->ir, v->s);
            else err("this value cannot be read");
            if (!accept(',')) break;
        }
        expect(')', ")");
    }
    if (ln) ir("X Cv 0 G _pr_rnl 0");
}

static void std_procedure(const char *nm)
{
    if (!strcmp(nm, "write")) write_args(0);
    else if (!strcmp(nm, "writeln")) write_args(1);
    else if (!strcmp(nm, "read")) read_args(0);
    else if (!strcmp(nm, "readln")) read_args(1);
    else if (!strcmp(nm, "new") || !strcmp(nm, "dispose")) {
        ex_t p;
        expect('(', "(");
        p = expr();
        expect(')', ")");
        if (!p->lv || p->t->k != 'p' || !p->t->base) { err("%s needs a pointer variable", nm); return; }
        if (nm[0] == 'n') ir("X Au %s Cu 1 G _pr_new 0 Ki %d", p->s, p->t->base->size);
        else ir("X Cv 1 G _pr_dispose 0 Mu %s", p->s);
    } else if (!strcmp(nm, "halt")) {
        if (tk == '(') { next(); ex_t c = rvalue(expr()); expect(')', ")"); ir("X Cv 1 G _pr_halt 0 %s", c->s); }
        else ir("X Cv 1 G _pr_halt 0 Ki 0");
    }
}

static void compound(void)
{
    for (;;) {
        statement();
        if (tk == ';') { next(); continue; }
        break;
    }
}

static void for_stmt(void)
{
    sym_t *s;
    ex_t v, a, b;
    int down, lt, lb, le;
    char l;
    int tmp;
    if (tk != T_ID || !(s = lookup(tname)) || s->k != 'v') { err("a control variable is expected"); return; }
    next();
    v = var_ref(s);
    if (!is_ord(v->t) || is_long(v->t)) err("the control variable must be an ordinal variable (not longint)");
    l = v->t->ir;
    expect(T_ASSIGN, ":=");
    a = expr();
    if (tk == K_TO) down = 0; else if (tk == K_DOWNTO) down = 1; else { err("to or downto expected"); return; }
    next();
    b = expr();
    expect(K_DO, "do");
    tmp = alloc_temp('i');
    lt = newlab(); lb = newlab(); le = newlab();
    (void)lt;
    ir("X A%c %s %s", l, v->s, coerce(a, v->t, "for"));
    ir("X Ai L %d %s", tmp, coerce(b, v->t, "for"));
    ir("U %ci M%c %s Mi L %d .L%d", down ? '}' : '{', l, v->s, tmp, le);
    ir("D .L%d", lb);
    statement();
    v = var_ref(s);
    ir("U %ci M%c %s Mi L %d .L%d", down ? '>' : '<', l, v->s, tmp, le);
    ir("X A%c %s %ci M%c %s Ki 1", l, v->s, down ? '-' : '+', l, v->s);
    ir("J .L%d", lb);
    ir("D .L%d", le);
}

static void case_stmt(void)
{
    ex_t sel = rvalue(expr());
    int tmp, lend = newlab(), lelse = newlab();
    long lo, hi;
    ty_t *ct;
    expect(K_OF, "of");
    if (!is_ord(sel->t)) err("the selector of case must be ordinal");
    tmp = alloc_temp('i');
    ir("X Ai L %d %s", tmp, is_long(sel->t) ? fmt_("Xil %s", sel->s) : sel->s);
    for (;;) {
        int lb, ln, single;
        if (tk == K_ELSE || tk == K_OTHERWISE || tk == K_END) break;
        lb = newlab(); ln = newlab();
        single = 0;
        {   /* the labels of one arm */
            int first = 1;
            for (;;) {
                lo = const_expr(&ct);
                hi = lo;
                if (accept(T_DOTDOT)) hi = const_expr(&ct);
                if (first && lo == hi && tk == ':') {
                    ir("U =i Mi L %d Ki %ld .L%d", tmp, lo, ln);
                    single = 1;
                } else if (lo == hi) ir("T =i Mi L %d Ki %ld .L%d", tmp, lo, lb);
                else ir("T Y }i Mi L %d Ki %ld {i Mi L %d Ki %ld .L%d", tmp, lo, tmp, hi, lb);
                first = 0;
                if (accept(',')) continue;
                break;
            }
        }
        expect(':', ":");
        if (!single) { ir("J .L%d", ln); ir("D .L%d", lb); }
        statement();
        ir("J .L%d", lend);
        ir("D .L%d", ln);
        if (!accept(';')) break;
    }
    if (tk == K_ELSE || tk == K_OTHERWISE) { next(); compound(); accept(';'); }
    ir("D .L%d", lelse);
    ir("D .L%d", lend);
    expect(K_END, "end");
}

static void statement(void)
{
    pfree(&tmpp);
    if (tk == K_BEGIN) { next(); compound(); expect(K_END, "end"); return; }
    if (tk == K_IF) {
        int le = newlab(), lf = newlab();
        ex_t c;
        next();
        c = expr();
        expect(K_THEN, "then");
        cond_jump(c, le, 0);
        statement();
        if (tk == K_ELSE) {
            next();
            ir("J .L%d", lf);
            ir("D .L%d", le);
            statement();
            ir("D .L%d", lf);
        } else ir("D .L%d", le);
        return;
    }
    if (tk == K_WHILE) {
        int lt = newlab(), lb = newlab();
        ex_t c;
        next();
        c = rvalue(expr());
        expect(K_DO, "do");
        if (!is_bool(c->t)) err("a boolean expression is needed");
        ir("J .L%d", lt);
        ir("D .L%d", lb);
        {
            char *cs = pstr(&perm, c->s);          /* (the statements below clear the pool of the statement) */
            statement();
            ir("D .L%d", lt);
            ir("T %s .L%d", cs, lb);
        }
        return;
    }
    if (tk == K_REPEAT) {
        int lt = newlab();
        ex_t c;
        next();
        ir("D .L%d", lt);
        compound();
        expect(K_UNTIL, "until");
        c = expr();
        cond_jump(c, lt, 0);
        return;
    }
    if (tk == K_FOR) { next(); for_stmt(); return; }
    if (tk == K_CASE) { next(); case_stmt(); return; }
    if (tk == T_ID) {
        sym_t *s = lookup(tname);
        char nm[34];
        strcpy(nm, tname);
        if (!s) {
            if (!strcmp(nm, "write") || !strcmp(nm, "writeln") || !strcmp(nm, "read") || !strcmp(nm, "readln") || !strcmp(nm, "new") ||
                !strcmp(nm, "dispose") || !strcmp(nm, "halt")) { next(); std_procedure(nm); return; }
            err("%s is not declared", nm);
            while (tk != ';' && tk != K_END && tk != T_EOF) next();
            return;
        }
        next();
        if (s->k == 'p') { ex_t e = call_proc(s); ir("X %s", e->s); return; }
        if (s->k == 'f') {
            if (tk == T_ASSIGN && s == cur_proc_sym()) {
                ex_t r = new_ex(), v;
                next();
                r->t = s->t; r->lv = 1; r->cst = 0; r->cv = 0; r->s = fmt_("L %d", cx->res);
                v = expr();
                store(r, v, "the result");
                return;
            }
            err("%s is a function: use it in an expression", nm);
            return;
        }
        if (s->k == 'v') {
            ex_t lv = designator(s), v;
            expect(T_ASSIGN, ":=");
            v = expr();
            store(lv, v, "assignment");
            return;
        }
        err("%s cannot start a statement", nm);
        return;
    }
    /* the empty statement */
}

/* ================================================================ declarations */
static ty_t *parse_type(void);
static struct pend { struct pend *next; ty_t *t; } *pending;

static void ident_list(char names[][34], int *n)
{
    *n = 0;
    do {
        if (tk != T_ID) { err("a name is expected"); return; }
        if (*n < 8) { strcpy(names[*n], tname); (*n)++; }
        next();
    } while (accept(','));
}

static ty_t *index_type(void)
{
    ty_t *t = parse_type();
    if (!is_ord(t) || is_long(t)) { err("the index of an array must be a subrange, char, boolean or an enumeration"); return make_sub(&ty_int, 0, 0); }
    return t;
}

static ty_t *parse_type(void)
{
    ty_t *t;
    if (tk == K_PACKED) next();
    if (tk == '^') {
        next();
        t = new_ty('p', 'u', 2);
        if (tk != T_ID) { err("a type name is expected"); return t; }
        {
            sym_t *s = lookup(tname);
            if (s && s->k == 't') t->base = s->t;
            else { struct pend *p = palloc(&perm, sizeof *p); t->fwd = pstr(&perm, tname); p->t = t; p->next = pending; pending = p; }
        }
        next();
        return t;
    }
    if (tk == K_ARRAY) {
        ty_t *idx[8], *el;
        int n = 0, i;
        next();
        expect('[', "[");
        do { if (n < 8) idx[n++] = index_type(); } while (accept(','));
        expect(']', "]");
        expect(K_OF, "of");
        el = parse_type();
        for (i = n - 1; i >= 0; i--) {
            long cnt = idx[i]->hi - idx[i]->lo + 1;
            ty_t *a = new_ty('a', 0, 0);
            a->base = el; a->idx = idx[i]; a->lo = idx[i]->lo; a->hi = idx[i]->hi;
            if (cnt * el->size > 32000L) err("the array is too big");
            a->size = (int)(cnt * el->size);
            el = a;
        }
        return el;
    }
    if (tk == K_RECORD) {
        sym_t *last = NULL;
        int off = 0;
        sym_t *mark = syms;
        t = new_ty('r', 0, 0);
        next();
        while (tk != K_END && tk != T_EOF) {
            char names[8][34];
            int n, i;
            ty_t *ft;
            ident_list(names, &n);
            expect(':', ":");
            ft = parse_type();
            for (i = 0; i < n; i++) {
                sym_t *f = palloc(&perm, sizeof(sym_t));
                sym_t *g;
                for (g = t->fields; g; g = g->pnext) if (!strcmp(g->name, names[i])) err("the field %s is declared twice", names[i]);
                f->name = pstr(&perm, names[i]); f->k = 'F'; f->t = ft;
                if (talign(ft) == 2 && (off & 1)) off++;
                f->v = off; off += ft->size;
                if (last) last->pnext = f; else t->fields = f;
                last = f;
            }
            if (!accept(';')) break;
        }
        expect(K_END, "end");
        t->size = (off + 1) & ~1;
        syms = mark;
        return t;
    }
    if (tk == '(') {
        long n = 0;
        t = new_ty('e', 'b', 1);
        next();
        do {
            sym_t *s;
            if (tk != T_ID) { err("a name is expected"); break; }
            s = new_sym(tname, 'c'); s->t = t; s->v = n++;
            next();
        } while (accept(','));
        expect(')', ")");
        if (n > 256) err("too many names in an enumeration");
        t->lo = 0; t->hi = n - 1;
        return t;
    }
    if (tk == T_ID) {
        sym_t *s = lookup(tname);
        if (s && s->k == 't') { next(); return s->t; }
    }
    {   /* a subrange: constant .. constant */
        ty_t *t1, *t2;
        long lo = const_expr(&t1), hi;
        expect(T_DOTDOT, "..");
        hi = const_expr(&t2);
        if (t1->k == 's') t1 = t1->base;
        return make_sub(t1->k == 'e' || t1->k == 'c' || t1->k == 'B' ? t1 : lo < -32768L || hi > 32767L ? &ty_long : &ty_int, lo, hi);
    }
}

static void const_section(void)
{
    while (tk == T_ID) {
        char nm[34];
        sym_t *s;
        strcpy(nm, tname);
        next();
        expect('=', "=");
        if (tk == T_STR && tslen != 1) {
            s = new_sym(nm, 'c'); s->str = pstr(&perm, tstr); s->t = str_type(tslen);
            next();
        } else {
            ty_t *t;
            long v = const_expr(&t);
            s = new_sym(nm, 'c'); s->t = t; s->v = v;
        }
        expect(';', ";");
        pfree(&tmpp);
    }
}
static void type_section(void)
{
    while (tk == T_ID) {
        char nm[34];
        ty_t *t;
        strcpy(nm, tname);
        next();
        expect('=', "=");
        t = parse_type();
        {   /* (a type that is renamed is the same type) */
            sym_t *s = new_sym(nm, 't'); s->t = t;
        }
        expect(';', ";");
        pfree(&tmpp);
    }
    while (pending) {
        sym_t *s = lookup(pending->t->fwd);
        if (!s || s->k != 't') err("the type %s is not declared", pending->t->fwd);
        else pending->t->base = s->t;
        pending = pending->next;
    }
}

static char *mangle(const char *name, int level)
{
    char b[48];
    if (level <= 1) a9_snprintf(b, sizeof b, "_p_%s", name);
    else a9_snprintf(b, sizeof b, "_p_%s_%d", name, ++procn);
    return pstr(&perm, b);
}

static void var_section(void)
{
    while (tk == T_ID) {
        char names[8][34];
        int n, i;
        ty_t *t;
        ident_list(names, &n);
        expect(':', ":");
        t = parse_type();
        for (i = 0; i < n; i++) {
            sym_t *s;
            if (lookup(names[i]) && 0) err("%s is declared twice", names[i]);
            s = new_sym(names[i], 'v'); s->t = t; s->level = cx->level;
            if (cx->level == 0) {
                s->where = 'g';
                s->label = mangle(names[i], 1);
                fprintf(outf, "S .comm %s,%d,2\n", s->label, (t->size + 1) & ~1);
            } else {
                s->where = 'l';
                s->v = alloc_local(t->size);
                if (cx->nv < 48 && !cx->nested) { cx->voff[cx->nv] = (int)s->v; cx->vlet_[cx->nv++] = is_scalar(t) ? t->ir : 'o'; }
            }
        }
        expect(';', ";");
        pfree(&tmpp);
    }
}

static void block(sym_t *p);

static void proc_decl(int is_func)
{
    char nm[34];
    sym_t *p, *old;
    sym_t *mark;
    if (tk != T_ID) { err("a name is expected"); return; }
    strcpy(nm, tname);
    next();
    old = NULL;
    {
        sym_t *s;
        for (s = syms; s; s = s->next) if (s->level == cx->level + 1 && (s->k == 'p' || s->k == 'f') && s->fwdp && !strcmp(s->name, nm)) { old = s; break; }
    }
    if (old) {
        p = old;
        if (tk == '(') { err("the parameters of a forward procedure are not repeated"); while (tk != ')' && tk != T_EOF) next(); next(); }
        if (is_func && tk == ':') { next(); parse_type(); }
        p->fwdp = 0;
        mark = syms;
        {   /* the parameters are in scope again */
            sym_t *f;
            for (f = p->formals; f; f = f->pnext) { f->next = syms; syms = f; }
        }
    } else {
        sym_t *f, *last = NULL;
        int off;
        p = new_sym(nm, is_func ? 'f' : 'p');
        p->level = cx->level + 1;
        p->label = mangle(nm, p->level);
        mark = syms;
        off = p->level >= 2 ? 2 : 0;
        if (tk == '(') {
            next();
            for (;;) {
                char names[8][34];
                int n, i, byref = 0;
                ty_t *t;
                if (tk == K_VAR) { byref = 1; next(); }
                ident_list(names, &n);
                expect(':', ":");
                if (tk != T_ID) { err("a type name is expected"); break; }
                {
                    sym_t *ts = lookup(tname);
                    if (!ts || ts->k != 't') { err("%s is not a type", tname); t = &ty_int; } else t = ts->t;
                    next();
                }
                for (i = 0; i < n; i++) {
                    f = new_sym(names[i], 'v');
                    f->t = t; f->where = 'p'; f->byref = byref; f->level = p->level; f->v = off; f->poff = off;
                    off += byref || !is_scalar(t) ? 2 : (is_long(t) ? 4 : 2);
                    p->nformals++;
                    if (last) last->pnext = f; else p->formals = f;
                    last = f;
                }
                if (!accept(';')) break;
            }
            expect(')', ")");
        }
        p->pwords = off - (p->level >= 2 ? 2 : 0);
        if (is_func) {
            expect(':', ":");
            if (tk == T_ID) {
                sym_t *ts = lookup(tname);
                if (!ts || ts->k != 't' || !is_scalar(ts->t)) err("the type of the result must be a simple type");
                else p->t = ts->t;
                next();
            } else err("a type name is expected");
            if (!p->t) p->t = &ty_int;
        }
    }
    expect(';', ";");
    if (tk == K_FORWARD) {
        next();
        expect(';', ";");
        p->fwdp = 1;
        syms = mark;
        {   /* the procedure itself stays in the scope */
            sym_t *q;
            for (q = syms; q && q != p; q = q->next) ;
            if (!q) { p->next = syms; syms = p; }
        }
        return;
    }
    block(p);
    syms = mark;
    expect(';', ";");
}

/* a procedure that has nested procedures keeps its variables in the frame record (L 0 ...): the parameters are copied there */
static void go_nested(sym_t *p)
{
    sym_t *f;
    if (cx->nested) return;
    cx->nested = 1;
    cx->nv = 0;
    if (p)
        for (f = p->formals; f; f = f->pnext) {
            if (f->where == 'p') { f->where = 'l'; f->v = alloc_local(f->byref ? 2 : f->t->size); f->copied = 1; }
        }
}

static void block(sym_t *p)
{
    ctx_t c;
    ctx_t *saved = cx;
    int i;
    memset(&c, 0, sizeof c);
    c.level = p ? p->level : 0;
    c.proc = p;
    c.loff = c.level >= 2 ? 2 : 0;
    cx = &c;
    if (p) {
        sym_t *f;
        for (f = p->formals; f; f = f->pnext)
            if (!f->byref && !is_scalar(f->t)) {      /* an aggregate by value: a copy in the frame */
                f->where = 'l'; f->v = alloc_local(f->t->size); f->copied = 1;
            }
        if (p->k == 'f') { c.res = alloc_local(p->t->size); if (c.nv < 48) { c.voff[c.nv] = c.res; c.vlet_[c.nv++] = p->t->ir; } }
    }
    /* declarations */
    for (;;) {
        if (tk == K_CONST) { next(); const_section(); }
        else if (tk == K_TYPE) { next(); type_section(); }
        else if (tk == K_VAR) { next(); var_section(); }
        else if (tk == K_PROCEDURE || tk == K_FUNCTION) {
            int fn = tk == K_FUNCTION;
            if (c.level > 0) go_nested(p);
            next();
            proc_decl(fn);
        } else break;
    }
    expect(K_BEGIN, "begin");
    /* the body */
    body = fopen(bodyname, "w");
    if (!body) fatal("cannot write the temporary file");
    if (p) {
        sym_t *f;
        if (c.nested && c.level >= 2) ir("X Au L 0 Mu P 0");
        for (f = p->formals; f; f = f->pnext) {
            if (!f->copied) continue;
            if (f->byref) ir("X Au L %ld Mu P %d", f->v, f->poff);
            else if (!is_scalar(f->t)) ir("X Q %d L %ld Mu P %d", f->t->size, f->v, f->poff);
            else ir("X A%c L %ld M%c P %d", f->t->ir, f->v, f->t->ir, f->poff);
        }
    }
    compound();
    expect(K_END, "end");
    if (p) {
        if (p->k == 'f') ir("R M%c L %d", p->t->ir, c.res);
    } else ir("R Ki 0");
    fclose(body);
    /* the function: F, the variables, the statements, E */
    {
        FILE *b;
        static char line[2000];
        fprintf(outf, "F %s 1\n", p ? p->label : "_mk_main");
        if (p) {
            sym_t *f;
            if (c.level >= 2) fprintf(outf, "V P 0 u\n");
            for (f = p->formals; f; f = f->pnext)
                fprintf(outf, "V P %d %c\n", f->poff, f->byref || !is_scalar(f->t) ? 'u' : f->t->ir);
        }
        if (c.nested) fprintf(outf, "V L 0 o\n");
        else for (i = 0; i < c.nv; i++) fprintf(outf, "V L %d %c\n", c.voff[i], c.vlet_[i]);
        b = fopen(bodyname, "r");
        if (!b) fatal("cannot read the temporary file");
        while (fgets(line, sizeof line, b)) fputs(line, outf);
        fclose(b);
        remove(bodyname);
        fprintf(outf, "E %d\n", (c.loff + 1) & ~1);
    }
    if (p) { /* the formals leave the scope with the block */ }
    cx = saved;
}

/* ================================================================ main */
int main(int argc, char **argv)
{
    a9_args(&argc, &argv);
    const char *input = NULL, *outp = NULL;
    int i;
    ctx_t top;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) outp = argv[++i];
        else if (argv[i][0] == '-' && argv[i][1]) { fputs("usage: pas1 [-o out.ir] file.pas\n", stderr); return 1; }
        else input = argv[i];
    }
    if (!input) { fputs("usage: pas1 [-o out.ir] file.pas\n", stderr); return 1; }
    inf = fopen(input, "r");
    if (!inf) { fputs("pas1: cannot read the input\n", stderr); return 1; }
    outf = outp ? fopen(outp, "w") : stdout;
    if (!outf) { fputs("pas1: cannot write the output\n", stderr); return 1; }
    {
        const char *base = outp ? outp : input;
        const char *sl = strrchr(base, '/'), *dot = strrchr(sl ? sl : base, '.');
        int len = dot ? (int)(dot - base) : (int)strlen(base);
        a9_snprintf(bodyname, sizeof bodyname, "%.*s.tmb", len, base);
    }
    cur_file = input;
    ty_int.k = 'i'; ty_int.ir = 'i'; ty_int.size = 2; ty_int.lo = -32768L; ty_int.hi = 32767;
    ty_long.k = 'l'; ty_long.ir = 'l'; ty_long.size = 4; ty_long.lo = -2147483647L - 1; ty_long.hi = 2147483647L;
    ty_char.k = 'c'; ty_char.ir = 'b'; ty_char.size = 1; ty_char.lo = 0; ty_char.hi = 255;
    ty_bool.k = 'B'; ty_bool.ir = 'b'; ty_bool.size = 1; ty_bool.lo = 0; ty_bool.hi = 1;
    ty_nil.k = 'n'; ty_nil.ir = 'u'; ty_nil.size = 2;
    {
        sym_t *s;
        s = new_sym("integer", 't'); s->t = &ty_int;
        s = new_sym("longint", 't'); s->t = &ty_long;
        s = new_sym("char", 't'); s->t = &ty_char;
        s = new_sym("boolean", 't'); s->t = &ty_bool;
        s = new_sym("false", 'c'); s->t = &ty_bool; s->v = 0;
        s = new_sym("true", 'c'); s->t = &ty_bool; s->v = 1;
        s = new_sym("maxint", 'c'); s->t = &ty_int; s->v = 32767;
    }
    memset(&top, 0, sizeof top);
    cx = &top;
    ch2 = rd();
    adv();
    next();
    expect(K_PROGRAM, "program");
    if (tk == T_ID) next(); else err("the name of the program is expected");
    if (tk == '(') { while (tk != ')' && tk != T_EOF) next(); next(); }
    expect(';', ";");
    block(NULL);
    if (tk != '.') err("a . is expected after the last end");
    if (outp) fclose(outf);
    return nerr ? 1 : 0;
}
