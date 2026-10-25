/* ============================================================
 * YSD9000_poc  mk09/dev/cpp9.c
 * Version : 0.1.0
 * Date    : 2026-10-26
 * History :
 *   0.1.0  2026-10-26  Initial release.
 * ============================================================ */
/* cpp : the C preprocessor of MK09 (the first pass of the C compiler "cc").   cpp [-Dname[=value]] [-Uname] [-Idir] [-o out.i] file.c
 *
 * #include "x" <x>, #define (object-like and function-like, # and ##, __VA_ARGS__), #undef, #if #ifdef #ifndef #elif #else #endif (integer
 * expressions, defined), #error, #pragma and #line (ignored), __FILE__ and __LINE__.  Comments and continued lines are removed, and every line of the
 * input gives exactly one line of the output (a macro call over several lines gives empty lines after it), so that the line numbers stay right;
 * where an included file starts and ends the output has a line   # 1 "file"   and   # 12 "file"   (as the compilers write it).
 * The memory holds the macros only; the files are read line by line. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "a9lib.h"

#define HASH 128
#define MAXINC 8
#define MAXDIR 12
#define MAXCOND 24

/* ---------------------------------------------------------------- strings */
typedef struct { char *p; unsigned len, cap; } sb_t;

static void *xm(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) { fputs("cpp: out of memory\n", stderr); exit(1); }
    return p;
}
static void sb_put(sb_t *s, int c)
{
    if (s->len + 2 > s->cap) {
        s->cap = s->cap ? s->cap * 2 : 64;
        s->p = realloc(s->p, s->cap);
        if (!s->p) { fputs("cpp: out of memory\n", stderr); exit(1); }
    }
    s->p[s->len++] = c;
    s->p[s->len] = 0;
}
static void sb_puts(sb_t *s, const char *t) { while (*t) sb_put(s, *t++); }
static void sb_putn(sb_t *s, const char *t, unsigned n) { while (n--) sb_put(s, *t++); }
static void sb_free(sb_t *s) { free(s->p); s->p = NULL; s->len = s->cap = 0; }
static char *dupn(const char *s, unsigned n) { char *p = xm(n + 1); memcpy(p, s, n); p[n] = 0; return p; }

/* ------------------------------------------------------------------- errors */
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
    nerr++;
}

/* ------------------------------------------------------------------ macros */
typedef struct macro {
    struct macro *next;
    char *name, *body;
    char **params;
    int np;
    uint8_t fn, variadic;
} macro_t;
static macro_t *mtab[HASH];

static unsigned hash(const char *s) { unsigned h = 0; while (*s) h = h * 31 + (unsigned char)*s++; return h % HASH; }
static macro_t *find_macro(const char *n)
{
    macro_t *m;
    for (m = mtab[hash(n)]; m; m = m->next) if (!strcmp(m->name, n)) return m;
    return NULL;
}
static void undef_macro(const char *n)
{
    macro_t **pp = &mtab[hash(n)];
    while (*pp && strcmp((*pp)->name, n)) pp = &(*pp)->next;
    if (*pp) *pp = (*pp)->next;                  /* (the memory stays: a macro may be in use) */
}
static void add_macro(macro_t *m)
{
    unsigned h;
    undef_macro(m->name);
    h = hash(m->name);
    m->next = mtab[h]; mtab[h] = m;
}
static void define_simple(const char *name, const char *val)
{
    macro_t *m = xm(sizeof *m);
    memset(m, 0, sizeof *m);
    m->name = dupn(name, strlen(name));
    m->body = dupn(val, strlen(val));
    add_macro(m);
}

/* --------------------------------------------------------------- expansion */
typedef struct dis { const macro_t *m; struct dis *up; } dis_t;
static int disabled(const dis_t *d, const macro_t *m) { for (; d; d = d->up) if (d->m == m) return 1; return 0; }

static int isid1(int c) { return isalpha(c) || c == '_'; }
static int isid(int c) { return isalnum(c) || c == '_'; }

