/* ============================================================
 * YSD9000_poc  src/cc/lex.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* ysd-cc front end, part 1: tokenizer and C preprocessor (macros, conditionals, include). */
#include "cc.h"
#include <setjmp.h>

int cc_nwarn;
int opt_werror;

void error_at(token_t *t, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    if (t) fprintf(stderr, "%s:%d: error: ", t->file ? t->file : "<input>", t->line);
    else fprintf(stderr, "error: ");
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}
void warn_at(token_t *t, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    if (t) fprintf(stderr, "%s:%d: warning: ", t->file ? t->file : "<input>", t->line);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    cc_nwarn++;
}

/* ---------------------------------------------------------------- tokenizer */
static token_t *new_token(int kind, const char *file, int line)
{
    token_t *t = xcalloc(1, sizeof *t);
    t->kind = kind; t->file = file; t->line = line;
    return t;
}

static const char *puncts[] = {
    "<<=", ">>=", "...", "->", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||",
    "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "##", NULL
};

static int read_escape(const char **pp)
{
    const char *p = *pp;
    int c = *p++;
    if (c >= '0' && c <= '7') {
        int v = c - '0';
        for (int n = 1; n < 3 && *p >= '0' && *p <= '7'; n++) v = v * 8 + (*p++ - '0');
        *pp = p;
        return v & 0xFF;
    }
    if (c == 'x') {
        int v = 0;
        while (isxdigit((unsigned char)*p)) { v = v * 16 + (isdigit((unsigned char)*p) ? *p - '0' : tolower(*p) - 'a' + 10); p++; }
        *pp = p;
        return v & 0xFF;
    }
    *pp = p;
    switch (c) {
    case 'a': return 7; case 'b': return 8; case 't': return 9; case 'n': return 10;
    case 'v': return 11; case 'f': return 12; case 'r': return 13; case 'e': return 27;
    default: return c;
    }
}

static token_t *tokenize_buf(const char *file, const char *p)
{
    token_t head = {0}, *cur = &head;
    int line = 1;
    bool bol = true, spc = false;
    while (*p) {
        if (!strncmp(p, "//", 2)) { while (*p && *p != '\n') p++; continue; }
        if (!strncmp(p, "/*", 2)) {
            const char *q = p + 2;
            while (*q && strncmp(q, "*/", 2)) { if (*q == '\n') line++; q++; }
            if (!*q) { fprintf(stderr, "%s:%d: error: unterminated comment\n", file, line); exit(1); }
            p = q + 2; spc = true;
            continue;
        }
        if (*p == '\n') { p++; line++; bol = true; spc = false; continue; }
        if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\f' || *p == '\v') { p++; spc = true; continue; }
        token_t *t = NULL;
        if (isdigit((unsigned char)*p) || (*p == '.' && isdigit((unsigned char)p[1]))) {
            const char *q = p;
            t = new_token(TK_NUM, file, line);
            int base = 10;
            if (q[0] == '0' && (q[1] == 'x' || q[1] == 'X')) { base = 16; q += 2; }
            else if (q[0] == '0' && (q[1] == 'b' || q[1] == 'B')) { base = 2; q += 2; }
            else if (q[0] == '0') base = 8;
            uint64_t v = 0;
            while (isxdigit((unsigned char)*q) && (base == 16 || (*q >= '0' && *q <= '9'))) {
                int d = isdigit((unsigned char)*q) ? *q - '0' : tolower(*q) - 'a' + 10;
                if (d >= base) break;
                v = v * base + d; q++;
            }
            for (;;) {
                if (*q == 'u' || *q == 'U') { t->is_unsigned = true; q++; }
                else if (*q == 'l' || *q == 'L') { t->is_long = true; q++; }
                else break;
            }
            if (*q == '.' || ((*q == 'e' || *q == 'E') && base == 10) || isalnum((unsigned char)*q) || *q == '_') {
                fprintf(stderr, "%s:%d: error: floating-point and malformed numeric constants are not supported\n", file, line);
                exit(1);
            }
            t->val = (int64_t)v;
            t->str = xstrndup(p, q - p);
            t->len = base;          /* remember radix for typing */
            p = q;
        } else if (*p == '"') {
            buf_t b = {0};
            const char *q = p + 1;
            while (*q && *q != '"') {
                if (*q == '\n') { fprintf(stderr, "%s:%d: error: unterminated string\n", file, line); exit(1); }
                if (*q == '\\') { q++; buf_put8(&b, read_escape(&q)); }
                else buf_put8(&b, *q++);
            }
            if (!*q) { fprintf(stderr, "%s:%d: error: unterminated string\n", file, line); exit(1); }
            buf_put8(&b, 0);
            t = new_token(TK_STR, file, line);
            t->str = (char *)b.p; t->len = b.len;
            p = q + 1;
        } else if (*p == '\'') {
            const char *q = p + 1;
            int c;
            if (*q == '\\') { q++; c = read_escape(&q); } else c = (signed char)*q++;
            if (*q != '\'') { fprintf(stderr, "%s:%d: error: bad character constant\n", file, line); exit(1); }
            t = new_token(TK_CHAR, file, line);
            t->val = c;
            p = q + 1;
        } else if (isalpha((unsigned char)*p) || *p == '_' || *p == '$') {
            const char *q = p;
            while (isalnum((unsigned char)*q) || *q == '_' || *q == '$') q++;
            t = new_token(TK_IDENT, file, line);
            t->str = xstrndup(p, q - p);
            p = q;
        } else {
            int n = 1;
            for (const char **pp = puncts; *pp; pp++) if (!strncmp(p, *pp, strlen(*pp))) { n = strlen(*pp); break; }
            if (!strchr("+-*/%&|^~!<>=?:;,.()[]{}#", *p)) {
                fprintf(stderr, "%s:%d: error: stray character '%c' (0x%02X)\n", file, line, *p, (unsigned char)*p);
                exit(1);
            }
            t = new_token(TK_PUNCT, file, line);
            t->str = xstrndup(p, n);
            p += n;
        }
        t->bol = bol; t->spc = spc;
        bol = false; spc = false;
        cur = cur->next = t;
    }
    cur->next = new_token(TK_EOF, file, line);
    return head.next;
}

