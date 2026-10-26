/* ============================================================
 * YSD9000_poc  mk09/dev/cc1.c
 * Version : 0.1.0
 * Date    : 2026-10-26
 * History :
 *   0.1.0  2026-10-26  Initial release.
 * ============================================================ */
/* cc1 : the front end of the C compiler of MK09 (see cdef.h).   cc1 [-o out.ir] file.i
 *
 * The language: C with int (16 bit), long (32 bit), char, unsigned, pointers, arrays, struct, union, enum, typedef, function pointers, variable arguments (with
 * <stdarg.h>), initialisers, switch, goto; declarations in blocks; no float, no bit fields, no long long, no K&R function definitions, no structs as arguments or
 * results (structs may be assigned).  "short" is the same as "int".  The memory holds the declarations and one statement at a time. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "a9lib.h"

/* ================================================================ memory */
typedef struct blk { struct blk *next; } blk_t;
typedef struct { blk_t *head; char *cur; unsigned left; } pool_t;
static pool_t perm, fpool, epool;
static pool_t *npool = &epool;                       /* where the expression nodes are made (the increment of a for statement lives longer) */

static void *xm(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) { fputs("cc1: out of memory\n", stderr); exit(1); }
    return p;
}
static unsigned tot_perm, tot_f, tot_e;
static void *palloc(pool_t *p, size_t n)
{
    if (p == &perm) tot_perm += n; else if (p == &fpool) tot_f += n; else tot_e += n;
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
static int cur_line, nerr;
static void err(const char *fmt, ...)
{
    va_list ap;
    char m[160];
    a9_snprintf(m, sizeof m, "%s:%d: error: ", cur_file, cur_line);
    fputs(m, stderr);
    va_start(ap, fmt); a9_vsn(m, sizeof m, fmt, ap); va_end(ap);
    fputs(m, stderr);
    fputc('\n', stderr);
    if (++nerr >= 20) { fputs("too many errors\n", stderr); exit(1); }
}

/* ================================================================ lexer */
enum {
    TK_EOF = 0, TK_ID = 256, TK_NUM, TK_STR, TK_ELL, TK_ARROW, TK_INC, TK_DEC, TK_SHL, TK_SHR, TK_LE, TK_GE, TK_EQ, TK_NE, TK_ANDAND, TK_OROR,
    TK_ADDEQ, TK_SUBEQ, TK_MULEQ, TK_DIVEQ, TK_MODEQ, TK_ANDEQ, TK_OREQ, TK_XOREQ, TK_SHLEQ, TK_SHREQ,
    K_AUTO, K_BREAK, K_CASE, K_CHAR, K_CONST, K_CONTINUE, K_DEFAULT, K_DO, K_ELSE, K_ENUM, K_EXTERN, K_FOR, K_GOTO, K_IF, K_INLINE, K_INT, K_LONG,
    K_REGISTER, K_RETURN, K_SHORT, K_SIGNED, K_SIZEOF, K_STATIC, K_STRUCT, K_SWITCH, K_TYPEDEF, K_UNION, K_UNSIGNED, K_VOID, K_VOLATILE, K_WHILE,
    K_OFFSETOF
};
static const char *const kwnames[] = {
    "auto", "break", "case", "char", "const", "continue", "default", "do", "else", "enum", "extern", "for", "goto", "if", "inline", "int", "long",
    "register", "return", "short", "signed", "sizeof", "static", "struct", "switch", "typedef", "union", "unsigned", "void", "volatile", "while",
    "__builtin_offsetof", 0
};

typedef struct { int k; long v; uint8_t un, lg; char name[48]; char *s; unsigned slen; } token_t;
static token_t tok;                               /* the current token */
static token_t pk; static int have_pk;            /* one token read ahead */
static token_t *tq; static int tqn, tqp;           /* tokens that are read again before the stream goes on (nested declarators, counted initialisers) */
static FILE *inf;
#define LINEMAX 800
static char line[LINEMAX + 2];
static char *lp = line;
static int eof_seen;

static int get_line(void)
{
    for (;;) {
        size_t l;
        if (!fgets(line, sizeof line, inf)) { eof_seen = 1; line[0] = 0; lp = line; return 0; }
        l = strlen(line);
        if (l == LINEMAX + 1 && line[l - 1] != '\n') { err("line too long"); while (fgets(line, sizeof line, inf) && !strchr(line, '\n')) ; }
        if (line[0] == '#') {                           /* # 12 "file" */
            char *p = line + 1;
            long n = 0;
            while (*p == ' ') p++;
            if (isdigit((unsigned char)*p)) {
                while (isdigit((unsigned char)*p)) n = n * 10 + *p++ - '0';
                while (*p == ' ') p++;
                if (*p == '"') {
                    char *e = strchr(p + 1, '"');
                    if (e) { *e = 0; cur_file = pstr(&perm, p + 1); }
                }
                cur_line = n - 1;
            }
            continue;
        }
        cur_line++;
        lp = line;
        return 1;
    }
}

static int esc(const char **pp)                       /* an escape sequence after the backslash */
{
    const char *p = *pp;
    int c = *p++, v;
    switch (c) {
    case 'n': c = 10; break; case 't': c = 9; break; case 'r': c = 13; break; case 'a': c = 7; break; case 'b': c = 8; break;
    case 'f': c = 12; break; case 'v': c = 11; break; case 'e': c = 27; break;
    case 'x': v = 0; while (isxdigit((unsigned char)*p)) { v = v * 16 + (isdigit((unsigned char)*p) ? *p - '0' : (tolower(*p) - 'a' + 10)); p++; } c = v & 255; break;
    case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7':
        v = c - '0';
        { int n = 1; while (n < 3 && *p >= '0' && *p <= '7') { v = v * 8 + *p++ - '0'; n++; } }
        c = v & 255; break;
    default: break;
    }
    *pp = p;
    return c;
}

static void lex(token_t *t)
{
    memset(t, 0, sizeof *t);
    for (;;) {
        while (*lp == ' ' || *lp == '\t' || *lp == '\n' || *lp == '\r') lp++;
        if (*lp) break;
        if (!get_line()) { t->k = TK_EOF; return; }
    }
    {
        char c = *lp;
        if (isalpha((unsigned char)c) || c == '_') {
            size_t n = 0;
            int i;
            while (isalnum((unsigned char)*lp) || *lp == '_') { if (n < sizeof t->name - 1) t->name[n++] = *lp; lp++; }
            t->name[n] = 0;
            t->k = TK_ID;
            for (i = 0; kwnames[i]; i++) if (!strcmp(kwnames[i], t->name)) { t->k = K_AUTO + i; break; }
            return;
        }
        if (isdigit((unsigned char)c) || (c == '.' && isdigit((unsigned char)lp[1]))) {
            unsigned long v = 0;
            int base = 10;
            t->k = TK_NUM;
            if (c == '0' && (lp[1] == 'x' || lp[1] == 'X')) { base = 16; lp += 2; }
            else if (c == '0' && (lp[1] == 'b' || lp[1] == 'B')) { base = 2; lp += 2; }
            else if (c == '0') base = 8;
            for (;;) {
                int d;
                if (isdigit((unsigned char)*lp)) d = *lp - '0';
                else if (base == 16 && isxdigit((unsigned char)*lp)) d = tolower(*lp) - 'a' + 10;
                else break;
                if (d >= base) break;
                v = v * base + d;
                lp++;
            }
            for (;; lp++) {
                if (*lp == 'u' || *lp == 'U') t->un = 1;
                else if (*lp == 'l' || *lp == 'L') t->lg = 1;
                else break;
            }
            if (*lp == '.' || *lp == 'e' || *lp == 'E') { err("floating point is not supported"); while (isalnum((unsigned char)*lp) || *lp == '.') lp++; }
            /* the type: int, unsigned, long, unsigned long, as the value needs (decimal without u: no unsigned int) */
            if (!t->lg) {
                if (v <= 0x7FFFUL) { }
                else if (v <= 0xFFFFUL && (base != 10 || t->un)) t->un = 1;
                else t->lg = 1;
            }
            if (t->lg && v > 0x7FFFFFFFUL) t->un = 1;
            t->v = (long)v;
            return;
        }
        if (c == '\'') {
            long v;
            lp++;
            if (*lp == '\\') { lp++; v = esc((const char **)&lp); if (v > 127) v -= 256; }
            else v = (signed char)*lp++;
            if (*lp == '\'') lp++; else err("bad character constant");
            t->k = TK_NUM; t->v = v;
            return;
        }
        if (c == '"') {
            {
                unsigned cap = 64, n = 0;
                char *b = xm(cap);
                for (;;) {
                    lp++;                                   /* the opening quote */
                    while (*lp && *lp != '"') {
                        int ch;
                        if (*lp == '\\') { lp++; ch = esc((const char **)&lp); } else ch = (unsigned char)*lp++;
                        if (n + 2 > cap) { cap *= 2; b = realloc(b, cap); if (!b) { fputs("cc1: out of memory\n", stderr); exit(1); } }
                        b[n++] = ch;
                    }
                    if (*lp == '"') lp++; else err("unterminated string");
                    /* adjacent strings are one string */
                    while (*lp == ' ' || *lp == '\t' || *lp == '\n' || *lp == '\r') lp++;
                    if (!*lp) { /* the next one may be in the next line */
                        while (1) { if (!get_line()) break; while (*lp == ' ' || *lp == '\t' || *lp == '\n' || *lp == '\r') lp++; if (*lp) break; }
                    }
                    if (*lp != '"') break;
                }
                b[n] = 0;
                t->k = TK_STR; t->s = b; t->slen = n;
            }
            return;
        }
        {   /* punctuators */
            static const struct { const char *s; int k; } ops[] = {
                {"<<=", TK_SHLEQ}, {">>=", TK_SHREQ}, {"...", TK_ELL}, {"->", TK_ARROW}, {"++", TK_INC}, {"--", TK_DEC}, {"<<", TK_SHL}, {">>", TK_SHR},
                {"<=", TK_LE}, {">=", TK_GE}, {"==", TK_EQ}, {"!=", TK_NE}, {"&&", TK_ANDAND}, {"||", TK_OROR}, {"+=", TK_ADDEQ}, {"-=", TK_SUBEQ},
                {"*=", TK_MULEQ}, {"/=", TK_DIVEQ}, {"%=", TK_MODEQ}, {"&=", TK_ANDEQ}, {"|=", TK_OREQ}, {"^=", TK_XOREQ}, {0, 0}
            };
            int i;
            for (i = 0; ops[i].s; i++) {
                size_t n = strlen(ops[i].s);
                if (!strncmp(lp, ops[i].s, n)) { t->k = ops[i].k; lp += n; return; }
            }
            t->k = (unsigned char)*lp++;
        }
    }
}

/* the tokens list[0..n-1] are read before the current token (which is read again after them) and the rest of the queue */
static void unread(token_t *list, int n, int with_current)
{
    int rest = tqn - tqp, total = n + (with_current ? 1 : 0) + rest, i = 0;
    token_t *nq = xm(sizeof(token_t) * (total + 1));
    memcpy(nq, list, sizeof(token_t) * n); i = n;
    if (with_current) {
        nq[i] = tok;
        if (tok.k == TK_STR && tok.s) { nq[i].s = xm(tok.slen + 1); memcpy(nq[i].s, tok.s, tok.slen + 1); }
        i++;
    }
    if (rest) memcpy(nq + i, tq + tqp, sizeof(token_t) * rest);
    free(tq);
    tq = nq; tqn = total; tqp = 0;
}

static void next(void)
{
    if (tok.k == TK_STR && tok.s) { free(tok.s); tok.s = NULL; }
    if (tqp < tqn) {
        tok = tq[tqp++];
        if (tqp == tqn) { free(tq); tq = NULL; tqn = tqp = 0; }
        return;
    }
    if (have_pk) { tok = pk; have_pk = 0; return; }
    lex(&tok);
}
static token_t *peek(void)
{
    if (tqp < tqn) return &tq[tqp];
    if (!have_pk) { lex(&pk); have_pk = 1; }
    return &pk;
}
static int accept(int k) { if (tok.k == k) { next(); return 1; } return 0; }
static void expect(int k)
{
    if (tok.k == k) { next(); return; }
    err("'%c' expected", k < 256 ? k : '?');
}

/* ================================================================ types */
enum { TY_VOID, TY_CHAR, TY_INT, TY_LONG, TY_PTR, TY_ARR, TY_FUNC, TY_STRUCT, TY_UNION };
typedef struct ty {
    uint8_t k, un;
    uint16_t size;
    struct ty *base;                                /* the pointed to type, the element, the result */
    uint16_t n;                                     /* array: number of elements;  function: number of parameters */
    void *aux;                                      /* struct, union: sdef_t;  function: fdesc_t */
    struct ty *ptr;                                 /* the pointer to this type, once made */
} ty_t;
typedef struct fdesc { struct ty **pt; char **pn; uint8_t variadic, proto; } fdesc_t;
typedef struct mem { struct mem *next; char *name; ty_t *t; uint16_t off; } mem_t;
typedef struct sdef { struct sdef *next; char *tag; mem_t *m; struct ty *ty; uint16_t size; uint8_t align, complete; } sdef_t;

static ty_t t_void = { TY_VOID, 0, 0 }, t_char = { TY_CHAR, 0, 1 }, t_uchar = { TY_CHAR, 1, 1 }, t_int = { TY_INT, 0, 2 }, t_uint = { TY_INT, 1, 2 },
            t_long = { TY_LONG, 0, 4 }, t_ulong = { TY_LONG, 1, 4 };

static ty_t *ptr_to(ty_t *t)
{
    if (!t->ptr) {
        t->ptr = palloc(&perm, sizeof(ty_t));
        t->ptr->k = TY_PTR; t->ptr->un = 1; t->ptr->size = 2; t->ptr->base = t;
    }
    return t->ptr;
}
static ty_t *arr_of(ty_t *t, unsigned n)
{
    ty_t *a = palloc(&perm, sizeof(ty_t));
    a->k = TY_ARR; a->base = t; a->n = n; a->size = n * t->size;
    return a;
}
static int isint(const ty_t *t) { return t->k == TY_CHAR || t->k == TY_INT || t->k == TY_LONG; }
static int isptr(const ty_t *t) { return t->k == TY_PTR; }
static int isscalar(const ty_t *t) { return isint(t) || isptr(t); }
static int isagg(const ty_t *t) { return t->k == TY_STRUCT || t->k == TY_UNION; }
static unsigned talign(const ty_t *t)
{
    switch (t->k) {
    case TY_CHAR: return 1;
    case TY_ARR: return talign(t->base);
    case TY_STRUCT: case TY_UNION: return ((sdef_t *)t->aux)->align;
    default: return 2;
    }
}
/* the letter of a type in the intermediate language (a value of a char is an int) */
static char tl(const ty_t *t, int mem)
{
    switch (t->k) {
    case TY_CHAR: return mem ? (t->un ? 'b' : 'c') : 'i';
    case TY_INT: return t->un ? 'u' : 'i';
    case TY_LONG: return t->un ? 'm' : 'l';
    case TY_VOID: return 'v';
    default: return 'u';
    }
}
static int same_type(const ty_t *a, const ty_t *b)
{
    if (a == b) return 1;
    if (a->k != b->k) return 0;
    switch (a->k) {
    case TY_CHAR: case TY_INT: case TY_LONG: return a->un == b->un;
    case TY_PTR: return same_type(a->base, b->base);
    case TY_ARR: return a->n == b->n && same_type(a->base, b->base);
    case TY_STRUCT: case TY_UNION: return a->aux == b->aux;
    default: return 1;
    }
}

/* ================================================================ symbols */
enum { SY_VAR, SY_FUNC, SY_TYPEDEF, SY_ENUMC };
enum { SC_NONE, SC_STATIC, SC_EXTERN };
typedef struct sym {
    struct sym *next;
    char *name;
    ty_t *t;
    uint8_t kind, sc, defined, local, param, used, tent, isr;
    long v;                                          /* enum constant: the value;  local variable, parameter: offset */
    char *label;                                     /* a static local variable: its label */
} sym_t;
#define GHASH 64
static sym_t *gtab[GHASH];
static sym_t *locals;                                /* innermost first (fpool) */
static sdef_t *sdefs;

static unsigned hash(const char *s) { unsigned h = 0; while (*s) h = h * 31 + (unsigned char)*s++; return h % GHASH; }
static sym_t *find_sym(const char *n)
{
    sym_t *s;
    for (s = locals; s; s = s->next) if (!strcmp(s->name, n)) return s;
    for (s = gtab[hash(n)]; s; s = s->next) if (!strcmp(s->name, n)) return s;
    return NULL;
}
static sym_t *find_global(const char *n)
{
    sym_t *s;
    for (s = gtab[hash(n)]; s; s = s->next) if (!strcmp(s->name, n)) return s;
    return NULL;
}
static sym_t *new_global(const char *n)
{
    sym_t *s = palloc(&perm, sizeof *s);
    unsigned h = hash(n);
    s->name = pstr(&perm, n);
    s->next = gtab[h]; gtab[h] = s;
    return s;
}
static sym_t *new_local(const char *n)
{
    sym_t *s = palloc(&fpool, sizeof *s);
    s->name = pstr(&fpool, n);
    s->local = 1;
    s->next = locals; locals = s;
    return s;
}
static sdef_t *find_tag(const char *n)
{
    sdef_t *s;
    for (s = sdefs; s; s = s->next) if (s->tag && !strcmp(s->tag, n)) return s;
    return NULL;
}

/* ================================================================ the intermediate language */
static FILE *irf;
static int lcount;                                   /* label numbers */
static void ir_s(const char *s) { fputs(s, irf); }
static void ir_n(long v) { char t[16]; a9_snprintf(t, sizeof t, "%ld", v); fputs(t, irf); }
static void ir_label(int n) { char t[16]; a9_snprintf(t, sizeof t, ".L%d", n); fputs(t, irf); }
static void ir_stmt_label(char op, int n) { fputc(op, irf); fputc(' ', irf); ir_label(n); fputc('\n', irf); }

/* ================================================================ expression trees */
typedef struct node {
    uint8_t op, lv;                                  /* lv: the node is the address of an object (an lvalue) */
    ty_t *t;
    struct node *l, *r, *x, *nx;
    long v;
    char *s;
    uint8_t mt, at;                                  /* a: letters of the memory type and the arithmetic type;  o: operator char in aux */
    uint8_t o;
} node_t;
static node_t *mk(int op, ty_t *t, node_t *l, node_t *r)
{
    node_t *n = palloc(npool, sizeof *n);
    n->op = op; n->t = t; n->l = l; n->r = r;
    return n;
}
static node_t *mkk(ty_t *t, long v) { node_t *n = mk('K', t, NULL, NULL); n->v = v; return n; }
static int iscon(const node_t *n) { return n->op == 'K'; }

static void ir_node(const node_t *n);
static void ir_tt(const node_t *n)                   /* the type letter of the node as a value */
{
    fputc(tl(n->t, 0), irf);
}
static void ir_node(const node_t *n)
{
    switch (n->op) {
    case 'K': fputc('K', irf); ir_tt(n); fputc(' ', irf); ir_n(n->v); break;
    case 'G': fputs("G ", irf); ir_s(n->s); fputc(' ', irf); ir_n(n->v); break;
    case 'L': fputs("L ", irf); ir_n(n->v); break;
    case 'P': fputs("P ", irf); ir_n(n->v); break;
    case 'M': fputc('M', irf); fputc(n->mt, irf); fputc(' ', irf); ir_node(n->l); break;
    case 'A': fputc('A', irf); fputc(n->mt, irf); fputc(' ', irf); ir_node(n->l); fputc(' ', irf); ir_node(n->r); break;
    case 'a': fputc('a', irf); fputc(n->o, irf); fputc(n->mt, irf); fputc(n->at, irf); fputc(' ', irf); ir_node(n->l); fputc(' ', irf); ir_node(n->r); break;
    case 'i': case 'j': fputc(n->op, irf); fputc(n->mt, irf); fputc(' ', irf); ir_node(n->l); fputc(' ', irf); ir_n(n->v); break;
    case 'n': case '~': case '!': fputc(n->op, irf); fputc(n->at, irf); fputc(' ', irf); ir_node(n->l); break;
    case 'Y': case 'Z': fputc(n->op, irf); fputc(' ', irf); ir_node(n->l); fputc(' ', irf); ir_node(n->r); break;
    case '?': fputc('?', irf); ir_tt(n); fputc(' ', irf); ir_node(n->l); fputc(' ', irf); ir_node(n->x); fputc(' ', irf); ir_node(n->r); break;
    case ',': fputc(',', irf); ir_tt(n); fputc(' ', irf); ir_node(n->l); fputc(' ', irf); ir_node(n->r); break;
    case 'X': fputc('X', irf); fputc(n->at, irf); fputc(n->mt, irf); fputc(' ', irf); ir_node(n->l); break;
    case 'Q': fputs("Q ", irf); ir_n(n->v); fputc(' ', irf); ir_node(n->l); fputc(' ', irf); ir_node(n->r); break;
    case 'W': fputs("W ", irf); ir_n(n->v); fputc(' ', irf); ir_node(n->l); break;
    case 'C': {
        const node_t *a;
        fputc('C', irf); fputc(n->t->k == TY_VOID ? 'v' : tl(n->t, 0), irf); fputc(' ', irf); ir_n(n->v); fputc(' ', irf); ir_node(n->l);
        for (a = n->r; a; a = a->nx) { fputc(' ', irf); ir_node(a); }
        break;
    }
    default:                                          /* binary: + - * / % & | ^ l r < > { } = # */
        fputc(n->op, irf); fputc(n->at, irf); fputc(' ', irf); ir_node(n->l); fputc(' ', irf); ir_node(n->r); break;
    }
}

/* ================================================================ conversions */
static int is32(const ty_t *t) { return t->k == TY_LONG; }
static long norm16(long v, int un) { return un ? (long)(v & 0xFFFFL) : (long)(int16_t)v; }
static long norm(long v, const ty_t *t)               /* the value of a constant in the type t */
{
    if (t->k == TY_CHAR) return t->un ? (long)(v & 0xFF) : (long)(int8_t)v;
    if (t->k == TY_LONG) return t->un ? (long)(uint32_t)v : (long)(int32_t)v;     /* (a unsigned 32 bit value is kept in the long) */
    return norm16(v, t->un);
}

/* a value of type t from the value node n (which is not an lvalue) */
static node_t *conv(node_t *n, ty_t *to)
{
    ty_t *from = n->t;
    if (to->k == TY_VOID) { n->t = to; return n; }
    if (!isscalar(from) || !isscalar(to)) return n;
    if (is32(from) == is32(to)) {
        if (to->k == TY_CHAR) {                       /* a narrow value: kept as an int in the registers */
            if (iscon(n)) { n->v = norm(n->v, to); n->t = to->un ? &t_int : &t_int; return n; }
            { node_t *x = mk('X', &t_int, n, NULL); x->at = to->un ? 'b' : 'c'; x->mt = 'i'; return x; }
        }
        if (iscon(n)) n->v = norm(n->v, to);
        n->t = to;
        return n;
    }
    if (is32(to)) {                                   /* 16 to 32 bit */
        int un = from->un || from->k == TY_PTR;
        if (iscon(n)) { n->v = un ? (n->v & 0xFFFFL) : (long)(int16_t)n->v; n->t = to; return n; }
        { node_t *x = mk('X', to, n, NULL); x->at = 'l'; x->mt = un ? 'u' : 'i'; return x; }
    }
    /* 32 to 16 bit */
    if (iscon(n)) { n->v = norm16(n->v, to->un); n->t = to; return n; }
    { node_t *x = mk('X', to, n, NULL); x->at = 'i'; x->mt = from->un ? 'm' : 'l'; return x; }
}

/* a cast to the type to (char: the value is cut to the byte) */
static node_t *cast(node_t *n, ty_t *to)
{
    if (to->k == TY_CHAR) { n = conv(n, &t_int); return conv(n, to); }
    return conv(n, to);
}

/* an lvalue becomes a value: loaded; arrays and functions become pointers */
static node_t *rv(node_t *n)
{
    ty_t *t = n->t;
    if (t->k == TY_ARR) { n->t = ptr_to(t->base); n->lv = 0; return n; }
    if (t->k == TY_FUNC) { n->t = ptr_to(t); n->lv = 0; return n; }
    if (!n->lv) return n;
    if (isagg(t)) { n->lv = 0; return n; }            /* a struct value is its address */
    {
        node_t *m = mk('M', t->k == TY_CHAR ? &t_int : t, n, NULL);
        m->mt = tl(t, 1);
        return m;
    }
}

static ty_t *arith_common(ty_t *a, ty_t *b)
{
    int ua = a->un || a->k == TY_PTR, ub = b->un || b->k == TY_PTR;
    if ((a->k == TY_LONG && ua) || (b->k == TY_LONG && ub)) return &t_ulong;
    if (a->k == TY_LONG || b->k == TY_LONG) return &t_long;
    if (ua || ub) return &t_uint;
    return &t_int;
}

/* ================================================================ constant folding and binary nodes */
static long fold(int op, long a, long b, const ty_t *t, int *bad)
{
    uint32_t ua, ub;
    int un = t->un || t->k == TY_PTR;
    long r = 0;
    if (is32(t)) { a = un ? (long)(uint32_t)a : (long)(int32_t)a; b = un ? (long)(uint32_t)b : (long)(int32_t)b; }
    ua = (uint32_t)(is32(t) ? a : (un ? (a & 0xFFFFL) : a));
    ub = (uint32_t)(is32(t) ? b : (un ? (b & 0xFFFFL) : b));
    switch (op) {
    case '+': r = a + b; break;
    case '-': r = a - b; break;
    case '*': r = a * b; break;
    case '/': if (!b) { *bad = 1; return 0; } r = un ? (long)(ua / ub) : a / b; break;
    case '%': if (!b) { *bad = 1; return 0; } r = un ? (long)(ua % ub) : a % b; break;
    case '&': r = a & b; break;
    case '|': r = a | b; break;
    case '^': r = a ^ b; break;
    case 'l': r = (long)(int32_t)((uint32_t)a << (b & 31)); break;
    case 'r': r = un ? (long)(ua >> (b & 31)) : (long)((int32_t)a >> (b & 31)); break;
    case '<': return un ? ua < ub : a < b;
    case '>': return un ? ua > ub : a > b;
    case '{': return un ? ua <= ub : a <= b;
    case '}': return un ? ua >= ub : a >= b;
    case '=': return a == b;
    case '#': return a != b;
    }
    return norm(r, t);
}

/* op: the node operators + - * / % & | ^ l r < > { } = #; a and b are values */
static node_t *binary_node(int op, node_t *a, node_t *b)
{
    ty_t *ct;
    node_t *n;
    int cmp = op == '<' || op == '>' || op == '{' || op == '}' || op == '=' || op == '#';
    if (op == 'l' || op == 'r') {                     /* the shift: the type of the left operand, the count an int */
        ct = a->t->k == TY_LONG ? a->t : (a->t->un ? &t_uint : &t_int);
        a = conv(a, ct); b = conv(b, &t_int);
    } else {
        ct = arith_common(a->t, b->t);
        a = conv(a, ct); b = conv(b, ct);
    }
    if (iscon(a) && iscon(b)) {
        int bad = 0;
        long v = fold(op, a->v, b->v, ct, &bad);
        if (bad) err("division by zero in a constant expression");
        else return mkk(cmp ? &t_int : ct, v);
    }
    n = mk(op, cmp ? &t_int : ct, a, b);
    n->at = tl(ct, 0);
    return n;
}

/* pointer + integer: the integer is scaled */
static node_t *ptr_add(int op, node_t *p, node_t *i)
{
    ty_t *pt = p->t;
    long sz = pt->base->k == TY_VOID || pt->base->k == TY_FUNC ? 1 : pt->base->size;
    node_t *n;
    i = conv(i, &t_int);
    if (iscon(i)) i = mkk(&t_int, i->v * sz);
    else if (sz != 1) { i = mk('*', &t_int, i, mkk(&t_int, sz)); i->at = 'i'; }
    if (iscon(i) && p->op == '+' && p->at == 'u' && iscon(p->r) && op == '+') {       /* (p + k1) + k2 */
        node_t *q = mk('+', pt, p->l, mkk(&t_int, p->r->v + i->v));
        q->at = 'u';
        return q;
    }
    n = mk(op, pt, p, i);
    n->at = 'u';
    return n;
}

/* ================================================================ declarations */
static node_t *assign_expr(void);
static node_t *cond_expr(void);
static node_t *expr(void);
static ty_t *type_name(void);
static void stmt(void);
static int in_func;                                  /* inside a function body */
static int cur_off, max_off;                         /* the locals */
static ty_t *ret_type;

typedef struct { ty_t *t; uint8_t sc, is_typedef; } spec_t;

static int is_typename(void)
{
    sym_t *s;
    switch (tok.k) {
    case K_CHAR: case K_INT: case K_SHORT: case K_LONG: case K_SIGNED: case K_UNSIGNED: case K_VOID: case K_STRUCT: case K_UNION: case K_ENUM:
    case K_CONST: case K_VOLATILE: case K_STATIC: case K_EXTERN: case K_TYPEDEF: case K_AUTO: case K_REGISTER: case K_INLINE:
        return 1;
    case TK_ID:
        s = find_sym(tok.name);
        return s && s->kind == SY_TYPEDEF;
    }
    return 0;
}

static long const_int(void)
{
    node_t *n = cond_expr();
    if (!iscon(n)) { err("constant expression expected"); return 0; }
    return n->v;
}

static ty_t *struct_spec(int isunion)
{
    sdef_t *sd = NULL;
    char tag[48];
    tag[0] = 0;
    if (tok.k == TK_ID) { strcpy(tag, tok.name); next(); sd = find_tag(tag); }
    if (!sd || (tok.k == '{' && sd->complete)) {
        if (sd && sd->complete) { err("struct %s is defined again", tag); }
        sd = palloc(&perm, sizeof *sd);
        sd->tag = tag[0] ? pstr(&perm, tag) : NULL;
        sd->align = 1;
        sd->ty = palloc(&perm, sizeof(ty_t));
        sd->ty->k = isunion ? TY_UNION : TY_STRUCT; sd->ty->aux = sd;
        sd->next = sdefs; sdefs = sd;
    }
    if (tok.k == '{') {
        mem_t **tail = &sd->m;
        unsigned off = 0, size = 0;
        next();
        while (tok.k != '}' && tok.k != TK_EOF) {
            spec_t sp;
            if (!is_typename()) { err("member declaration expected"); next(); continue; }
            memset(&sp, 0, sizeof sp);
            { extern void parse_spec(spec_t *); parse_spec(&sp); }
            if (tok.k == ';') { next(); continue; }
            for (;;) {
                char nm[48];
                ty_t *mt;
                mem_t *m;
                unsigned a;
                { extern ty_t *declarator(ty_t *, char *); nm[0] = 0; mt = declarator(sp.t, nm); }
                if (tok.k == ':') { err("bit fields are not supported"); next(); const_int(); }
                if (mt->k == TY_VOID || mt->k == TY_FUNC || (isagg(mt) && !((sdef_t *)mt->aux)->complete)) err("member %s has a wrong type", nm);
                a = talign(mt);
                if (a > sd->align) sd->align = a;
                m = palloc(&perm, sizeof *m);
                m->name = pstr(&perm, nm); m->t = mt;
                if (isunion) { m->off = 0; if (mt->size > size) size = mt->size; }
                else { off = (off + a - 1) & ~(a - 1); m->off = off; off += mt->size; size = off; }
                *tail = m; tail = &m->next;
                if (!accept(',')) break;
            }
            expect(';');
        }
        expect('}');
        sd->size = (size + sd->align - 1) & ~(unsigned)(sd->align - 1);
        sd->ty->size = sd->size;
        sd->complete = 1;
    }
    return sd->ty;
}

static void define_enumc(const char *name, long v)
{
    sym_t *s = in_func ? new_local(name) : new_global(name);
    s->kind = SY_ENUMC; s->t = &t_int; s->v = v; s->defined = 1;
}

static void enum_spec(void)
{
    if (tok.k == TK_ID) next();                       /* the tag is not used: an enum is an int */
    if (tok.k == '{') {
        long v = 0;
        next();
        while (tok.k == TK_ID) {
            char nm[48];
            strcpy(nm, tok.name);
            next();
            if (accept('=')) v = const_int();
            define_enumc(nm, v++);
            if (!accept(',')) break;
        }
        expect('}');
    }
}

/* declaration specifiers: the type, the storage class */
void parse_spec(spec_t *sp)
{
    int seen = 0, un = -1, lng = 0, base = -1, shrt = 0;
    ty_t *t = NULL;
    sp->sc = SC_NONE; sp->is_typedef = 0;
    for (;;) {
        sym_t *s;
        switch (tok.k) {
        case K_TYPEDEF: sp->is_typedef = 1; next(); continue;
        case K_STATIC: sp->sc = SC_STATIC; next(); continue;
        case K_EXTERN: sp->sc = SC_EXTERN; next(); continue;
        case K_AUTO: case K_REGISTER: case K_CONST: case K_VOLATILE: case K_INLINE: next(); continue;
        case K_VOID: base = TY_VOID; seen = 1; next(); continue;
        case K_CHAR: base = TY_CHAR; seen = 1; next(); continue;
        case K_INT: if (base < 0) base = TY_INT; seen = 1; next(); continue;
        case K_SHORT: shrt = 1; if (base < 0) base = TY_INT; seen = 1; next(); continue;
        case K_LONG: lng++; seen = 1; next(); continue;
        case K_SIGNED: un = 0; seen = 1; next(); continue;
        case K_UNSIGNED: un = 1; seen = 1; next(); continue;
        case K_STRUCT: case K_UNION: { int u = tok.k == K_UNION; next(); t = struct_spec(u); seen = 1; continue; }
        case K_ENUM: next(); enum_spec(); base = TY_INT; seen = 1; continue;
        case TK_ID:
            if (seen) break;
            s = find_sym(tok.name);
            if (s && s->kind == SY_TYPEDEF) { t = s->t; seen = 1; next(); continue; }
            break;
        }
        break;
    }
    (void)shrt;
    if (t) { sp->t = t; return; }
    if (!seen) { err("a type is expected"); sp->t = &t_int; return; }
    if (lng) base = TY_LONG;
    switch (base) {
    case TY_VOID: sp->t = &t_void; break;
    case TY_CHAR: sp->t = un == 1 ? &t_uchar : &t_char; break;
    case TY_LONG: sp->t = un == 1 ? &t_ulong : &t_long; break;
    default: sp->t = un == 1 ? &t_uint : &t_int; break;
    }
}

/* the parameters of a function declarator: after '(' */
static ty_t *func_suffix(ty_t *ret)
{
    ty_t *f = palloc(&perm, sizeof(ty_t));
    fdesc_t *fd = palloc(&perm, sizeof *fd);
    ty_t *pts[16];
    char *pns[16];
    int n = 0;
    f->k = TY_FUNC; f->base = ret; f->aux = fd; f->size = 1;
    if (tok.k == ')') { next(); return f; }              /* f(): no prototype */
    fd->proto = 1;
    if (tok.k == K_VOID && peek()->k == ')') { next(); next(); return f; }
    for (;;) {
        spec_t sp;
        char nm[48];
        ty_t *pt;
        extern ty_t *declarator(ty_t *, char *);
        if (tok.k == TK_ELL) { next(); fd->variadic = 1; break; }
        if (!is_typename()) { err("parameter declaration expected"); break; }
        memset(&sp, 0, sizeof sp);
        parse_spec(&sp);
        nm[0] = 0;
        pt = declarator(sp.t, nm);
        if (pt->k == TY_ARR) pt = ptr_to(pt->base);
        else if (pt->k == TY_FUNC) pt = ptr_to(pt);
        if (n < 16) { pts[n] = pt; pns[n] = nm[0] ? pstr(&perm, nm) : (char *)""; n++; } else err("too many parameters");
        if (!accept(',')) break;
    }
    expect(')');
    f->n = n;
    fd->pt = palloc(&perm, sizeof(ty_t *) * (n + 1));
    fd->pn = palloc(&perm, sizeof(char *) * (n + 1));
    memcpy(fd->pt, pts, sizeof(ty_t *) * n);
    memcpy(fd->pn, pns, sizeof(char *) * n);
    return f;
}

/* __attribute__((...)) is skipped */
static int attr_interrupt;                           /* __attribute__((interrupt)) was seen */
static void skip_attrs(void)
{
    while (tok.k == TK_ID && (!strcmp(tok.name, "__attribute__") || !strcmp(tok.name, "__asm__") || !strcmp(tok.name, "asm")) && peek()->k == '(') {
        int depth = 0;
        next();
        do {
            if (tok.k == '(') depth++;
            else if (tok.k == ')') depth--;
            else if (tok.k == TK_ID && (!strcmp(tok.name, "interrupt") || !strcmp(tok.name, "__interrupt__"))) attr_interrupt = 1;
            else if (tok.k == TK_EOF) return;
            next();
        } while (depth > 0);
    }
}

/* after the name: [n] and (params) suffixes, applied to t from the right */
static ty_t *suffixes(ty_t *t)
{
    if (tok.k == '[') {
        long n = -1;
        next();
        if (tok.k != ']') n = const_int();
        expect(']');
        t = suffixes(t);                                 /* the later suffixes are the inner types */
        if (t->k == TY_FUNC) { err("an array of functions"); return t; }
        { ty_t *a = arr_of(t, n < 0 ? 0 : n); a->n = n < 0 ? 0xFFFF : n; if (n < 0) a->size = 0; return a; }
    }
    if (tok.k == '(') {
        next();
        { ty_t *f = func_suffix(t); return f; }
    }
    return t;
}

ty_t *declarator(ty_t *base, char *name)
{
    while (tok.k == '*') { next(); base = ptr_to(base); while (tok.k == K_CONST || tok.k == K_VOLATILE) next(); }
    if (tok.k == '(') {
        token_t *nx = peek();
        if (nx->k == '*' || nx->k == '(' || (nx->k == TK_ID && !(find_sym(nx->name) && find_sym(nx->name)->kind == SY_TYPEDEF))) {
            /* a nested declarator: its tokens are kept and read again with the type that the suffixes after it make */
            token_t *buf = xm(sizeof(token_t) * 41);
            int n = 0, depth = 0;
            ty_t *inner, *res;
            next();                                          /* after the '(' */
            while (tok.k != TK_EOF) {
                if (tok.k == '(') depth++;
                if (tok.k == ')') { if (!depth) break; depth--; }
                if (n < 39) { buf[n] = tok; buf[n].s = NULL; n++; }
                next();
            }
            next();                                          /* after the ')' */
            inner = suffixes(base);
            memset(&buf[n], 0, sizeof(token_t));             /* the end of the kept tokens */
            unread(buf, n + 1, 1);
            free(buf);
            next();
            res = declarator(inner, name);
            if (tok.k == TK_EOF) next();                     /* the end mark: on to the token after the declarator */
            return res;
        }
    }
    if (tok.k == TK_ID) { strcpy(name, tok.name); next(); }
    base = suffixes(base);
    skip_attrs();
    return base;
}

static ty_t *type_name(void)
{
    spec_t sp;
    char nm[48];
    memset(&sp, 0, sizeof sp);
    parse_spec(&sp);
    nm[0] = 0;
    return declarator(sp.t, nm);
}

/* ================================================================ expressions */
static int strn;                                     /* string literal labels */
static const char *cur_section = ".text";            /* the section that the assembly is in (strings go to .rodata and back) */

/* the string literal in tok becomes data; the node is the array */
static node_t *string_node(void)
{
    node_t *n;
    char t[24];
    unsigned i;
    a9_snprintf(t, sizeof t, ".LC%d", ++strn);
    ir_s("S .rodata\nS .align 2\nS "); ir_s(t); ir_s(":\n");
    for (i = 0; i < tok.slen + 1; i += 16) {
        unsigned j, e = tok.slen + 1 - i > 16 ? i + 16 : tok.slen + 1;
        ir_s("S .byte ");
        for (j = i; j < e; j++) { if (j > i) fputc(',', irf); ir_n((unsigned char)tok.s[j]); }
        fputc('\n', irf);
    }
    ir_s("S "); ir_s(cur_section); fputc('\n', irf);
    n = mk('G', arr_of(&t_char, tok.slen + 1), NULL, NULL);
    n->s = pstr(npool, t); n->lv = 1;
    next();
    return n;
}

static sym_t *implicit_func(const char *name)
{
    sym_t *s = new_global(name);
    ty_t *f = palloc(&perm, sizeof(ty_t));
    fdesc_t *fd = palloc(&perm, sizeof *fd);
    f->k = TY_FUNC; f->base = &t_int; f->aux = fd; f->size = 1;
    s->kind = SY_FUNC; s->t = f;
    return s;
}

/* the node for a variable or function */
static node_t *sym_node(sym_t *s)
{
    node_t *n;
    char nm[52];
    s->used = 1;
    switch (s->kind) {
    case SY_ENUMC: return mkk(&t_int, s->v);
    case SY_FUNC:
        a9_snprintf(nm, sizeof nm, "_%s", s->name);
        n = mk('G', s->t, NULL, NULL); n->s = pstr(npool, nm);
        return n;
    case SY_VAR:
        if (s->local && !s->label) { n = mk(s->param ? 'P' : 'L', s->t, NULL, NULL); n->v = s->v; n->lv = 1; return n; }
        n = mk('G', s->t, NULL, NULL); n->lv = 1;
        if (s->label) n->s = s->label;
        else { a9_snprintf(nm, sizeof nm, "_%s", s->name); n->s = pstr(npool, nm); }
        return n;
    }
    err("%s is a type", s->name);
    return mkk(&t_int, 0);
}

static int node_is_null(const node_t *n) { return iscon(n) && n->v == 0; }

/* the member of a struct: n is the address of the struct */
static node_t *member(node_t *n, const char *name)
{
    sdef_t *sd;
    mem_t *m;
    node_t *r;
    if (!isagg(n->t)) { err("a struct or union is expected before .%s", name); return mkk(&t_int, 0); }
    sd = n->t->aux;
    for (m = sd->m; m; m = m->next) if (!strcmp(m->name, name)) break;
    if (!m) { err("no member %s", name); return mkk(&t_int, 0); }
    if (m->off == 0) { n->t = m->t; n->lv = 1; return n; }
    if (n->op == '+' && n->at == 'u' && iscon(n->r)) r = mk('+', m->t, n->l, mkk(&t_int, n->r->v + m->off));      /* (the offsets are added) */
    else r = mk('+', m->t, n, mkk(&t_int, m->off));
    r->at = 'u'; r->lv = 1;
    return r;
}

static node_t *call_node(node_t *f)
{
    ty_t *ft;
    fdesc_t *fd;
    node_t *c, **tail, *a;
    int n = 0, words = 0;
    f = rv(f);
    ft = f->t;
    if (isptr(ft) && ft->base->k == TY_FUNC) ft = ft->base;
    else { err("a function is expected before ("); ft = NULL; }
    next();                                              /* the '(' */
    c = mk('C', ft ? ft->base : &t_int, f, NULL);
    fd = ft ? ft->aux : NULL;
    tail = &c->r;
    if (tok.k != ')') {
        for (;;) {
            a = rv(assign_expr());
            if (isagg(a->t)) err("a struct as an argument is not supported");
            if (fd && n < ft->n && fd->proto) a = cast(a, fd->pt[n]);
            else if (fd && fd->proto && !fd->variadic) err("too many arguments");
            a->nx = NULL;
            *tail = a; tail = &a->nx;
            words += is32(a->t) ? 2 : 1;
            n++;
            if (!accept(',')) break;
        }
    }
    expect(')');
    if (fd && fd->proto && n < ft->n) err("too few arguments");
    c->v = n;
    c->o = words;
    if (isagg(c->t)) err("a struct as a result is not supported");
    return c;
}

static node_t *deref(node_t *p)
{
    node_t *n = rv(p);
    if (!isptr(n->t)) { err("a pointer is expected for *"); return mkk(&t_int, 0); }
    if (n->t->base->k == TY_VOID) { err("a void pointer is dereferenced"); }
    n->lv = 1;
    n->t = n->t->base;
    if (n->t->k == TY_FUNC) n->lv = 0;
    return n;
}

static node_t *incdec(node_t *lv, int post, int delta)
{
    node_t *n;
    long step = delta;
    if (!lv->lv) { err("an lvalue is expected for ++ or --"); return lv; }
    if (isptr(lv->t)) step = delta * (lv->t->base->size ? lv->t->base->size : 1);
    else if (!isint(lv->t)) { err("++ or -- on a wrong type"); return lv; }
    n = mk(post ? 'j' : 'i', lv->t->k == TY_CHAR ? &t_int : lv->t, lv, NULL);
    n->mt = tl(lv->t, 1);
    n->v = step;
    return n;
}

static node_t *postfix(node_t *n)
{
    for (;;) {
        if (tok.k == '[') {
            node_t *i;
            next();
            i = rv(expr());
            expect(']');
            n = rv(n);
            if (isptr(i->t) && !isptr(n->t)) { node_t *t = n; n = i; i = t; }
            if (!isptr(n->t) || !isint(i->t)) { err("wrong operands of []"); return n; }
            n = deref(ptr_add('+', n, i));
        } else if (tok.k == '(') n = call_node(n);
        else if (tok.k == '.') { next(); if (tok.k != TK_ID) { err("a member name is expected"); return n; } n = member(n, tok.name); next(); }
        else if (tok.k == TK_ARROW) {
            next();
            if (tok.k != TK_ID) { err("a member name is expected"); return n; }
            n = rv(n);
            if (!isptr(n->t)) { err("-> needs a pointer"); return n; }
            n->t = n->t->base; n->lv = 1;
            n = member(n, tok.name); next();
        } else if (tok.k == TK_INC || tok.k == TK_DEC) { int d = tok.k == TK_INC ? 1 : -1; next(); n = incdec(n, 1, d); }
        else return n;
    }
}

static node_t *unary(void);

static node_t *primary(void)
{
    node_t *n;
    switch (tok.k) {
    case TK_NUM:
        n = mkk(tok.lg ? (tok.un ? &t_ulong : &t_long) : (tok.un ? &t_uint : &t_int), tok.v);
        next();
        return n;
    case TK_STR: return string_node();
    case TK_ID: {
        sym_t *s = find_sym(tok.name);
        char nm[48];
        strcpy(nm, tok.name);
        next();
        if (!s) {
            if (tok.k == '(') s = implicit_func(nm);
            else { err("%s is not declared", nm); return mkk(&t_int, 0); }
        }
        return sym_node(s);
    }
    case '(':
        next();
        n = expr();
        expect(')');
        return n;
    case K_OFFSETOF: {
        ty_t *t;
        sdef_t *sd;
        mem_t *m;
        long off = 0;
        next(); expect('(');
        t = type_name();
        expect(',');
        if (!isagg(t)) { err("offsetof needs a struct"); return mkk(&t_uint, 0); }
        for (;;) {
            if (tok.k != TK_ID) { err("a member is expected"); break; }
            sd = t->aux;
            for (m = sd->m; m; m = m->next) if (!strcmp(m->name, tok.name)) break;
            if (!m) { err("no member %s", tok.name); break; }
            off += m->off; t = m->t; next();
            if (tok.k == '.' && isagg(t)) { next(); continue; }
            break;
        }
        expect(')');
        return mkk(&t_uint, off);
    }
    default:
        err("an expression is expected");
        if (tok.k != TK_EOF && tok.k != ';' && tok.k != '}') next();
        return mkk(&t_int, 0);
    }
}

static node_t *unary(void)
{
    node_t *n;
    int k = tok.k;
    switch (k) {
    case '&':
        next();
        n = unary();
        if (n->t->k == TY_FUNC) { n->t = ptr_to(n->t); n->lv = 0; return n; }
        if (!n->lv) { err("an lvalue is expected for &"); return n; }
        n->lv = 0; n->t = ptr_to(n->t);
        return n;
    case '*': next(); return deref(unary());
    case '-': case '+': case '~': case '!': {
        next();
        n = rv(unary());
        if (!isscalar(n->t)) { err("wrong operand"); return n; }
        if (k == '!') {
            node_t *z;
            if (iscon(n)) return mkk(&t_int, n->v == 0);
            z = mk('!', &t_int, n, NULL); z->at = tl(n->t, 0);
            return z;
        }
        if (k == '+') return n;
        if (isptr(n->t)) { err("wrong operand"); return n; }
        n = conv(n, is32(n->t) ? n->t : (n->t->un ? &t_uint : &t_int));
        if (iscon(n)) { n->v = norm(k == '-' ? -n->v : ~n->v, n->t); return n; }
        { node_t *z = mk(k == '-' ? 'n' : '~', n->t, n, NULL); z->at = tl(n->t, 0); return z; }
    }
    case TK_INC: case TK_DEC: next(); return incdec(unary(), 0, k == TK_INC ? 1 : -1);
    case K_SIZEOF: {
        long sz;
        next();
        if (tok.k == '(' && ((peek()->k >= K_CHAR && peek()->k <= K_WHILE && 0) || 1)) {
            token_t *nx = peek();
            int istype = nx->k == K_CHAR || nx->k == K_INT || nx->k == K_SHORT || nx->k == K_LONG || nx->k == K_SIGNED || nx->k == K_UNSIGNED ||
                         nx->k == K_VOID || nx->k == K_STRUCT || nx->k == K_UNION || nx->k == K_ENUM || nx->k == K_CONST || nx->k == K_VOLATILE;
            if (nx->k == TK_ID) { sym_t *s = find_sym(nx->name); istype = s && s->kind == SY_TYPEDEF; }
            if (istype) { ty_t *t; next(); t = type_name(); expect(')'); sz = t->size; return mkk(&t_uint, sz); }
        }
        n = unary();
        return mkk(&t_uint, n->t->size);
    }
    case '(': {
        token_t *nx = peek();
        int istype = nx->k == K_CHAR || nx->k == K_INT || nx->k == K_SHORT || nx->k == K_LONG || nx->k == K_SIGNED || nx->k == K_UNSIGNED ||
                     nx->k == K_VOID || nx->k == K_STRUCT || nx->k == K_UNION || nx->k == K_ENUM || nx->k == K_CONST || nx->k == K_VOLATILE;
        if (nx->k == TK_ID) { sym_t *s = find_sym(nx->name); istype = s && s->kind == SY_TYPEDEF; }
        if (istype) {
            ty_t *t;
            next();
            t = type_name();
            expect(')');
            n = rv(unary());
            if (t->k == TY_VOID) { n->t = &t_void; return n; }
            if (!isscalar(t) || !isscalar(n->t)) { if (isagg(t) && isagg(n->t)) return n; err("wrong cast"); return n; }
            return cast(n, t);
        }
        return postfix(primary());
    }
    }
    return postfix(primary());
}

static int binprec(int k, int *op)
{
    switch (k) {
    case '*': *op = '*'; return 10; case '/': *op = '/'; return 10; case '%': *op = '%'; return 10;
    case '+': *op = '+'; return 9; case '-': *op = '-'; return 9;
    case TK_SHL: *op = 'l'; return 8; case TK_SHR: *op = 'r'; return 8;
    case '<': *op = '<'; return 7; case '>': *op = '>'; return 7; case TK_LE: *op = '{'; return 7; case TK_GE: *op = '}'; return 7;
    case TK_EQ: *op = '='; return 6; case TK_NE: *op = '#'; return 6;
    case '&': *op = '&'; return 5; case '^': *op = '^'; return 4; case '|': *op = '|'; return 3;
    case TK_ANDAND: *op = 'Y'; return 2; case TK_OROR: *op = 'Z'; return 1;
    }
    return 0;
}

/* a op b for the values a and b (the arithmetic and comparison rules of C) */
static node_t *make_binary(int op, node_t *a, node_t *b)
{
    int cmp = op == '<' || op == '>' || op == '{' || op == '}' || op == '=' || op == '#';
    if (op == 'Y' || op == 'Z') {
        node_t *n;
        if (!isscalar(a->t) || !isscalar(b->t)) { err("wrong operands of && or ||"); return a; }
        if (iscon(a) && iscon(b)) return mkk(&t_int, op == 'Y' ? (a->v && b->v) : (a->v || b->v));
        n = mk(op, &t_int, a, b);
        return n;
    }
    if (cmp) {
        if (isptr(a->t) || isptr(b->t)) {
            if (isint(a->t)) a = conv(a, &t_uint);
            if (isint(b->t)) b = conv(b, &t_uint);
            a->t = &t_uint; b->t = &t_uint;
            if (!isscalar(a->t) || !isscalar(b->t)) { err("wrong operands of a comparison"); return a; }
            return binary_node(op, a, b);
        }
        if (!isint(a->t) || !isint(b->t)) { err("wrong operands of a comparison"); return a; }
        return binary_node(op, a, b);
    }
    if (op == '+') {
        if (isptr(a->t) && isint(b->t)) return ptr_add('+', a, b);
        if (isint(a->t) && isptr(b->t)) return ptr_add('+', b, a);
    }
    if (op == '-') {
        if (isptr(a->t) && isint(b->t)) return ptr_add('-', a, b);
        if (isptr(a->t) && isptr(b->t)) {
            long sz = a->t->base->size ? a->t->base->size : 1;
            node_t *d;
            a->t = &t_uint; b->t = &t_uint;
            d = binary_node('-', a, b);
            d->t = &t_int; d->at = 'i';
            if (sz == 1) return d;
            return binary_node('/', d, mkk(&t_int, sz));
        }
    }
    if (!isint(a->t) || !isint(b->t)) { err("wrong operands of an arithmetic operator"); return a; }
    return binary_node(op, a, b);
}

static node_t *binary(int minp)
{
    node_t *a = unary();
    for (;;) {
        int op, pr = binprec(tok.k, &op);
        node_t *b;
        if (!pr || pr < minp) return a;
        next();
        a = rv(a);
        b = rv(binary(pr + 1));
        a = make_binary(op, a, b);
    }
}

static node_t *cond_expr(void)
{
    node_t *c = binary(1), *a, *b;
    if (tok.k != '?') return c;
    next();
    c = rv(c);
    if (!isscalar(c->t)) err("a condition must be a scalar");
    a = rv(expr());
    expect(':');
    b = rv(cond_expr());
    {
        ty_t *t;
        node_t *n;
        if (isint(a->t) && isint(b->t)) { t = arith_common(a->t, b->t); a = conv(a, t); b = conv(b, t); }
        else if (isptr(a->t)) { t = a->t; if (isint(b->t)) b = conv(b, &t_uint); }
        else if (isptr(b->t)) { t = b->t; if (isint(a->t)) a = conv(a, &t_uint); }
        else t = a->t;
        if (iscon(c) && iscon(a) && iscon(b)) return c->v ? a : b;
        n = mk('?', t, c, b);
        n->x = a;
        return n;
    }
}

/* a = b, a op= b */
static node_t *assign_to(node_t *lv, int op, node_t *rhs)
{
    node_t *n;
    ty_t *lt = lv->t;
    if (!lv->lv) { err("an lvalue is expected for the assignment"); return lv; }
    if (isagg(lt)) {
        if (op || !isagg(rhs->t) || rhs->t->aux != lt->aux) { err("wrong struct assignment"); return lv; }
        n = mk('Q', lt, lv, rhs); n->v = lt->size;
        return n;
    }
    if (lt->k == TY_ARR || lt->k == TY_FUNC) { err("an array or function is assigned"); return lv; }
    if (!isscalar(rhs->t)) { err("wrong value in an assignment"); return lv; }
    if (!op) {
        n = mk('A', lt->k == TY_CHAR ? &t_int : lt, lv, cast(rhs, lt->k == TY_CHAR ? &t_int : lt));
        n->mt = tl(lt, 1);
        return n;
    }
    {   /* compound */
        ty_t *vt = lt->k == TY_CHAR ? &t_int : lt, *at;
        if (isptr(lt) && (op == '+' || op == '-')) {
            long sz = lt->base->size ? lt->base->size : 1;
            rhs = conv(rhs, &t_int);
            if (iscon(rhs)) rhs = mkk(&t_int, rhs->v * sz);
            else if (sz != 1) { rhs = mk('*', &t_int, rhs, mkk(&t_int, sz)); rhs->at = 'i'; }
            at = &t_uint;
        } else if (op == 'l' || op == 'r') {
            at = vt; rhs = conv(rhs, &t_int);
        } else {
            if (!isint(lt) || !isint(rhs->t)) { err("wrong operands of the assignment operator"); return lv; }
            at = arith_common(vt, rhs->t);
            rhs = conv(rhs, at);
        }
        n = mk('a', vt, lv, rhs);
        n->o = op; n->mt = tl(lt, 1); n->at = tl(at, 0);
        return n;
    }
}

static node_t *assign_expr(void)
{
    node_t *l = cond_expr(), *r;
    int op = 0, k = tok.k;
    switch (k) {
    case '=': break;
    case TK_ADDEQ: op = '+'; break; case TK_SUBEQ: op = '-'; break; case TK_MULEQ: op = '*'; break; case TK_DIVEQ: op = '/'; break;
    case TK_MODEQ: op = '%'; break; case TK_ANDEQ: op = '&'; break; case TK_OREQ: op = '|'; break; case TK_XOREQ: op = '^'; break;
    case TK_SHLEQ: op = 'l'; break; case TK_SHREQ: op = 'r'; break;
    default: return l;
    }
    next();
    r = rv(assign_expr());
    return assign_to(l, op, r);
}

static node_t *expr(void)
{
    node_t *n = assign_expr();
    while (tok.k == ',') {
        node_t *r;
        next();
        n = rv(n);
        r = rv(assign_expr());
        n = mk(',', r->t, n, r);
    }
    return n;
}

/* ================================================================ constants for data */
/* a constant: a number, or a symbol plus an offset */
static int addr_const(const node_t *n, char **sym, long *v)
{
    long a, b;
    char *s1, *s2;
    *sym = NULL;
    switch (n->op) {
    case 'K': *v = n->v; return 1;
    case 'G': *sym = n->s; *v = n->v; return 1;
    case 'X': return addr_const(n->l, sym, v);
    case '+':
        if (!addr_const(n->l, &s1, &a) || !addr_const(n->r, &s2, &b) || (s1 && s2)) return 0;
        *sym = s1 ? s1 : s2; *v = a + b; return 1;
    case '-':
        if (!addr_const(n->l, &s1, &a) || !addr_const(n->r, &s2, &b) || s2) return 0;
        *sym = s1; *v = a - b; return 1;
    }
    return 0;
}

/* ================================================================ initialisers */
static struct { int global; long base; long gpos; } ic;

static void gpad(long off)
{
    if (off > ic.gpos) { ir_s("S .space "); ir_n(off - ic.gpos); fputc('\n', irf); ic.gpos = off; }
}
static void gword(const char *sym, long v)
{
    ir_s("S .word ");
    if (sym) { ir_s(sym); if (v) { fputc(v < 0 ? '-' : '+', irf); ir_n(v < 0 ? -v : v); } }
    else ir_n(v & 0xFFFF);
    fputc('\n', irf);
}

static void init_obj(ty_t *t, long off);

/* the address of the part at off of the local object at base (a part is not given as L base+off: that would look like another variable) */
static node_t *local_at(ty_t *t, long base, long off)
{
    node_t *b = mk('L', t, NULL, NULL), *r;
    b->v = base;
    if (!off) { b->lv = 1; return b; }
    r = mk('+', t, b, mkk(&t_int, off));
    r->at = 'u'; r->lv = 1;
    return r;
}

static void init_scalar(ty_t *t, long off)
{
    node_t *e = rv(assign_expr());
    if (!isscalar(e->t) && !(isagg(t) && isagg(e->t))) { err("wrong initialiser"); return; }
    if (ic.global) {
        char *sym;
        long v;
        gpad(off);
        if (!addr_const((e = isscalar(t) ? cast(e, t->k == TY_CHAR ? &t_int : t) : e), &sym, &v)) { err("the initialiser is not constant"); v = 0; sym = NULL; }
        if (t->k == TY_CHAR) { ir_s("S .byte "); ir_n(v & 255); fputc('\n', irf); }
        else if (t->k == TY_LONG) {
            if (sym) err("an address in a long");
            gword(NULL, v); gword(NULL, v >> 16);
        } else gword(sym, v);
        ic.gpos = off + t->size;
    } else {
        node_t *a = local_at(t, ic.base, off), *st;
        if (isagg(t)) { st = mk('Q', t, a, e); st->v = t->size; }
        else { st = mk('A', t->k == TY_CHAR ? &t_int : t, a, cast(e, t->k == TY_CHAR ? &t_int : t)); st->mt = tl(t, 1); }
        ir_s("X "); ir_node(st); fputc('\n', irf);
    }
}

static void init_array(ty_t *t, long off, int braced)
{
    unsigned i = 0, n = t->n;
    long es = t->base->size;
    while (tok.k != '}' && tok.k != TK_EOF) {
        if (n != 0xFFFF && i >= n) { err("too many initialisers"); break; }
        init_obj(t->base, off + (long)i * es);
        i++;
        if (!accept(',')) break;
    }
    if (n == 0xFFFF) { t->n = i; t->size = i * es; }
    (void)braced;
}

static void init_struct(ty_t *t, long off)
{
    sdef_t *sd = t->aux;
    mem_t *m = sd->m;
    while (tok.k != '}' && tok.k != TK_EOF && m) {
        init_obj(m->t, off + m->off);
        m = t->k == TY_UNION ? NULL : m->next;
        if (!accept(',')) break;
    }
}

static void init_obj(ty_t *t, long off)
{
    if (t->k == TY_ARR) {
        if (tok.k == TK_STR && t->base->k == TY_CHAR) {
            unsigned n = tok.slen + 1, i;
            if (t->n == 0xFFFF) { t->n = n; t->size = n; }
            if (n > t->n) n = t->n;                         /* (the terminating zero may be left out) */
            if (ic.global) {
                gpad(off);
                for (i = 0; i < n; i += 16) {
                    unsigned j, e = n - i > 16 ? i + 16 : n;
                    ir_s("S .byte ");
                    for (j = i; j < e; j++) { if (j > i) fputc(',', irf); ir_n((unsigned char)tok.s[j]); }
                    fputc('\n', irf);
                }
                ic.gpos = off + n;
            } else {
                unsigned k;
                for (k = 0; k < n; k++) {
                    node_t *a = local_at(&t_char, ic.base, off + k), *st;
                    st = mk('A', &t_int, a, mkk(&t_int, (signed char)tok.s[k])); st->mt = 'c';
                    ir_s("X "); ir_node(st); fputc('\n', irf);
                }
            }
            next();
            return;
        }
        if (tok.k == '{') { next(); init_array(t, off, 1); expect('}'); return; }
        init_array(t, off, 0);                                /* brace elision */
        return;
    }
    if (isagg(t)) {
        if (tok.k == '{') { next(); init_struct(t, off); accept(','); expect('}'); return; }
        if (!ic.global) { init_scalar(t, off); return; }       /* a struct value */
        init_struct(t, off);
        return;
    }
    if (tok.k == '{') { next(); init_scalar(t, off); accept(','); expect('}'); return; }
    init_scalar(t, off);
}

/* the number of elements of the initialiser that follows (its tokens are kept and read again) */
static int count_elems(void)
{
    token_t *buf;
    int n = 0, depth = 0, cnt = 0, any = 0;
    if (tok.k == TK_STR) return tok.slen + 1;
    if (tok.k != '{') return 1;
    buf = xm(sizeof(token_t) * 400);
    for (;;) {
        if (n >= 399) { err("the initialiser is too long to count"); break; }
        buf[n] = tok;
        if (tok.k == TK_STR) { buf[n].s = xm(tok.slen + 1); memcpy(buf[n].s, tok.s, tok.slen + 1); } else buf[n].s = NULL;
        n++;
        if (tok.k == '{') depth++;
        else if (tok.k == '}') { depth--; if (depth == 0) break; }
        else if (tok.k == TK_EOF) break;
        else if (depth == 1 && tok.k == ',') { cnt++; any = 0; }
        else if (depth >= 1) any = 1;
        if (tok.k == '{' && depth >= 2) any = 1;
        next();
    }
    cnt += any;
    next();                                               /* the token after the '}' */
    unread(buf, n, 1);
    free(buf);
    next();
    return cnt;
}

/* ================================================================ variables */
static int alloc_local(ty_t *t)
{
    unsigned a = talign(t), off;
    if (t->k == TY_ARR && a < 2) a = 2;                  /* (the string functions of the library work on words when the addresses are even) */
    off = (cur_off + a - 1) & ~(a - 1);
    cur_off = off + t->size;
    if (cur_off > max_off) max_off = cur_off;
    return off;
}

static void ir_expr_stmt(char op, node_t *n)
{
    fputc(op, irf); fputc(' ', irf); ir_node(n); fputc('\n', irf);
}

/* data for a global or a static variable: the label, the initialiser */
static void emit_data(sym_t *s, const char *label, int global)
{
    ty_t *t = s->t;
    ir_s("S .data\n");
    cur_section = ".data";
    if (global) { ir_s("S .global "); ir_s(label); fputc('\n', irf); }
    ir_s("S .align 2\nS "); ir_s(label); ir_s(":\n");
    ic.global = 1; ic.gpos = 0; ic.base = 0;
    if (tok.k == '=') { next(); init_obj(t, 0); }
    if (t->k == TY_ARR && t->n == 0xFFFF) { t->n = 0; t->size = 0; }
    gpad(t->size);
    ir_s("S .text\n");
    cur_section = ".text";
    s->defined = 1;
}

static void declare_global_var(const char *nm, ty_t *t, int sc)
{
    sym_t *s = find_global(nm);
    char lab[52];
    if (!s) { s = new_global(nm); s->kind = SY_VAR; s->t = t; }
    else if (s->kind != SY_VAR) { err("%s is declared as something else", nm); return; }
    else if (s->t->k == TY_ARR && s->t->n == 0xFFFF) s->t = t;
    else if (t->k == TY_ARR && t->n == 0xFFFF) { }
    else s->t = t;
    if (sc == SC_STATIC) s->sc = SC_STATIC;
    a9_snprintf(lab, sizeof lab, "_%s", nm);
    if (tok.k == '=') {
        if (s->defined) err("%s is defined twice", nm);
        if (sc == SC_EXTERN) sc = SC_NONE;
        emit_data(s, pstr(&perm, lab), s->sc != SC_STATIC);
    } else if (sc != SC_EXTERN) { s->tent = 1; }
}

/* the back end is told about the variables (it puts some of them in registers): V L off t / V P off t,  t as in cdef.h, o: not a number */
static void emit_var(char kind, long off, const ty_t *t)
{
    fputs("V ", irf); fputc(kind, irf); fputc(' ', irf); ir_n(off); fputc(' ', irf);
    fputc(isscalar(t) ? tl(t, 1) : 'o', irf); fputc('\n', irf);
}

/* a variable declared in a block */
static void local_var(const char *nm, ty_t *t, int sc)
{
    sym_t *s;
    if (t->k == TY_VOID) { err("a void variable"); return; }
    if (sc == SC_EXTERN) {
        char lab[52];
        a9_snprintf(lab, sizeof lab, "_%s", nm);
        s = new_local(nm); s->kind = SY_VAR; s->t = t; s->label = pstr(&fpool, lab);
        if (!find_global(nm)) { sym_t *g = new_global(nm); g->kind = SY_VAR; g->t = t; }
        return;
    }
    if (sc == SC_STATIC) {
        char lab[24];
        a9_snprintf(lab, sizeof lab, ".LS%d", ++lcount);
        s = new_local(nm); s->kind = SY_VAR; s->t = t; s->label = pstr(&fpool, lab);
        emit_data(s, s->label, 0);
        return;
    }
    {
        int has_init = tok.k == '=';
        if (has_init) next();
        if (t->k == TY_ARR && t->n == 0xFFFF) {             /* the size comes from the initialiser */
            if (!has_init) { err("the size of the array %s is not known", nm); t->n = 0; t->size = 0; }
            else { t->n = count_elems(); t->size = t->n * t->base->size; }
        }
        s = new_local(nm); s->kind = SY_VAR; s->t = t;
        s->v = alloc_local(t);
        emit_var('L', s->v, t);
        if (has_init) {
            ic.global = 0; ic.base = s->v;
            if (tok.k == '{' || t->k == TY_ARR) {            /* an aggregate: all zero first, then the given elements */
                node_t *a = mk('L', t, NULL, NULL), *w;
                a->v = s->v; a->lv = 1;
                w = mk('W', &t_void, a, NULL); w->v = t->size;
                ir_expr_stmt('X', w);
            }
            init_obj(t, 0);
            pfree(&epool);
        }
    }
}

/* ================================================================ statements */
#define MAXNEST 16
static int brk_l[MAXNEST], cnt_l[MAXNEST], nloop;       /* break, continue labels (continue: -1 in a switch) */
typedef struct casent { struct casent *next; long v; int label; int is_default; } casent_t;
typedef struct swctx { casent_t *cases; int dflt, brk; } swctx_t;
static swctx_t *cur_sw;
typedef struct ulabel { struct ulabel *next; char *name; int num; uint8_t defined; } ulabel_t;
static ulabel_t *ulabels;

static int new_label(void) { return ++lcount; }
static void def_label(int n) { ir_stmt_label('D', n); }
static void jump(int n) { ir_stmt_label('J', n); }

static int user_label(const char *name)
{
    ulabel_t *u;
    for (u = ulabels; u; u = u->next) if (!strcmp(u->name, name)) return u->num;
    u = palloc(&fpool, sizeof *u);
    u->name = pstr(&fpool, name); u->num = new_label(); u->next = ulabels; ulabels = u;
    return u->num;
}

static node_t *cond_value(void)
{
    node_t *c = rv(expr());
    if (!isscalar(c->t)) err("a condition must be a scalar");
    return c;
}
static void branch(char op, node_t *c, int label)
{
    fputc(op, irf); fputc(' ', irf); ir_node(c); fputc(' ', irf); ir_label(label); fputc('\n', irf);
}

static void block_items(void);
static void local_decl(void)
{
    spec_t sp;
    memset(&sp, 0, sizeof sp);
    parse_spec(&sp);
    if (tok.k == ';') { next(); return; }
    for (;;) {
        char nm[48];
        ty_t *t;
        nm[0] = 0;
        t = declarator(sp.t, nm);
        if (sp.is_typedef) { sym_t *s = new_local(nm); s->kind = SY_TYPEDEF; s->t = t; }
        else if (t->k == TY_FUNC) {
            sym_t *g = find_global(nm);
            if (!g) { g = new_global(nm); g->kind = SY_FUNC; g->t = t; }
        } else if (!nm[0]) err("a name is expected");
        else local_var(nm, t, sp.sc);
        if (!accept(',')) break;
    }
    expect(';');
}

/* asm("text") or asm("text" : outputs : inputs : clobbers), as GCC writes it:  "=r"(lvalue)  "+r"(lvalue)  "=m"(lvalue)  "r"(value)  "i"(constant)  "m"(lvalue) */
static void asm_stmt(void)
{
    char *tmpl;
    struct { char c[4]; node_t *n; ty_t *t; } ops[10];
    int nout = 0, nin = 0, i, sect;
    next();
    while (tok.k == K_VOLATILE || (tok.k == TK_ID && !strcmp(tok.name, "__volatile__"))) next();
    expect('(');
    if (tok.k != TK_STR) { err("a string is expected in asm"); return; }
    tmpl = xm(tok.slen + 1);
    memcpy(tmpl, tok.s, tok.slen + 1);
    next();
    for (sect = 0; sect < 3 && tok.k == ':'; sect++) {
        next();
        while (tok.k == TK_STR) {
            if (sect == 2) { next(); if (!accept(',')) break; continue; }       /* the clobbers are not used */
            if (nout + nin >= 10) { err("too many operands in asm"); break; }
            {
                char *cs = tok.s;
                int k = 0;
                node_t *e;
                for (; *cs && k < 3; cs++) if (*cs == '=' || *cs == '+') ops[nout + nin].c[k++] = *cs; else if (*cs != '&') ops[nout + nin].c[k++] = *cs;
                ops[nout + nin].c[k] = 0;
                next();
                expect('(');
                e = expr();
                expect(')');
                if (sect == 0) {
                    if (!e->lv) { err("an lvalue is expected for an output of asm"); e = mkk(&t_int, 0); }
                    ops[nout].t = e->t; ops[nout].n = e; nout++;
                } else {
                    char c = ops[nout + nin].c[0];
                    if (c == 'm') { ops[nout + nin].t = e->t; ops[nout + nin].n = e; }
                    else { e = rv(e); ops[nout + nin].t = e->t; ops[nout + nin].n = e; }
                    nin++;
                }
            }
            if (!accept(',')) break;
        }
    }
    expect(')');
    expect(';');
    if (!nout && !nin) {                               /* plain text */
        char *p;
        ir_s(in_func ? "Z " : "S ");                         /* Z: into the code of the function */
        for (p = tmpl; *p; p++) { if (*p == '\n') ir_s(in_func ? "\nZ " : "\nS "); else fputc(*p, irf); }
        fputc('\n', irf);
        free(tmpl);
        return;
    }
    {   /* I nout nin HEX-OF-THE-TEXT, then every operand: the constraint, (outputs: the type letter), the tree */
        char *p;
        fputs("I ", irf); ir_n(nout); fputc(' ', irf); ir_n(nin); fputc(' ', irf);
        for (p = tmpl; *p; p++) { char h[4]; a9_snprintf(h, sizeof h, "%02x", (unsigned char)*p); ir_s(h); }
        if (!*tmpl) ir_s("00");
        for (i = 0; i < nout + nin; i++) {
            node_t *n = ops[i].n;
            fputc(' ', irf); ir_s(ops[i].c);
            if (i < nout) { fputc(' ', irf); fputc(tl(ops[i].t, 1), irf); }
            if (ops[i].c[0] == 'm' || ops[i].c[1] == 'm') { n = mk('+', ops[i].t, n, mkk(&t_int, 0)); n->at = 'u'; }       /* (the address is used: the variable stays in memory) */
            fputc(' ', irf); ir_node(n);
        }
        fputc('\n', irf);
    }
    free(tmpl);
    pfree(&epool);
}

static void expr_stmt(void)
{
    node_t *e = expr();
    if (e->lv) e = rv(e);
    ir_expr_stmt('X', e);
    pfree(&epool);
}

static void stmt(void)
{
    int a, b, c;
    node_t *e;
    switch (tok.k) {
    case ';': next(); return;
    case '{': {
        sym_t *save = locals;
        int save_off = cur_off;
        next();
        block_items();
        expect('}');
        locals = save; cur_off = save_off;
        return;
    }
    case K_IF:
        next(); expect('(');
        e = cond_value();
        expect(')');
        a = new_label();
        branch('U', e, a);
        pfree(&epool);
        stmt();
        if (tok.k == K_ELSE) {
            b = new_label();
            next();
            jump(b); def_label(a);
            stmt();
            def_label(b);
        } else def_label(a);
        return;
    case K_WHILE: {
        /* the test is written after the body (it is parsed first, so it is kept): one jump per turn   J c; D top; body; D c; T cond top; D brk */
        node_t *cnd;
        next(); expect('(');
        a = new_label(); b = new_label(); c = new_label();
        npool = &fpool;
        cnd = cond_value();
        npool = &epool;
        expect(')');
        jump(c); def_label(a);
        if (nloop < MAXNEST) { brk_l[nloop] = b; cnt_l[nloop] = c; nloop++; }
        stmt();
        nloop--;
        def_label(c);
        branch('T', cnd, a);
        def_label(b);
        return;
    }
    case K_DO:
        next();
        a = new_label(); b = new_label(); c = new_label();
        def_label(a);
        if (nloop < MAXNEST) { brk_l[nloop] = b; cnt_l[nloop] = c; nloop++; }
        stmt();
        nloop--;
        def_label(c);
        if (tok.k != K_WHILE) { err("while expected"); return; }
        next(); expect('(');
        e = cond_value();
        expect(')'); expect(';');
        branch('T', e, a);
        pfree(&epool);
        def_label(b);
        return;
    case K_FOR: {
        sym_t *save = locals;
        int save_off = cur_off;
        node_t *inc = NULL;
        next(); expect('(');
        if (tok.k == ';') next();
        else if (is_typename()) local_decl();
        else { expr_stmt(); expect(';'); }
        a = new_label(); b = new_label(); c = new_label();
        {
            node_t *cnd = NULL;
            int d = new_label();
            npool = &fpool;                                /* the test and the increment are parsed now and written after the body */
            if (tok.k != ';') cnd = cond_value();
            expect(';');
            if (tok.k != ')') {
                inc = expr();
                if (inc->lv) inc = rv(inc);
            }
            npool = &epool;
            expect(')');
            if (cnd) jump(d);
            def_label(a);
            if (nloop < MAXNEST) { brk_l[nloop] = b; cnt_l[nloop] = c; nloop++; }
            stmt();
            nloop--;
            def_label(c);
            if (inc) ir_expr_stmt('X', inc);
            if (cnd) { def_label(d); branch('T', cnd, a); }
            else jump(a);
            def_label(b);
        }
        locals = save; cur_off = save_off;
        return;
    }
    case K_SWITCH: {
        swctx_t sw;
        swctx_t *save_sw = cur_sw;
        casent_t *k;
        node_t *tmp, *st;
        ty_t *vt;
        int off;
        next(); expect('(');
        e = rv(expr());
        expect(')');
        if (!isint(e->t)) { err("a switch needs an integer"); e = mkk(&t_int, 0); }
        e = conv(e, is32(e->t) ? e->t : &t_int);
        vt = e->t;
        off = alloc_local(vt);
        emit_var('L', off, vt);                              /* (the value may live in a register) */
        tmp = mk('L', vt, NULL, NULL); tmp->v = off; tmp->lv = 1;
        st = mk('A', vt, tmp, e); st->mt = tl(vt, 1);
        ir_expr_stmt('X', st);
        pfree(&epool);
        sw.cases = NULL; sw.dflt = 0; sw.brk = new_label();
        a = new_label();                                   /* the tests come after the body */
        jump(a);
        cur_sw = &sw;
        if (nloop < MAXNEST) { brk_l[nloop] = sw.brk; cnt_l[nloop] = nloop ? cnt_l[nloop - 1] : -1; nloop++; }
        stmt();
        nloop--;
        cur_sw = save_sw;
        jump(sw.brk);
        def_label(a);
        for (k = sw.cases; k; k = k->next) {
            node_t *l = mk('L', vt, NULL, NULL), *m, *cmp;
            l->v = off; l->lv = 1;
            m = mk('M', vt, l, NULL); m->mt = tl(vt, 1);
            cmp = mk('=', &t_int, m, mkk(vt, k->v)); cmp->at = tl(vt, 0);
            branch('T', cmp, k->label);
        }
        jump(sw.dflt ? sw.dflt : sw.brk);
        def_label(sw.brk);
        pfree(&epool);
        return;
    }
    case K_CASE: {
        long v;
        casent_t *k;
        next();
        v = const_int();
        expect(':');
        if (!cur_sw) { err("case outside of a switch"); stmt(); return; }
        k = palloc(&fpool, sizeof *k);
        k->v = v; k->label = new_label(); k->next = cur_sw->cases; cur_sw->cases = k;
        def_label(k->label);
        stmt();
        return;
    }
    case K_DEFAULT:
        next(); expect(':');
        if (!cur_sw) { err("default outside of a switch"); stmt(); return; }
        cur_sw->dflt = new_label();
        def_label(cur_sw->dflt);
        stmt();
        return;
    case K_BREAK:
        next(); expect(';');
        if (!nloop) err("break outside of a loop or switch"); else jump(brk_l[nloop - 1]);
        return;
    case K_CONTINUE:
        next(); expect(';');
        { int i; for (i = nloop - 1; i >= 0 && cnt_l[i] < 0; i--) ; if (i < 0) err("continue outside of a loop"); else jump(cnt_l[i]); }
        return;
    case K_RETURN:
        next();
        if (tok.k == ';') { next(); ir_s("R\n"); return; }
        e = rv(expr());
        expect(';');
        if (ret_type->k == TY_VOID) { ir_expr_stmt('X', e); ir_s("R\n"); }
        else {
            if (!isscalar(e->t) || !isscalar(ret_type)) err("wrong value in return");
            else e = cast(e, ret_type->k == TY_CHAR ? &t_int : ret_type);
            ir_expr_stmt('R', e);
        }
        pfree(&epool);
        return;
    case K_GOTO:
        next();
        if (tok.k != TK_ID) { err("a label is expected"); return; }
        a = user_label(tok.name);
        next(); expect(';');
        jump(a);
        return;
    case TK_ID:
        if (peek()->k == ':') {
            a = user_label(tok.name);
            next(); next();
            def_label(a);
            stmt();
            return;
        }
        if (!strcmp(tok.name, "asm") || !strcmp(tok.name, "__asm__") || !strcmp(tok.name, "__asm")) { asm_stmt(); return; }
        break;
    }
    if (is_typename()) { local_decl(); return; }
    expr_stmt();
    expect(';');
}

static void block_items(void)
{
    while (tok.k != '}' && tok.k != TK_EOF) {
        int before = nerr;
        if (is_typename()) local_decl(); else stmt();
        if (nerr != before) {                              /* an error: on to the end of the statement */
            while (tok.k != ';' && tok.k != '}' && tok.k != TK_EOF) next();
            if (tok.k == ';') next();
        }
    }
}

/* ================================================================ the program */
static void func_def(sym_t *s, ty_t *ft, const char *nm)
{
    fdesc_t *fd = ft->aux;
    int i, poff = 0;
    char lab[52];
    a9_snprintf(lab, sizeof lab, "_%s", nm);
    if (s->defined) err("%s is defined twice", nm);
    s->defined = 1; s->t = ft;
    in_func = 1;
    locals = NULL; cur_off = max_off = 0; ulabels = NULL; nloop = 0; cur_sw = NULL;
    ret_type = ft->base;
    ir_s("F "); ir_s(lab); fputc(' ', irf); ir_n((s->sc != SC_STATIC) + (s->isr ? 2 : 0)); fputc('\n', irf);
    for (i = 0; i < ft->n; i++) {
        sym_t *p;
        if (!fd->pn[i][0]) { err("the parameter %d has no name", i + 1); continue; }
        p = new_local(fd->pn[i]);
        p->kind = SY_VAR; p->t = fd->pt[i]; p->param = 1; p->v = poff;
        emit_var('P', poff, p->t);
        poff += fd->pt[i]->k == TY_LONG ? 4 : 2;
    }
    expect('{');
    block_items();
    expect('}');
    ir_s("E "); ir_n((max_off + 1) & ~1); fputc('\n', irf);
    pfree(&fpool); pfree(&epool);
    locals = NULL; in_func = 0;
}

static void ext_decl(void)
{
    spec_t sp;
    if (tok.k == TK_ID && (!strcmp(tok.name, "asm") || !strcmp(tok.name, "__asm__") || !strcmp(tok.name, "__asm"))) { asm_stmt(); return; }
    if (tok.k == ';') { next(); return; }
    memset(&sp, 0, sizeof sp);
    parse_spec(&sp);
    if (tok.k == ';') { next(); return; }
    for (;;) {
        char nm[48];
        ty_t *t;
        nm[0] = 0;
        t = declarator(sp.t, nm);
        if (!nm[0]) { err("a name is expected"); break; }
        if (sp.is_typedef) {
            sym_t *s = find_global(nm);
            if (!s) s = new_global(nm);
            s->kind = SY_TYPEDEF; s->t = t;
        } else if (t->k == TY_FUNC) {
            sym_t *s = find_global(nm);
            if (!s) { s = new_global(nm); s->kind = SY_FUNC; }
            else if (s->kind != SY_FUNC) { err("%s is declared as something else", nm); }
            if (!s->t || ((fdesc_t *)t->aux)->proto || !s->defined) s->t = t;
            if (sp.sc == SC_STATIC) s->sc = SC_STATIC;
            if (attr_interrupt) { s->isr = 1; attr_interrupt = 0; }
            if (tok.k == '{') { func_def(s, t, nm); return; }
        } else declare_global_var(nm, t, sp.sc);
        if (!accept(',')) break;
    }
    expect(';');
}

int main(int argc, char **argv)
{
    a9_args(&argc, &argv);
    const char *input = NULL, *outp = NULL;
    int i, verbose = 0;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v")) verbose = 1;
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) outp = argv[++i];
        else if (argv[i][0] == '-' && argv[i][1]) { fputs("usage: cc1 [-o out.ir] file.i\n", stderr); return 1; }
        else input = argv[i];
    }
    if (!input) { fputs("usage: cc1 [-o out.ir] file.i\n", stderr); return 1; }
    inf = fopen(input, "r");
    if (!inf) { fputs("cc1: cannot read the input\n", stderr); return 1; }
    irf = outp ? fopen(outp, "w") : stdout;
    if (!irf) { fputs("cc1: cannot write the output\n", stderr); return 1; }
    cur_file = input;
    next();
    while (tok.k != TK_EOF) {
        int before = nerr;
        ext_decl();
        if (nerr != before) { while (tok.k != ';' && tok.k != '}' && tok.k != TK_EOF) next(); if (tok.k != TK_EOF) next(); }
    }
    {   /* the variables that were declared but not defined: common */
        int h;
        sym_t *s;
        for (h = 0; h < GHASH; h++)
            for (s = gtab[h]; s; s = s->next)
                if (s->kind == SY_VAR && s->tent && !s->defined) {
                    ir_s(s->sc == SC_STATIC ? "S .lcomm _" : "S .comm _"); ir_s(s->name); fputc(',', irf); ir_n(s->t->size ? s->t->size : 2);
                    fputc(',', irf); ir_n(s->t->k == TY_ARR && talign(s->t) < 2 ? 2 : talign(s->t)); fputc('\n', irf);
                }
    }
    if (verbose) { char m[80]; a9_snprintf(m, sizeof m, "cc1: declarations %u bytes, statements %u bytes\n", tot_perm, tot_e + tot_f); fputs(m, stderr); }
    if (outp) fclose(irf);
    return nerr ? 1 : 0;
}