/* the physical lines (see read_line): the top level may ask for more when a macro call is not finished */
static char *(*refill)(void);
static int extra_lines;                           /* lines taken by refill for the current output line */

static void expand(const char *in, const dis_t *dis, sb_t *out, int top);

/* one token of the text: its end */
static const char *tok_end(const char *p)
{
    char q;
    if (*p == '"' || *p == '\'') {
        q = *p++;
        while (*p && *p != q) { if (*p == '\\' && p[1]) p++; p++; }
        return *p ? p + 1 : p;
    }
    if (isid1((unsigned char)*p)) { while (isid((unsigned char)*p)) p++; return p; }
    if (isdigit((unsigned char)*p) || (*p == '.' && isdigit((unsigned char)p[1]))) {
        while (isalnum((unsigned char)*p) || *p == '.' || *p == '_' || ((*p == '+' || *p == '-') && (p[-1] == 'e' || p[-1] == 'E') && !(p[-2] == 'x' || p[-2] == 'X'))) p++;
        return p;
    }
    return p + 1;
}

/* the text of an argument as a string literal */
static void stringify(const char *a, sb_t *out)
{
    int sp = 0;
    sb_put(out, '"');
    while (*a == ' ') a++;
    while (*a) {
        if (*a == ' ' || *a == '\t') { sp = 1; a++; continue; }
        if (sp) { sb_put(out, ' '); sp = 0; }
        if (*a == '"' || *a == '\'') {            /* a string or char constant: as it is, but " and \ get a backslash */
            const char *e = tok_end(a);
            for (; a < e; a++) {
                if (*a == '"' || *a == '\\') sb_put(out, '\\');
                sb_put(out, *a);
            }
            continue;
        }
        sb_put(out, *a++);
    }
    sb_put(out, '"');
}

/* the arguments of a call: a points behind '('; returns the pointer behind ')' or NULL (not finished); args are malloc'd strings */
static const char *collect_args(const char *a, char **args, int *nargs, int max)
{
    int depth = 0, n = 0;
    const char *st = a;
    for (;; a++) {
        if (!*a) return NULL;
        if (*a == '"' || *a == '\'') { a = tok_end(a) - 1; continue; }
        if (*a == '(') depth++;
        else if (*a == ')' && depth == 0) break;
        else if (*a == ')') depth--;
        else if (*a == ',' && depth == 0 && n < max - 1) {
            args[n++] = dupn(st, a - st);
            st = a + 1;
        }
    }
    args[n++] = dupn(st, a - st);
    *nargs = n;
    return a + 1;
}

static void trim_arg(char *s)
{
    char *p = s, *e;
    while (*p == ' ' || *p == '\t') p++;
    e = p + strlen(p);
    while (e > p && (e[-1] == ' ' || e[-1] == '\t')) e--;
    memmove(s, p, e - p);
    s[e - p] = 0;
}