static char *read_source(const char *path)
{
    char *t;
    if (!strcmp(path, "-")) {
        buf_t b = {0}; char tmp[4096]; size_t n;
        while ((n = fread(tmp, 1, sizeof tmp, stdin)) > 0) buf_put(&b, tmp, n);
        buf_put8(&b, 0);
        t = (char *)b.p;
    } else t = read_file(path, NULL);
    if (!t) return NULL;
    /* splice backslash-newline */
    char *d = t, *s = t;
    int pending = 0;
    while (*s) {
        if (s[0] == '\\' && s[1] == '\n') { s += 2; pending++; continue; }
        if (s[0] == '\\' && s[1] == '\r' && s[2] == '\n') { s += 3; pending++; continue; }
        *d++ = *s;
        if (*s == '\n') { /* keep line numbers right: re-insert removed newlines after this line */
            for (; pending; pending--) *d++ = '\n';
        }
        s++;
    }
    *d = 0;
    return t;
}

token_t *tokenize_file(const char *path)
{
    char *src = read_source(path);
    if (!src) return NULL;
    return tokenize_buf(xstrdup(path), src);
}

/* -------------------------------------------------------------- preprocessor */
typedef struct macro_param { struct macro_param *next; char *name; } macro_param_t;
typedef struct macro_arg { struct macro_arg *next; char *name; bool is_va; token_t *tok; } macro_arg_t;
typedef token_t *(*macro_handler_t)(token_t *);
typedef struct macro {
    struct macro *next;
    char *name;
    bool is_objlike;
    macro_param_t *params;
    char *va_name;
    token_t *body;
    macro_handler_t handler;
    bool deleted;
} macro_t;

typedef struct cond_incl { struct cond_incl *next; int ctx; token_t *tok; bool included; } cond_incl_t;
enum { IN_THEN, IN_ELIF, IN_ELSE };

static macro_t *macros;
static cond_incl_t *cond_incl;
static const char **inc_dirs; static int ninc;
static int include_depth;

void cpp_add_include_dir(const char *d) { inc_dirs = xrealloc(inc_dirs, sizeof(char *) * (ninc + 1)); inc_dirs[ninc++] = xstrdup(d); }

static bool is_hash(token_t *t) { return t->kind == TK_PUNCT && t->bol && !strcmp(t->str, "#"); }
static bool equal(token_t *t, const char *s) { return (t->kind == TK_PUNCT || t->kind == TK_IDENT) && !strcmp(t->str, s); }

static token_t *copy_token(token_t *t) { token_t *c = xmalloc(sizeof *c); *c = *t; c->next = NULL; return c; }
static token_t *new_eof(token_t *t) { token_t *e = copy_token(t); e->kind = TK_EOF; e->str = NULL; return e; }

static token_t *skip_line(token_t *t)
{
    if (t->bol || t->kind == TK_EOF) return t;
    warn_at(t, "extra tokens at end of directive");
    while (!t->bol && t->kind != TK_EOF) t = t->next;
    return t;
}
static token_t *copy_line(token_t **rest, token_t *t)
{
    token_t head = {0}, *cur = &head;
    for (; !t->bol && t->kind != TK_EOF; t = t->next) cur = cur->next = copy_token(t);
    cur->next = new_eof(t);
    *rest = t;
    return head.next;
}
static token_t *append(token_t *a, token_t *b)
{
    if (!a || a->kind == TK_EOF) return b;
    token_t head = {0}, *cur = &head;
    for (; a && a->kind != TK_EOF; a = a->next) cur = cur->next = copy_token(a);
    cur->next = b;
    return head.next;
}

static hideset_t *hs_new(const char *n, hideset_t *next) { hideset_t *h = xmalloc(sizeof *h); h->name = xstrdup(n); h->next = next; return h; }
static bool hs_contains(hideset_t *h, const char *n) { for (; h; h = h->next) if (!strcmp(h->name, n)) return true; return false; }
static hideset_t *hs_union(hideset_t *a, hideset_t *b)
{
    hideset_t head = {0}, *cur = &head;
    for (; a; a = a->next) cur = cur->next = hs_new(a->name, NULL);
    cur->next = b;
    return head.next;
}
static hideset_t *hs_intersection(hideset_t *a, hideset_t *b)
{
    hideset_t head = {0}, *cur = &head;
    for (; a; a = a->next) if (hs_contains(b, a->name)) cur = cur->next = hs_new(a->name, NULL);
    return head.next;
}
static token_t *add_hideset(token_t *t, hideset_t *hs)
{
    token_t head = {0}, *cur = &head;
    for (; t && t->kind != TK_EOF; t = t->next) {
        token_t *c = copy_token(t);
        c->hs = hs_union(c->hs, hs);
        cur = cur->next = c;
    }
    cur->next = t;
    return head.next;
}

static macro_t *find_macro(token_t *t)
{
    if (t->kind != TK_IDENT) return NULL;
    for (macro_t *m = macros; m; m = m->next) if (!strcmp(m->name, t->str)) return m->deleted ? NULL : m;
    return NULL;
}
static macro_t *add_macro(const char *name, bool objlike, token_t *body)
{
    macro_t *m = xcalloc(1, sizeof *m);
    m->next = macros; m->name = xstrdup(name); m->is_objlike = objlike; m->body = body;
    macros = m;
    return m;
}

/* ---- #if expression evaluation ---- */
static token_t *read_const_expr_tokens(token_t **rest, token_t *t)
{
    t = copy_line(rest, t);
    token_t head = {0}, *cur = &head;
    while (t->kind != TK_EOF) {
        if (equal(t, "defined")) {
            token_t *start = t;
            t = t->next;
            bool paren = equal(t, "(");
            if (paren) t = t->next;
            if (t->kind != TK_IDENT) error_at(start, "macro name must be an identifier");
            token_t *name = t;
            t = t->next;
            if (paren) { if (!equal(t, ")")) error_at(t, "expected ')'"); t = t->next; }
            token_t *n = copy_token(name);
            n->kind = TK_NUM; n->val = find_macro(name) ? 1 : 0; n->str = NULL; n->len = 10;
            cur = cur->next = n;
            continue;
        }
        cur = cur->next = t;
        t = t->next;
    }
    cur->next = t;
    return head.next;
}
static token_t *expand_all(token_t *t);