/* the body with the arguments put in */
static void substitute(const macro_t *m, char **args, int nargs, const dis_t *dis, sb_t *res)
{
    const char *b = m->body, *e;
    while (*b) {
        if (isid1((unsigned char)*b)) {
            const char *s = b;
            int i, found = -1;
            b = tok_end(b);
            for (i = 0; i < m->np; i++) if (strlen(m->params[i]) == (size_t)(b - s) && !strncmp(m->params[i], s, b - s)) found = i;
            if (m->variadic && b - s == 11 && !strncmp(s, "__VA_ARGS__", 11)) found = m->np - 1;
            if (found >= 0) {
                /* what is before: '#' (stringify) or '##'; what is behind: '##' */
                const char *t = s;
                int before_hash = 0, before_paste = 0, after_paste = 0;
                char *arg = found < nargs ? args[found] : (char *)"";
                while (t > m->body && (t[-1] == ' ' || t[-1] == '\t')) t--;
                if (t > m->body && t[-1] == '#') {
                    if (t - 1 > m->body && t[-2] == '#') before_paste = 1;
                    else before_hash = 1;
                }
                e = b;
                while (*e == ' ' || *e == '\t') e++;
                if (e[0] == '#' && e[1] == '#') after_paste = 1;
                if (before_hash) {
                    /* remove the '#' that was copied */
                    while (res->len && (res->p[res->len - 1] == ' ' || res->p[res->len - 1] == '\t')) res->p[--res->len] = 0;
                    if (res->len) res->p[--res->len] = 0;
                    stringify(arg, res);
                } else if (before_paste || after_paste) sb_puts(res, arg);
                else { sb_t x = {0}; expand(arg, dis, &x, 0); if (x.p) sb_puts(res, x.p); sb_free(&x); }
                continue;
            }
            sb_putn(res, s, b - s);
            continue;
        }
        e = tok_end(b);
        sb_putn(res, b, e - b);
        b = e;
    }
    /* ## : the two sides are joined */
    {
        char *p = res->p, *q;
        while (p && (q = strstr(p, "##")) != NULL) {
            char *l = q, *r = q + 2;
            while (l > res->p && (l[-1] == ' ' || l[-1] == '\t')) l--;
            while (*r == ' ' || *r == '\t') r++;
            memmove(l, r, strlen(r) + 1);
            res->len = strlen(res->p);
            p = l;
        }
    }
}

static void expand(const char *in, const dis_t *dis, sb_t *out, int top)
{
    sb_t cur = {0};
    const char *p;
    int own = 0;
    sb_puts(&cur, in);                           /* (a private copy: the top level may append lines) */
    if (!cur.p) { sb_put(&cur, 0); cur.len = 0; }
    p = cur.p;
    own = 1;
    while (*p) {
        const char *e;
        macro_t *m;
        char name[64];
        size_t l;
        if (!isid1((unsigned char)*p)) {
            e = tok_end(p);
            sb_putn(out, p, e - p);
            p = e;
            continue;
        }
        e = tok_end(p);
        l = e - p;
        if (l >= sizeof name) { sb_putn(out, p, l); p = e; continue; }
        memcpy(name, p, l); name[l] = 0;
        if (!strcmp(name, "__LINE__")) { char t[12]; a9_snprintf(t, sizeof t, "%d", cur_line); sb_puts(out, t); p = e; continue; }
        if (!strcmp(name, "__FILE__")) { sb_put(out, '"'); sb_puts(out, cur_file); sb_put(out, '"'); p = e; continue; }
        m = find_macro(name);
        if (!m || disabled(dis, m)) { sb_putn(out, p, l); p = e; continue; }
        if (!m->fn) {
            sb_t res = {0}, x = {0};
            dis_t d;
            d.m = m; d.up = (dis_t *)dis;
            substitute(m, NULL, 0, &d, &res);
            expand(res.p ? res.p : "", &d, &x, 0);
            if (x.p) sb_puts(out, x.p);
            sb_free(&res); sb_free(&x);
            p = e;
            continue;
        }
        /* a function-like macro: a call needs '(' */
        {
            const char *q = e;
            char *args[16];
            int nargs = 0, i;
            const char *after;
            for (;;) {
                while (*q == ' ' || *q == '\t') q++;
                if (*q || !top || !refill) break;
                {   /* the call may go on in the next line */
                    char *more = refill();
                    size_t off = q - cur.p, poff = p - cur.p, eoff = e - cur.p;
                    if (!more) break;
                    sb_put(&cur, ' '); sb_puts(&cur, more); free(more);
                    extra_lines++;
                    q = cur.p + off; p = cur.p + poff; e = cur.p + eoff;
                }
            }
            if (*q != '(') { sb_putn(out, p, l); p = e; continue; }
            for (;;) {
                after = collect_args(q + 1, args, &nargs, 16);
                if (after) break;
                if (!top || !refill) { err("unterminated call of the macro %s", name); after = q + strlen(q); nargs = 0; break; }
                {
                    char *more = refill();
                    size_t off = q - cur.p, poff = p - cur.p, eoff = e - cur.p;
                    if (!more) { err("unterminated call of the macro %s", name); after = q + strlen(q); nargs = 0; break; }
                    sb_put(&cur, ' '); sb_puts(&cur, more); free(more);
                    extra_lines++;
                    q = cur.p + off; p = cur.p + poff; e = cur.p + eoff;
                }
            }
            for (i = 0; i < nargs; i++) trim_arg(args[i]);
            if (nargs == 1 && !args[0][0] && m->np == 0) nargs = 0;
            if (nargs < m->np - (m->variadic ? 1 : 0) || (nargs > m->np && !m->variadic)) {
                err("the macro %s takes %d arguments, %d given", name, m->np, nargs);
            } else {
                sb_t res = {0}, x = {0};
                dis_t d;
                if (m->variadic && nargs > m->np) {      /* the rest is one argument: joined with the commas */
                    sb_t va = {0};
                    for (i = m->np - 1; i < nargs; i++) { if (i > m->np - 1) sb_put(&va, ','); sb_puts(&va, args[i]); }
                    free(args[m->np - 1]);
                    args[m->np - 1] = va.p;
                    nargs = m->np;
                }
                d.m = m; d.up = (dis_t *)dis;
                substitute(m, args, nargs, &d, &res);
                expand(res.p ? res.p : "", &d, &x, 0);
                if (x.p) sb_puts(out, x.p);
                sb_free(&res); sb_free(&x);
            }
            for (i = 0; i < nargs; i++) free(args[i]);
            p = after;
        }
    }
    if (own) sb_free(&cur);
    if (!out->p) sb_put(out, 0), out->len = 0;
}