/* tiny recursive evaluator over a token list */
typedef struct { token_t *t; } ev_t;
static int64_t ev_cond(ev_t *e);
static int64_t ev_primary(ev_t *e)
{
    token_t *t = e->t;
    if (equal(t, "(")) { e->t = t->next; int64_t v = ev_cond(e); if (!equal(e->t, ")")) error_at(e->t, "expected ')'"); e->t = e->t->next; return v; }
    if (t->kind == TK_NUM || t->kind == TK_CHAR) { e->t = t->next; return t->val; }
    if (t->kind == TK_IDENT) { e->t = t->next; return 0; }
    if (equal(t, "-")) { e->t = t->next; return -ev_primary(e); }
    if (equal(t, "+")) { e->t = t->next; return ev_primary(e); }
    if (equal(t, "!")) { e->t = t->next; return !ev_primary(e); }
    if (equal(t, "~")) { e->t = t->next; return ~ev_primary(e); }
    error_at(t, "bad expression in #if");
}
static int prec_of(token_t *t)
{
    if (t->kind != TK_PUNCT) return -1;
    const char *s = t->str;
    if (!strcmp(s, "*") || !strcmp(s, "/") || !strcmp(s, "%")) return 10;
    if (!strcmp(s, "+") || !strcmp(s, "-")) return 9;
    if (!strcmp(s, "<<") || !strcmp(s, ">>")) return 8;
    if (!strcmp(s, "<") || !strcmp(s, ">") || !strcmp(s, "<=") || !strcmp(s, ">=")) return 7;
    if (!strcmp(s, "==") || !strcmp(s, "!=")) return 6;
    if (!strcmp(s, "&")) return 5;
    if (!strcmp(s, "^")) return 4;
    if (!strcmp(s, "|")) return 3;
    if (!strcmp(s, "&&")) return 2;
    if (!strcmp(s, "||")) return 1;
    return -1;
}
static int64_t ev_bin(ev_t *e, int minp)
{
    int64_t l = ev_primary(e);
    for (;;) {
        token_t *op = e->t;
        int p = prec_of(op);
        if (p < minp) break;
        e->t = op->next;
        int64_t r = ev_bin(e, p + 1);
        const char *s = op->str;
        if (!strcmp(s, "*")) l *= r; else if (!strcmp(s, "/")) l = r ? l / r : 0; else if (!strcmp(s, "%")) l = r ? l % r : 0;
        else if (!strcmp(s, "+")) l += r; else if (!strcmp(s, "-")) l -= r;
        else if (!strcmp(s, "<<")) l <<= r; else if (!strcmp(s, ">>")) l >>= r;
        else if (!strcmp(s, "<")) l = l < r; else if (!strcmp(s, ">")) l = l > r;
        else if (!strcmp(s, "<=")) l = l <= r; else if (!strcmp(s, ">=")) l = l >= r;
        else if (!strcmp(s, "==")) l = l == r; else if (!strcmp(s, "!=")) l = l != r;
        else if (!strcmp(s, "&")) l &= r; else if (!strcmp(s, "^")) l ^= r; else if (!strcmp(s, "|")) l |= r;
        else if (!strcmp(s, "&&")) l = l && r; else if (!strcmp(s, "||")) l = l || r;
    }
    return l;
}
static int64_t ev_cond(ev_t *e)
{
    int64_t c = ev_bin(e, 1);
    if (equal(e->t, "?")) {
        e->t = e->t->next;
        int64_t a = ev_cond(e);
        if (!equal(e->t, ":")) error_at(e->t, "expected ':'");
        e->t = e->t->next;
        int64_t b = ev_cond(e);
        return c ? a : b;
    }
    return c;
}
static int64_t eval_pp_const(token_t **rest, token_t *t)
{
    token_t *start = t;
    token_t *e = read_const_expr_tokens(rest, t->next);
    e = expand_all(e);
    if (e->kind == TK_EOF) error_at(start, "no expression in #if");
    ev_t ev = { e };
    int64_t v = ev_cond(&ev);
    if (ev.t->kind != TK_EOF) error_at(ev.t, "extra token in #if expression");
    return v;
}

static cond_incl_t *push_cond(token_t *t, bool included)
{
    cond_incl_t *c = xcalloc(1, sizeof *c);
    c->next = cond_incl; c->ctx = IN_THEN; c->tok = t; c->included = included;
    cond_incl = c;
    return c;
}
static token_t *skip_cond_incl2(token_t *t)
{
    while (t->kind != TK_EOF) {
        if (is_hash(t) && (equal(t->next, "if") || equal(t->next, "ifdef") || equal(t->next, "ifndef"))) { t = skip_cond_incl2(t->next->next); continue; }
        if (is_hash(t) && equal(t->next, "endif")) return t->next->next;
        t = t->next;
    }
    return t;
}
static token_t *skip_cond_incl(token_t *t)
{
    while (t->kind != TK_EOF) {
        if (is_hash(t) && (equal(t->next, "if") || equal(t->next, "ifdef") || equal(t->next, "ifndef"))) { t = skip_cond_incl2(t->next->next); continue; }
        if (is_hash(t) && (equal(t->next, "elif") || equal(t->next, "else") || equal(t->next, "endif"))) break;
        t = t->next;
    }
    return t;
}

/* ---- macro machinery ---- */
static char *join_tokens(token_t *tok, token_t *end)
{
    buf_t b = {0};
    for (token_t *t = tok; t != end && t->kind != TK_EOF; t = t->next) {
        if (t != tok && t->spc) buf_put8(&b, ' ');
        const char *s = t->str;
        char tmp[32];
        if (t->kind == TK_NUM && !s) { snprintf(tmp, sizeof tmp, "%lld", (long long)t->val); s = tmp; }
        if (t->kind == TK_STR) {
            buf_put8(&b, '"');
            for (int i = 0; i < t->len - 1; i++) { if (t->str[i] == '"' || t->str[i] == '\\') buf_put8(&b, '\\'); buf_put8(&b, t->str[i]); }
            buf_put8(&b, '"');
        } else if (t->kind == TK_CHAR) { snprintf(tmp, sizeof tmp, "'%c'", (char)t->val); buf_put(&b, tmp, strlen(tmp)); }
        else buf_put(&b, s, strlen(s));
    }
    buf_put8(&b, 0);
    return (char *)b.p;
}
static token_t *new_str_token(const char *s, token_t *tmpl)
{
    token_t *t = copy_token(tmpl);
    t->kind = TK_STR; t->str = xstrdup(s); t->len = strlen(s) + 1;
    return t;
}
static token_t *stringize(token_t *hash, token_t *arg)
{
    return new_str_token(join_tokens(arg, NULL), hash);
}
static token_t *paste(token_t *lhs, token_t *rhs)
{
    char *b = xsprintf("%s%s", lhs->kind == TK_NUM && !lhs->str ? xsprintf("%lld", (long long)lhs->val) : lhs->str,
                       rhs->kind == TK_NUM && !rhs->str ? xsprintf("%lld", (long long)rhs->val) : rhs->str);
    token_t *t = tokenize_buf(lhs->file, b);
    if (t->next->kind != TK_EOF) error_at(lhs, "pasting forms '%s', an invalid token", b);
    t->bol = lhs->bol; t->spc = lhs->spc; t->line = lhs->line;
    return t;
}

static bool is_ident_tok(token_t *t) { return t->kind == TK_IDENT; }

static macro_arg_t *read_macro_arg_one(token_t **rest, token_t *t, bool read_rest)
{
    token_t head = {0}, *cur = &head;
    int level = 0;
    for (;;) {
        if (level == 0 && equal(t, ")")) break;
        if (level == 0 && !read_rest && equal(t, ",")) break;
        if (t->kind == TK_EOF) error_at(t, "premature end of input in macro arguments");
        if (equal(t, "(")) level++;
        else if (equal(t, ")")) level--;
        cur = cur->next = copy_token(t);
        t = t->next;
    }
    cur->next = new_eof(t);
    macro_arg_t *arg = xcalloc(1, sizeof *arg);
    arg->tok = head.next;
    *rest = t;
    return arg;
}
static macro_arg_t *read_macro_args(token_t **rest, token_t *tok, macro_param_t *params, char *va_name)
{
    token_t *start = tok;
    tok = tok->next->next;
    macro_arg_t head = {0}, *cur = &head;
    macro_param_t *pp = params;
    for (; pp; pp = pp->next) {
        if (cur != &head) { if (!equal(tok, ",")) error_at(tok, "too few arguments"); tok = tok->next; }
        cur = cur->next = read_macro_arg_one(&tok, tok, false);
        cur->name = pp->name;
    }
    if (va_name) {
        macro_arg_t *arg;
        if (equal(tok, ")")) { arg = xcalloc(1, sizeof *arg); arg->tok = new_eof(tok); }
        else {
            if (pp != params) { if (!equal(tok, ",")) error_at(tok, "too few arguments"); tok = tok->next; }
            arg = read_macro_arg_one(&tok, tok, true);
        }
        arg->name = va_name; arg->is_va = true;
        cur = cur->next = arg;
    } else if (pp == NULL && !equal(tok, ")")) error_at(start, "too many arguments");
    if (!equal(tok, ")")) error_at(tok, "expected ')'");
    *rest = tok;
    return head.next;
}
static macro_arg_t *find_arg(macro_arg_t *args, token_t *tok)
{
    for (macro_arg_t *a = args; a; a = a->next) if (tok->kind == TK_IDENT && !strcmp(tok->str, a->name)) return a;
    return NULL;
}
static token_t *preprocess2(token_t *tok);