/* --------------------------------------------------------------------- files */
typedef struct { FILE *f; char *name; int line; int incomment; int depth_cond; } src_t;
static src_t srcs[MAXINC]; static int nsrc;
static const char *dirs[MAXDIR]; static int ndirs;
static FILE *outf;

/* a logical line of the top file: comments out, continued lines joined; NULL at the end */
static char *read_line(void)
{
    src_t *s = &srcs[nsrc - 1];
    sb_t b = {0};
    int c, q = 0, got = 0;
    for (;;) {
        c = fgetc(s->f);
        if (c == EOF) { if (!got && !b.len) return NULL; break; }
        got = 1;
        if (c == '\r') continue;
        if (s->incomment) {
            if (c == '*') { int d = fgetc(s->f); if (d == '/') { s->incomment = 0; sb_put(&b, ' '); } else ungetc(d, s->f); }
            else if (c == '\n') { s->line++; extra_lines++; }
            continue;
        }
        if (q) {
            sb_put(&b, c);
            if (c == '\\') { int d = fgetc(s->f); if (d != EOF) sb_put(&b, d); continue; }
            if (c == q || c == '\n') q = 0;
            if (c == '\n') break;
            continue;
        }
        if (c == '\\') {
            int d = fgetc(s->f);
            if (d == '\n') { s->line++; extra_lines++; continue; }
            if (d == '\r') { int e = fgetc(s->f); if (e == '\n') { s->line++; extra_lines++; continue; } ungetc(e, s->f); }
            sb_put(&b, c);
            if (d != EOF) ungetc(d, s->f);
            continue;
        }
        if (c == '/') {
            int d = fgetc(s->f);
            if (d == '*') { s->incomment = 1; continue; }
            if (d == '/') { while ((d = fgetc(s->f)) != EOF && d != '\n') ; if (d == '\n') ungetc(d, s->f); continue; }
            if (d != EOF) ungetc(d, s->f);
        }
        if (c == '"' || c == '\'') { q = c; sb_put(&b, c); continue; }
        if (c == '\n') break;
        sb_put(&b, c);
    }
    s->line++;
    if (!b.p) sb_put(&b, 0), b.len = 0;
    return b.p;
}