static token_t *subst(token_t *tok, macro_arg_t *args)
{
    token_t head = {0}, *cur = &head;
    while (tok->kind != TK_EOF) {
        if (equal(tok, "#")) {
            macro_arg_t *arg = find_arg(args, tok->next);
            if (!arg) error_at(tok->next, "'#' is not followed by a macro parameter");
            cur = cur->next = stringize(tok, arg->tok);
            tok = tok->next->next;
            continue;
        }
        if (equal(tok, "##")) {
            if (cur == &head) error_at(tok, "'##' cannot appear at start of macro expansion");
            if (tok->next->kind == TK_EOF) error_at(tok, "'##' cannot appear at end of macro expansion");
            macro_arg_t *arg = find_arg(args, tok->next);
            if (arg) {
                if (arg->tok->kind != TK_EOF) {
                    *cur = *paste(cur, arg->tok);
                    for (token_t *t = arg->tok->next; t->kind != TK_EOF; t = t->next) cur = cur->next = copy_token(t);
                }
                tok = tok->next->next;
                continue;
            }
            *cur = *paste(cur, tok->next);
            tok = tok->next->next;
            continue;
        }
        macro_arg_t *arg = find_arg(args, tok);
        if (arg && equal(tok->next, "##")) {
            token_t *rhs = tok->next->next;
            if (arg->tok->kind == TK_EOF) {
                macro_arg_t *arg2 = find_arg(args, rhs);
                if (arg2) { for (token_t *t = arg2->tok; t->kind != TK_EOF; t = t->next) cur = cur->next = copy_token(t); }
                else cur = cur->next = copy_token(rhs);
                tok = rhs->next;
                continue;
            }
            for (token_t *t = arg->tok; t->kind != TK_EOF; t = t->next) cur = cur->next = copy_token(t);
            tok = tok->next;
            continue;
        }
        if (arg) {
            token_t *t = preprocess2(arg->tok);       /* fully expand the argument */
            t->bol = tok->bol; t->spc = tok->spc;
            for (; t->kind != TK_EOF; t = t->next) cur = cur->next = copy_token(t);
            tok = tok->next;
            continue;
        }
        cur = cur->next = copy_token(tok);
        tok = tok->next;
    }
    cur->next = tok;
    return head.next;
}

static bool expand_macro(token_t **rest, token_t *tok)
{
    if (tok->kind != TK_IDENT) return false;
    if (hs_contains(tok->hs, tok->str)) return false;
    macro_t *m = find_macro(tok);
    if (!m) return false;
    if (m->handler) { *rest = m->handler(tok); (*rest)->next = tok->next; return true; }
    if (m->is_objlike) {
        hideset_t *hs = hs_union(tok->hs, hs_new(m->name, NULL));
        token_t *body = add_hideset(m->body, hs);
        for (token_t *t = body; t->kind != TK_EOF; t = t->next) t->line = tok->line;
        *rest = append(body, tok->next);
        (*rest)->bol = tok->bol; (*rest)->spc = tok->spc;
        return true;
    }
    if (!equal(tok->next, "(")) return false;
    token_t *macro_token = tok;
    macro_arg_t *args = read_macro_args(&tok, tok, m->params, m->va_name);
    token_t *rparen = tok;
    hideset_t *hs = hs_intersection(macro_token->hs, rparen->hs);
    hs = hs_union(hs, hs_new(m->name, NULL));
    token_t *body = subst(m->body, args);
    body = add_hideset(body, hs);
    for (token_t *t = body; t->kind != TK_EOF; t = t->next) t->line = macro_token->line;
    *rest = append(body, rparen->next);
    (*rest)->bol = macro_token->bol; (*rest)->spc = macro_token->spc;
    return true;
}