static int open_src(const char *path, const char *shown)
{
    FILE *f;
    if (nsrc == MAXINC) { err("#include nested too deeply"); return -1; }
    f = fopen(path, "r");
    if (!f) return -1;
    srcs[nsrc].f = f; srcs[nsrc].name = dupn(shown, strlen(shown)); srcs[nsrc].line = 1; srcs[nsrc].incomment = 0;
    nsrc++;
    return 0;
}

/* ------------------------------------------------------------ #if expressions */
static const char *ep;
static long eval_cond(void);
static void es(void) { while (*ep == ' ' || *ep == '\t') ep++; }

static long eval_primary(void)
{
    long v;
    es();
    if (*ep == '(') { ep++; v = eval_cond(); es(); if (*ep == ')') ep++; else err("missing ')' in #if"); return v; }
    if (*ep == '-') { ep++; return -eval_primary(); }
    if (*ep == '+') { ep++; return eval_primary(); }
    if (*ep == '~') { ep++; return ~eval_primary(); }
    if (*ep == '!') { ep++; return !eval_primary(); }
    if (*ep == '\'') {
        ep++;
        if (*ep == '\\') {
            ep++;
            switch (*ep) {
            case 'n': v = 10; break; case 't': v = 9; break; case 'r': v = 13; break; case '0': v = 0; break;
            default: v = *ep;
            }
            ep++;
        } else v = *ep++;
        if (*ep == '\'') ep++;
        return v;
    }
    if (isdigit((unsigned char)*ep)) {
        char *end;
        v = strtoul(ep, &end, 0);
        ep = end;
        while (*ep == 'u' || *ep == 'U' || *ep == 'l' || *ep == 'L') ep++;
        return v;
    }
    if (isid1((unsigned char)*ep)) { while (isid((unsigned char)*ep)) ep++; return 0; }
    err("syntax error in #if");
    if (*ep) ep++;
    return 0;
}

static int prec_of(const char *p, int *len)
{
    *len = 1;
    switch (*p) {
    case '*': case '/': case '%': return 10;
    case '+': case '-': return 9;
    case '<': if (p[1] == '<') { *len = 2; return 8; } if (p[1] == '=') *len = 2; return 7;
    case '>': if (p[1] == '>') { *len = 2; return 8; } if (p[1] == '=') *len = 2; return 7;
    case '=': if (p[1] == '=') { *len = 2; return 6; } return 0;
    case '!': if (p[1] == '=') { *len = 2; return 6; } return 0;
    case '&': if (p[1] == '&') { *len = 2; return 2; } return 5;
    case '^': return 4;
    case '|': if (p[1] == '|') { *len = 2; return 1; } return 3;
    }
    return 0;
}

static long eval_bin(int minp)
{
    long l = eval_primary();
    for (;;) {
        int len, pr;
        char c, c2;
        long r;
        es();
        pr = prec_of(ep, &len);
        if (!pr || pr < minp) break;
        c = ep[0]; c2 = len == 2 ? ep[1] : 0;
        ep += len;
        r = eval_bin(pr + 1);
        switch (c) {
        case '*': l *= r; break;
        case '/': if (!r) { err("division by zero in #if"); r = 1; } l /= r; break;
        case '%': if (!r) { err("division by zero in #if"); r = 1; } l %= r; break;
        case '+': l += r; break; case '-': l -= r; break;
        case '<': l = c2 == '<' ? l << r : c2 == '=' ? l <= r : l < r; break;
        case '>': l = c2 == '>' ? l >> r : c2 == '=' ? l >= r : l > r; break;
        case '=': l = l == r; break; case '!': l = l != r; break;
        case '&': l = c2 == '&' ? (l && r) : (l & r); break;
        case '|': l = c2 == '|' ? (l || r) : (l | r); break;
        case '^': l ^= r; break;
        }
    }
    return l;
}

static long eval_cond(void)
{
    long c = eval_bin(1), a, b;
    es();
    if (*ep != '?') return c;
    ep++;
    a = eval_cond();
    es();
    if (*ep == ':') ep++; else err("missing ':' in #if");
    b = eval_cond();
    return c ? a : b;
}

static long if_value(const char *line)
{
    sb_t pre = {0}, x = {0};
    const char *p = line;
    long v;
    /* defined X / defined(X) first */
    while (*p) {
        if (isid1((unsigned char)*p)) {
            const char *e = tok_end(p);
            if (e - p == 7 && !strncmp(p, "defined", 7)) {
                char nm[64]; size_t l; int paren = 0;
                while (*e == ' ') e++;
                if (*e == '(') { paren = 1; e++; while (*e == ' ') e++; }
                p = e; e = tok_end(p);
                l = e - p; if (l >= sizeof nm) l = sizeof nm - 1;
                memcpy(nm, p, l); nm[l] = 0;
                while (*e == ' ') e++;
                if (paren && *e == ')') e++;
                sb_put(&pre, find_macro(nm) ? '1' : '0');
                p = e;
                continue;
            }
            sb_putn(&pre, p, e - p);
            p = e;
            continue;
        }
        {
            const char *e = tok_end(p);
            sb_putn(&pre, p, e - p);
            p = e;
        }
    }
    expand(pre.p ? pre.p : "", NULL, &x, 0);
    ep = x.p ? x.p : "";
    v = eval_cond();
    es();
    if (*ep) err("junk in #if");
    sb_free(&pre); sb_free(&x);
    return v;
}

/* --------------------------------------------------------------- directives */
static int conds[MAXCOND];                       /* 1: the group is on, 0: off, 2: an earlier group was taken */
static int ncond;
static int active(void) { int i; for (i = 0; i < ncond; i++) if (conds[i] != 1) return 0; return 1; }

static void do_define(char *rest)
{
    macro_t *m = xm(sizeof *m);
    char *p = rest, *e;
    memset(m, 0, sizeof *m);
    while (*p == ' ' || *p == '\t') p++;
    if (!isid1((unsigned char)*p)) { err("#define needs a name"); free(m); return; }
    e = (char *)tok_end(p);
    m->name = dupn(p, e - p);
    p = e;
    if (*p == '(') {                              /* function-like: the '(' is right behind the name */
        char *pl[16];
        int n = 0;
        m->fn = 1;
        p++;
        for (;;) {
            while (*p == ' ' || *p == '\t') p++;
            if (*p == ')') { p++; break; }
            if (p[0] == '.' && p[1] == '.' && p[2] == '.') {
                m->variadic = 1; p += 3;
                pl[n++] = dupn("__VA_ARGS__", 11);
                while (*p == ' ') p++;
                if (*p == ')') p++;
                break;
            }
            if (!isid1((unsigned char)*p) || n == 16) { err("bad parameter list of the macro %s", m->name); break; }
            e = (char *)tok_end(p);
            pl[n++] = dupn(p, e - p);
            p = e;
            while (*p == ' ') p++;
            if (*p == ',') p++;
        }
        m->np = n;
        m->params = xm(sizeof(char *) * (n + 1));
        memcpy(m->params, pl, sizeof(char *) * n);
    }
    while (*p == ' ' || *p == '\t') p++;
    e = p + strlen(p);
    while (e > p && (e[-1] == ' ' || e[-1] == '\t')) e--;
    m->body = dupn(p, e - p);
    add_macro(m);
}

static void emit_marker(int line, const char *file)
{
    char t[16];
    fputs("# ", outf);
    a9_snprintf(t, sizeof t, "%d", line);
    fputs(t, outf);
    fputs(" \"", outf);
    fputs(file, outf);
    fputs("\"\n", outf);
}