/* expand macros in a standalone list (no directives) */
static token_t *expand_all(token_t *tok)
{
    token_t head = {0}, *cur = &head;
    while (tok->kind != TK_EOF) {
        if (expand_macro(&tok, tok)) continue;
        cur = cur->next = tok;
        tok = tok->next;
    }
    cur->next = tok;
    return head.next;
}
static token_t *preprocess2(token_t *tok) { return expand_all(tok); }

static macro_t *add_builtin(const char *name, macro_handler_t h) { macro_t *m = add_macro(name, true, NULL); m->handler = h; return m; }
static token_t *file_macro(token_t *tmpl) { return new_str_token(tmpl->file, tmpl); }
static token_t *line_macro(token_t *tmpl)
{
    token_t *t = copy_token(tmpl);
    t->kind = TK_NUM; t->val = tmpl->line; t->str = NULL; t->len = 10;
    return t;
}

void cpp_define(const char *name, const char *val)
{
    token_t *t = tokenize_buf("<built-in>", val);
    add_macro(name, true, t);
}

static char *dir_of(const char *p)
{
    char *d = xstrdup(p);
    char *s = strrchr(d, '/');
    if (s) *s = 0; else strcpy(d, ".");
    return d;
}

static token_t *include_file(token_t *tok, const char *path, token_t *filetok)
{
    token_t *t = tokenize_file(path);
    if (!t) error_at(filetok, "cannot open include file '%s'", path);
    if (++include_depth > 64) error_at(filetok, "#include nested too deeply");
    return append(t, tok);
}