static void do_include(char *rest)
{
    char name[100], path[160];
    char *p = rest;
    size_t l = 0;
    int quote, i;
    sb_t x = {0};
    while (*p == ' ' || *p == '\t') p++;
    if (isid1((unsigned char)*p)) { expand(p, NULL, &x, 0); p = x.p ? x.p : (char *)""; while (*p == ' ') p++; }
    if (*p != '"' && *p != '<') { err("#include expects \"file\" or <file>"); sb_free(&x); return; }
    quote = *p++ == '"';
    while (*p && *p != (quote ? '"' : '>') && l < sizeof name - 1) name[l++] = *p++;
    name[l] = 0;
    sb_free(&x);
    if (quote) {                                  /* next to the including file first */
        const char *cn = srcs[nsrc - 1].name, *sl = strrchr(cn, '/');
        if (sl) a9_snprintf(path, sizeof path, "%.*s/%s", (int)(sl - cn), cn, name);
        else a9_snprintf(path, sizeof path, "%s", name);
        if (open_src(path, path) == 0) goto opened;
    }
    for (i = 0; i < ndirs; i++) {
        a9_snprintf(path, sizeof path, "%s/%s", dirs[i], name);
        if (open_src(path, path) == 0) goto opened;
    }
    err("cannot open the include file '%s'", name);
    return;
opened:
    emit_marker(1, srcs[nsrc - 1].name);
}

/* a long line is written in pieces (at the ends of tokens): the compiler reads lines of a limited length; returns the number of breaks */
static int put_split(const char *s)
{
    int col = 0, breaks = 0;
    while (*s) {
        const char *e = tok_end(s);
        if (col >= 700 && (*s != ' ') && e > s) { fputc('\n', outf); col = 0; breaks++; }
        fwrite(s, 1, e - s, outf);
        col += e - s;
        s = e;
    }
    return breaks;
}

static int directive(char *line)
{
    char *p = line, *rest;
    char word[16];
    size_t l = 0;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '#') return 0;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    while (isalpha((unsigned char)*p) && l < sizeof word - 1) word[l++] = *p++;
    word[l] = 0;
    rest = p;
    while (*rest == ' ' || *rest == '\t') rest++;
    if (!strcmp(word, "if") || !strcmp(word, "ifdef") || !strcmp(word, "ifndef")) {
        int v = 0;
        if (ncond == MAXCOND) { err("conditions nested too deeply"); return 1; }
        if (!active()) v = 2;
        else if (word[2] == 0) v = if_value(rest) != 0;
        else {
            char nm[64]; size_t k = 0;
            while (isid((unsigned char)rest[k]) && k < sizeof nm - 1) { nm[k] = rest[k]; k++; }
            nm[k] = 0;
            v = (find_macro(nm) != NULL) == (word[2] == 'd');
        }
        conds[ncond++] = v;
        return 1;
    }
    if (!strcmp(word, "elif") || !strcmp(word, "else")) {
        int outer = 1, i;
        if (!ncond) { err("#%s without #if", word); return 1; }
        for (i = 0; i < ncond - 1; i++) if (conds[i] != 1) outer = 0;
        if (!outer) return 1;
        if (conds[ncond - 1] == 1) conds[ncond - 1] = 2;
        else if (conds[ncond - 1] == 0) conds[ncond - 1] = word[1] == 'l' && word[2] == 's' ? 1 : (if_value(rest) != 0);
        return 1;
    }
    if (!strcmp(word, "endif")) { if (!ncond) err("#endif without #if"); else ncond--; return 1; }
    if (!active()) return 1;
    if (!strcmp(word, "define")) do_define(rest);
    else if (!strcmp(word, "undef")) { char nm[64]; size_t k = 0; while (isid((unsigned char)rest[k]) && k < sizeof nm - 1) { nm[k] = rest[k]; k++; } nm[k] = 0; undef_macro(nm); }
    else if (!strcmp(word, "include")) do_include(rest);
    else if (!strcmp(word, "error")) err("#error %s", rest);
    else if (!strcmp(word, "pragma") || !strcmp(word, "line") || !word[0]) { }
    else err("unknown directive #%s", word);
    return 1;
}