static token_t *preprocess_toplevel(token_t *tok)
{
    token_t head = {0}, *cur = &head;
    while (tok->kind != TK_EOF) {
        if (expand_macro(&tok, tok)) continue;
        if (!is_hash(tok)) {
            if (tok->kind == TK_IDENT && !strcmp(tok->str, "__VA_OPT__")) error_at(tok, "__VA_OPT__ is not supported");
            cur = cur->next = tok;
            tok = tok->next;
            continue;
        }
        token_t *start = tok;
        tok = tok->next;
        if (tok->kind == TK_EOF || tok->bol) continue;             /* null directive */
        if (equal(tok, "include")) {
            tok = tok->next;
            bool dquote = false;
            char *name;
            token_t *ft = tok;
            if (tok->kind == TK_STR) { name = xstrdup(tok->str); dquote = true; tok = skip_line(tok->next); }
            else if (equal(tok, "<")) {
                token_t *e = tok->next;
                while (!equal(e, ">")) { if (e->bol || e->kind == TK_EOF) error_at(tok, "expected '>'"); e = e->next; }
                name = join_tokens(tok->next, e);
                tok = skip_line(e->next);
            } else {
                token_t *l = copy_line(&tok, tok);
                l = expand_all(l);
                if (l->kind == TK_STR) { name = xstrdup(l->str); dquote = true; }
                else error_at(ft, "expected a filename");
            }
            char *found = NULL;
            if (name[0] == '/') found = name;
            else {
                if (dquote) {
                    char *p = xsprintf("%s/%s", dir_of(start->file), name);
                    FILE *f = fopen(p, "r");
                    if (f) { fclose(f); found = p; }
                }
                for (int i = 0; i < ninc && !found; i++) {
                    char *p = xsprintf("%s/%s", inc_dirs[i], name);
                    FILE *f = fopen(p, "r");
                    if (f) { fclose(f); found = p; }
                }
            }
            if (!found) error_at(ft, "'%s': no such include file", name);
            tok = include_file(tok, found, ft);
            continue;
        }
        if (equal(tok, "define")) {
            tok = tok->next;
            if (tok->kind != TK_IDENT) error_at(tok, "macro name must be an identifier");
            char *name = xstrdup(tok->str);
            tok = tok->next;
            if (!tok->spc && equal(tok, "(")) {
                tok = tok->next;
                macro_param_t head2 = {0}, *pc = &head2;
                char *va = NULL;
                while (!equal(tok, ")")) {
                    if (pc != &head2 || va) { if (!equal(tok, ",")) error_at(tok, "expected ','"); tok = tok->next; }
                    if (equal(tok, "...")) { va = xstrdup("__VA_ARGS__"); tok = tok->next; break; }
                    if (tok->kind != TK_IDENT) error_at(tok, "expected an identifier");
                    if (equal(tok->next, "...")) { va = xstrdup(tok->str); tok = tok->next->next; break; }
                    macro_param_t *p = xcalloc(1, sizeof *p);
                    p->name = xstrdup(tok->str);
                    pc = pc->next = p;
                    tok = tok->next;
                }
                if (!equal(tok, ")")) error_at(tok, "expected ')'");
                tok = tok->next;
                token_t *body = copy_line(&tok, tok);
                macro_t *m = add_macro(name, false, body);
                m->params = head2.next; m->va_name = va;
            } else {
                token_t *body = copy_line(&tok, tok);
                add_macro(name, true, body);
            }
            continue;
        }
        if (equal(tok, "undef")) {
            tok = tok->next;
            if (tok->kind != TK_IDENT) error_at(tok, "macro name must be an identifier");
            macro_t *m = add_macro(tok->str, true, NULL);
            m->deleted = true;
            tok = skip_line(tok->next);
            continue;
        }
        if (equal(tok, "if")) {
            int64_t v = eval_pp_const(&tok, tok);
            push_cond(start, v != 0);
            if (!v) tok = skip_cond_incl(tok);
            continue;
        }
        if (equal(tok, "ifdef") || equal(tok, "ifndef")) {
            bool defined = find_macro(tok->next) != NULL;
            bool want = equal(tok, "ifdef");
            push_cond(start, defined == want);
            tok = skip_line(tok->next->next);
            if (defined != want) tok = skip_cond_incl(tok);
            continue;
        }
        if (equal(tok, "elif")) {
            if (!cond_incl || cond_incl->ctx == IN_ELSE) error_at(start, "stray #elif");
            cond_incl->ctx = IN_ELIF;
            if (!cond_incl->included && eval_pp_const(&tok, tok)) cond_incl->included = true;
            else tok = skip_cond_incl(tok);
            continue;
        }
        if (equal(tok, "else")) {
            if (!cond_incl || cond_incl->ctx == IN_ELSE) error_at(start, "stray #else");
            cond_incl->ctx = IN_ELSE;
            tok = skip_line(tok->next);
            if (cond_incl->included) tok = skip_cond_incl(tok);
            continue;
        }
        if (equal(tok, "endif")) {
            if (!cond_incl) error_at(start, "stray #endif");
            cond_incl = cond_incl->next;
            tok = skip_line(tok->next);
            continue;
        }
        if (equal(tok, "error")) {
            token_t *l = copy_line(&tok, tok->next);
            error_at(start, "#error %s", join_tokens(l, NULL));
        }
        if (equal(tok, "warning")) {
            token_t *l = copy_line(&tok, tok->next);
            warn_at(start, "#warning %s", join_tokens(l, NULL));
            continue;
        }
        if (equal(tok, "pragma") || equal(tok, "line") || equal(tok, "ident")) { copy_line(&tok, tok->next); continue; }
        error_at(tok, "invalid preprocessor directive '%s'", tok->str ? tok->str : "?");
    }
    cur->next = tok;
    if (cond_incl) error_at(cond_incl->tok, "unterminated conditional directive");
    return head.next;
}

token_t *preprocess(token_t *tok)
{
    /* mark spc/bol of first token; join adjacent string literals later in the parser */
    return preprocess_toplevel(tok);
}

void cpp_init(void)
{
    add_builtin("__FILE__", file_macro);
    add_builtin("__LINE__", line_macro);
    cpp_define("__YSD9000__", "1");
    cpp_define("__YSD9000_POC__", "1");
    cpp_define("__STDC__", "1");
    cpp_define("__STDC_HOSTED__", "0");
    cpp_define("__SIZEOF_INT__", "2");
    cpp_define("__SIZEOF_LONG__", "4");
    cpp_define("__SIZEOF_POINTER__", "2");
    cpp_define("__CHAR_BIT__", "8");
}