/* ---------------------------------------------------------------------- main */
static char *refill_top(void)
{
    char *l;
    if (!nsrc) return NULL;
    l = read_line();
    return l;
}

int main(int argc, char **argv)
{
    a9_args(&argc, &argv);
    const char *input = NULL, *outp = NULL;
    int i;
    char *line;
    define_simple("__YSD9000__", "1");
    define_simple("__YSD9000_POC__", "1");
    define_simple("__STDC__", "1");
    define_simple("__STDC_HOSTED__", "0");
    define_simple("__SIZEOF_INT__", "2");
    define_simple("__SIZEOF_LONG__", "4");
    define_simple("__SIZEOF_POINTER__", "2");
    define_simple("__CHAR_BIT__", "8");
    define_simple("__CC9__", "1");
    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-o") && i + 1 < argc) outp = argv[++i];
        else if (!strncmp(a, "-D", 2)) {
            const char *d = a[2] ? a + 2 : (i + 1 < argc ? argv[++i] : "");
            const char *eq = strchr(d, '=');
            char nm[64];
            size_t l = eq ? (size_t)(eq - d) : strlen(d);
            if (l >= sizeof nm) l = sizeof nm - 1;
            memcpy(nm, d, l); nm[l] = 0;
            define_simple(nm, eq ? eq + 1 : "1");
        } else if (!strncmp(a, "-U", 2)) undef_macro(a[2] ? a + 2 : (i + 1 < argc ? argv[++i] : ""));
        else if (!strncmp(a, "-I", 2)) { if (ndirs < MAXDIR) dirs[ndirs++] = a[2] ? a + 2 : (i + 1 < argc ? argv[++i] : ""); }
        else if (a[0] == '-' && a[1]) { fputs("usage: cpp [-Dname[=value]] [-Uname] [-Idir] [-o out.i] file.c\n", stderr); return 1; }
        else input = a;
    }
    if (!input) { fputs("usage: cpp [-Dname[=value]] [-Uname] [-Idir] [-o out.i] file.c\n", stderr); return 1; }
    if (ndirs < MAXDIR) dirs[ndirs++] = "/inc";
    outf = outp ? fopen(outp, "w") : stdout;
    if (!outf) { fputs("cpp: cannot write the output\n", stderr); return 1; }
    if (open_src(input, input)) { fputs("cpp: cannot read the input\n", stderr); return 1; }
    refill = refill_top;
    emit_marker(1, input);
    while (nsrc) {
        int before;
        cur_file = srcs[nsrc - 1].name;
        cur_line = srcs[nsrc - 1].line;
        extra_lines = 0;
        line = read_line();
        if (!line) {
            fclose(srcs[nsrc - 1].f);
            free(srcs[nsrc - 1].name);
            nsrc--;
            if (nsrc) emit_marker(srcs[nsrc - 1].line, srcs[nsrc - 1].name);
            continue;
        }
        before = nsrc;
        if (directive(line)) {
            int k = extra_lines;
            if (nsrc == before) fputc('\n', outf);          /* (an #include has written its marker) */
            while (k-- > 0) fputc('\n', outf);
        } else if (!active()) {
            int k = extra_lines;
            fputc('\n', outf);
            while (k-- > 0) fputc('\n', outf);
        } else {
            sb_t x = {0};
            int k;
            int splits = 0;
            expand(line, NULL, &x, 1);
            splits = put_split(x.p ? x.p : "");
            fputc('\n', outf);
            for (k = 0; k < extra_lines; k++) fputc('\n', outf);
            if (splits) emit_marker(srcs[nsrc - 1].line, srcs[nsrc - 1].name);      /* (the line numbers go on as they were) */
            sb_free(&x);
        }
        free(line);
    }
    if (ncond) err("missing #endif");
    if (outp) fclose(outf);
    return nerr ? 1 : 0;
}
