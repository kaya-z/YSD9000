/* ============================================================
 * YSD9000_poc  src/forth/forth.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-12-25  The body of a definition is kept as a list and optimised at `;`: short words are expanded in place, constants folded, and
 *                      frequent sequences replaced by one combined word (-O0, -O1, -O2).  `headers` respects -nohead.
 * ============================================================ */
/* ysd-forth : Forth cross compiler for YSD9000_poc (Forth source -> assembly, direct-threaded code).
 *
 * "Force compiler" of the specification is interpreted as the Forth compiler.
 *
 * Model
 *   - Source is read word by word.  Outside definitions the HOST interpreter runs (numbers, constants,
 *     arithmetic on host stack, [IF]...[THEN], INCLUDE, definers).  Inside `: ... ;` words compile into
 *     thread cells (`.word xt`).
 *   - A colon definition is  [header] / label: call __docol / .word xt xt xt ... .word w_exit
 *     (code field = machine code, so NEXT is a single `jmp [ip]+`).
 *   - Primitives are written in Forth source with CODE ... END-CODE; the body is raw assembly
 *     (inline assembler), see forth/prims.fs.  The same engine therefore mixes Forth, assembly, and
 *     (through the linker) C objects.
 *   - Output is assembly text for ysd-as (or an object file with -c).
 *
 * Optimisation (the source stays plain Forth; docs/TOOLCHAIN.md)
 *   -O0  every word of the source is one cell
 *   -O1  constants are folded, and sequences such as `n +`, `var @`, `n = if` become one combined word.  The combined words are CODE words whose name starts
 *        with "(~" (forth/prims.fs); a sequence is only replaced when the program defines its combined word.
 *   -O2  (default) also: a call of a short colon definition without control flow is replaced by its body
 *
 * Run-time words that the compiler itself emits references to (must be defined by the program, normally
 * in forth/core.fs):  lit  branch  0branch  (do)  (?do)  (loop)  (+loop)  unloop  exit  (s")  (.")  (of)
 */
#include "../common/util.h"
#include <stdbool.h>
#include <ctype.h>
#include <strings.h>
#include <unistd.h>
#include <libgen.h>

/* ------------------------------------------------------------------ data */
typedef struct hv { long v; char *sym; } hv_t;       /* host stack value: number or symbol+number */
enum { FW_COLON, FW_CODE, FW_CONST, FW_VAR, FW_CREATE, FW_EXTERN };
typedef struct fw {
    char *name, *label;
    int kind;
    hv_t val;
    bool immediate;
    bool defined;
    struct node *body; int nbody;         /* colon word that may be expanded in place: its body (before the combining), without the exit */
    struct fw *next;
} fw_t;

#define HASH 2048
static fw_t *tab[HASH];
static FILE *out;
static const char **incdirs; static int ninc;
static bool opt_nohead;
static int opt_level = 2;
static bool want_headers = true, export_all = true, opt_debug_names;
static fw_t *pending_fl;                  /* word whose header flag byte (immediate bit) is still to be fixed */
static char *last_header_label;           /* label of the most recent header (dictionary chain) */
static char *chain_sym = "forth_latest";

static unsigned hash(const char *s) { unsigned h = 5381; for (; *s; s++) h = h * 33 + tolower((unsigned char)*s); return h % HASH; }
static fw_t *find(const char *n)
{
    for (fw_t *w = tab[hash(n)]; w; w = w->next) if (!strcasecmp(w->name, n)) return w;
    return NULL;
}

/* ---------------------------------------------------------------- source */
typedef struct src { char *text; char *p; const char *file; int line; struct src *up; } src_t;
static src_t *cur;
static int nerr;
static int base_ = 10;

static void ferr(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "%s:%d: error: ", cur ? cur->file : "?", cur ? cur->line : 0);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    if (++nerr > 20) exit(1);
}

static void push_file(const char *path)
{
    char *t = read_file(path, NULL);
    char *full = NULL;
    if (!t) for (int i = 0; i < ninc && !t; i++) { full = xsprintf("%s/%s", incdirs[i], path); t = read_file(full, NULL); }
    if (!t) { ferr("cannot open '%s'", path); return; }
    src_t *s = xcalloc(1, sizeof *s);
    s->text = t; s->p = t; s->file = xstrdup(full ? full : path); s->line = 1; s->up = cur;
    cur = s;
}

/* next whitespace delimited token; NULL at end of everything */
static char tokbuf[4096];
static char *next_token(void)
{
    for (;;) {
        if (!cur) return NULL;
        char *p = cur->p;
        while (*p && isspace((unsigned char)*p)) { if (*p == '\n') cur->line++; p++; }
        if (!*p) { src_t *u = cur->up; cur = u; if (cur && 0) {} continue; }
        char *s = p;
        while (*p && !isspace((unsigned char)*p)) p++;
        size_t n = p - s;
        if (n >= sizeof tokbuf) n = sizeof tokbuf - 1;
        memcpy(tokbuf, s, n); tokbuf[n] = 0;
        cur->p = p;
        return tokbuf;
    }
}
/* parse up to delimiter `d` (consumes one leading space) */
static char *parse_until(char d)
{
    if (!cur) return xstrdup("");
    char *p = cur->p;
    if (*p == ' ' || *p == '\t') p++;
    char *s = p;
    while (*p && *p != d) { if (*p == '\n') cur->line++; p++; }
    char *r = xstrndup(s, p - s);
    cur->p = *p ? p + 1 : p;
    return r;
}
static char *rest_of_line(void)
{
    if (!cur) return xstrdup("");
    char *p = cur->p;
    char *s = p;
    while (*p && *p != '\n') p++;
    char *r = xstrndup(s, p - s);
    cur->p = p;
    return r;
}

/* ---------------------------------------------------------------- output */
static void emit(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(out, fmt, ap);
    va_end(ap);
}

static char *mangle(const char *n)
{
    buf_t b = {0};
    buf_put(&b, "w_", 2);
    for (; *n; n++) {
        unsigned char c = *n;
        const char *r = NULL;
        switch (c) {
        case '@': r = "_at"; break; case '!': r = "_st"; break; case '+': r = "_pl"; break; case '-': r = "_mi"; break;
        case '*': r = "_ml"; break; case '/': r = "_dv"; break; case '<': r = "_lt"; break; case '>': r = "_gt"; break;
        case '=': r = "_eq"; break; case '?': r = "_q"; break; case '.': r = "_dt"; break; case ',': r = "_cm"; break;
        case '\'': r = "_tk"; break; case '"': r = "_dq"; break; case '(': r = "_lp"; break; case ')': r = "_rp"; break;
        case '[': r = "_lb"; break; case ']': r = "_rb"; break; case ';': r = "_sc"; break; case ':': r = "_cl"; break;
        case '#': r = "_nm"; break; case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7':
        case '8': case '9': r = NULL; break;
        }
        if (r) buf_put(&b, r, strlen(r));
        else if (isalnum(c) || c == '_') buf_put8(&b, tolower(c));
        else { char t[8]; snprintf(t, sizeof t, "_%02x", c); buf_put(&b, t, 3); }
    }
    buf_put8(&b, 0);
    return (char *)b.p;
}
static char *constname(const char *n) { char *m = mangle(n); m[0] = 'k'; return m; }

static void flush_flag(void)
{
    if (!pending_fl) return;
    emit("\t.equ %s_fl, %d\n", pending_fl->label, pending_fl->immediate ? 0x40 : 0);
    pending_fl = NULL;
}

static fw_t *define(const char *name, int kind)
{
    fw_t *w = find(name);
    if (w && w->defined && !(w->kind == FW_EXTERN)) { /* redefinition: allowed (new label) */
        static int redef;
        w = xcalloc(1, sizeof *w);
        w->name = xstrdup(name);
        w->label = xsprintf("%s_r%d", mangle(name), ++redef);
        unsigned h = hash(name);
        w->next = tab[h]; tab[h] = w;
    } else if (!w) {
        w = xcalloc(1, sizeof *w);
        w->name = xstrdup(name);
        w->label = mangle(name);
        unsigned h = hash(name);
        w->next = tab[h]; tab[h] = w;
    }
    w->kind = kind; w->defined = true;
    return w;
}

/* ---------------------------------------------------------- host stack */
#define HSTK 128
static hv_t hs[HSTK];
static int hsp;
static void hpush(long v, char *sym) { if (hsp >= HSTK) { ferr("host stack overflow"); return; } hs[hsp].v = v; hs[hsp].sym = sym; hsp++; }
static hv_t hpop(void) { if (hsp <= 0) { ferr("host stack underflow"); hv_t z = {0, NULL}; return z; } return hs[--hsp]; }
static long hpopn(void) { hv_t v = hpop(); if (v.sym) ferr("symbolic value used as a number"); return v.v; }

static char *hv_text(hv_t v)
{
    if (!v.sym) return xsprintf("%ld", v.v);
    if (v.v) return xsprintf("%s%+ld", v.sym, v.v);
    return xstrdup(v.sym);
}

/* ----------------------------------------------------------- number parse */
static bool parse_number(const char *s, long *out_)
{
    int neg = 0, b = base_;
    const char *p = s;
    if (*p == '-') { neg = 1; p++; }
    if (p[0] == '$') { b = 16; p++; }
    else if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { b = 16; p += 2; }
    else if (p[0] == '%') { b = 2; p++; }
    else if (p[0] == '#') { b = 10; p++; }
    if (p[0] == '\'' && p[1] && p[2] == '\'' && !p[3]) { *out_ = (unsigned char)p[1]; return true; }
    if (!*p) return false;
    long v = 0;
    for (; *p; p++) {
        int d;
        if (isdigit((unsigned char)*p)) d = *p - '0';
        else if (isalpha((unsigned char)*p)) d = tolower((unsigned char)*p) - 'a' + 10;
        else return false;
        if (d >= b) return false;
        v = v * b + d;
    }
    *out_ = neg ? -v : v;
    return true;
}

/* ----------------------------------------------------------- compile state */
enum { CF_IF, CF_ELSE, CF_BEGIN, CF_WHILE, CF_DO, CF_CASE, CF_OF };
typedef struct { int kind; int l1, l2; } cf_t;
#define CFSTK 64
static cf_t cfs[CFSTK];
static int cfp;
static int lab_counter;
static int newlab(void) { return ++lab_counter; }
static void cfpush(int k, int a, int b) { if (cfp >= CFSTK) { ferr("control structure nesting too deep"); return; } cfs[cfp].kind = k; cfs[cfp].l1 = a; cfs[cfp].l2 = b; cfp++; }
static cf_t cfpop(int expect)
{
    cf_t z = {-1, 0, 0};
    if (cfp <= 0) { ferr("control structure mismatch (stack empty)"); return z; }
    cf_t c = cfs[--cfp];
    if (expect >= 0 && c.kind != expect) ferr("control structure mismatch");
    return c;
}

static bool compiling;
static fw_t *current_def;
static int cell_count;            /* cells on the current .word line */
static bool in_if_skip;           /* [IF] skipping */

/* The body of the definition that is being compiled.  It is written at `;`, after optimise(). */
enum { N_OP, N_LABEL, N_RAW };
typedef struct node {
    int kind;
    fw_t *w;                      /* N_OP: the word */
    int nopnd;                    /* its operand cells: */
    hv_t val;                     /*   the first one of a word with a literal */
    char *opnd[2];                /*   all of them as text */
    int label;                    /* N_LABEL */
    char *raw;                    /* N_RAW: assembler text (strings) */
} node_t;
static node_t *body; static int nbody, abody;
static node_t *add_node(int kind)
{
    if (nbody == abody) { abody = abody ? abody * 2 : 256; body = xrealloc(body, sizeof *body * abody); }
    memset(&body[nbody], 0, sizeof *body);
    body[nbody].kind = kind;
    return &body[nbody++];
}
static void raw(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char *t;
    int n = vasprintf(&t, fmt, ap);
    (void)n;
    va_end(ap);
    add_node(N_RAW)->raw = t;
}
static void op(fw_t *w) { add_node(N_OP)->w = w; }

/* an operand of the last word */
static void cell(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char *t;
    int n = vasprintf(&t, fmt, ap);
    (void)n;
    va_end(ap);
    if (nbody && body[nbody - 1].kind == N_OP && body[nbody - 1].nopnd < 2) body[nbody - 1].opnd[body[nbody - 1].nopnd++] = t;
    else ferr("internal error: operand without a word");
}
static fw_t *need(const char *name)
{
    fw_t *w = find(name);
    if (!w) {                                  /* forward reference: assume a code/colon word */
        w = xcalloc(1, sizeof *w);
        w->name = xstrdup(name); w->label = mangle(name); w->kind = FW_COLON; w->defined = false;
        unsigned h = hash(name);
        w->next = tab[h]; tab[h] = w;
    }
    return w;
}
static void ref(const char *name) { op(need(name)); }
static void emit_lit(hv_t v) { ref("lit"); cell("%s", hv_text(v)); body[nbody - 1].val = v; }
static void label_here(int l) { add_node(N_LABEL)->label = l; }

/* ---------------------------------------------------------------- optimiser */
static bool is(const node_t *n, const char *name) { return n->kind == N_OP && n->w->kind == FW_CODE && !strcasecmp(n->w->name, name); }
static hv_t norm(hv_t v) { if (!v.sym) { v.v &= 0xFFFF; if (v.v > 0x7FFF) v.v -= 0x10000; } return v; }

static bool to_lit_op(node_t *n, const char *name, hv_t v)           /* n := the word `name` with the literal v; false when the program does not have the word */
{
    fw_t *w = find(name);
    if (!w || !w->defined || w->kind != FW_CODE) return false;
    memset(n, 0, sizeof *n);
    n->w = w; n->val = norm(v); n->nopnd = 1; n->opnd[0] = hv_text(n->val);
    return true;
}
static bool fold1(const char *op1, long a, long *r)                    /* op1 applied to a constant */
{
    if (!strcasecmp(op1, "2*")) *r = a * 2;
    else if (!strcasecmp(op1, "1+")) *r = a + 1;
    else if (!strcasecmp(op1, "1-")) *r = a - 1;
    else if (!strcasecmp(op1, "2+")) *r = a + 2;
    else if (!strcasecmp(op1, "2-")) *r = a - 2;
    else if (!strcasecmp(op1, "negate")) *r = -a;
    else if (!strcasecmp(op1, "invert")) *r = ~a;
    else return false;
    return true;
}
/* o[0..*n) is a straight piece of code: replace its last two nodes by something better; true when it did */
static bool reduce(node_t *o, int *n)
{
    if (*n < 1) return false;
    node_t *b = &o[*n - 1];
    if (is(b, "(~+)") && !b->val.sym && b->val.v == 0) { --*n; return true; }                      /* 0 + */
    if (*n < 2) return false;
    node_t *a = &o[*n - 2];
    hv_t v = a->val;
    if (is(a, "lit")) {
        long r;
        if (is(b, "+") && to_lit_op(a, "(~+)", v)) { --*n; return true; }
        if (is(b, "-") && !v.sym) { v.v = -v.v; if (to_lit_op(a, "(~+)", v)) { --*n; return true; } }
        if (is(b, "(~+)") && !(v.sym && b->val.sym)) { hv_t s = { v.v + b->val.v, v.sym ? v.sym : b->val.sym }; to_lit_op(a, "lit", s); --*n; return true; }
        if (!v.sym && b->kind == N_OP && b->w->kind == FW_CODE && fold1(b->w->name, v.v, &r)) { v.v = r; to_lit_op(a, "lit", v); --*n; return true; }
        if (is(b, "=") && !v.sym && v.v == 0) { fw_t *z = find("0="); if (z && z->kind == FW_CODE) { memset(a, 0, sizeof *a); a->w = z; --*n; return true; } }
        static const char *const lits[][2] = { { "@", "(~v@)" }, { "!", "(~v!)" }, { "and", "(~and)" }, { "or", "(~or)" }, { "=", "(~=)" } };
        for (int i = 0; i < 5; i++) if (is(b, lits[i][0]) && to_lit_op(a, lits[i][1], v)) { --*n; return true; }
    }
    if (is(a, "(~+)")) {
        if (is(b, "(~+)") && !(v.sym && b->val.sym)) { hv_t s = { v.v + b->val.v, v.sym ? v.sym : b->val.sym }; to_lit_op(a, "(~+)", s); --*n; return true; }
        if (is(b, "@") && to_lit_op(a, "(~+@)", v)) { --*n; return true; }
        if (is(b, "c@") && to_lit_op(a, "(~+c@)", v)) { --*n; return true; }
        if (is(b, "!") && to_lit_op(a, "(~+!)", v)) { --*n; return true; }
    }
    static const char *const two[][3] = { { "0=", "0branch", "(~0=if)" }, { "=", "0branch", "(~=if)" }, { "(~=)", "0branch", "(~n=if)" }, { "(~and)", "0branch", "(~andif)" }, { "2*", "+", "(~2*+)" } };
    for (int i = 0; i < 5; i++) if (is(a, two[i][0]) && is(b, two[i][1])) {
        fw_t *w = find(two[i][2]);
        if (!w || !w->defined) continue;
        node_t x = *a;                                          /* the operands of a, then those of b */
        x.w = w;
        for (int k = 0; k < b->nopnd; k++) x.opnd[x.nopnd++] = b->opnd[k];
        *a = x; --*n;
        return true;
    }
    return false;
}
/* nodes in[0..n) -> out (at most n nodes); returns their number */
static int optimise(const node_t *in, int n, node_t *o)
{
    int m = 0, start = 0;                                       /* start: after the last label (a branch may come in there) */
    for (int i = 0; i < n; i++) {
        o[m++] = in[i];
        if (in[i].kind != N_OP) { start = m; continue; }
        if (opt_level < 1) continue;
        for (;;) { int k = m - start; if (!reduce(o + start, &k)) break; m = start + k; }
    }
    return m;
}
/* a call of the word w: its body when that is known to be short */
static void call_word(fw_t *w)
{
    if (opt_level >= 2 && w->kind == FW_COLON && w->defined && w->body) { for (int i = 0; i < w->nbody; i++) *add_node(N_OP) = w->body[i]; return; }
    op(w);
}
#define INLINE_CELLS 3                    /* a word whose optimised body has at most so many cells is expanded in place */
static void remember_body(fw_t *w)
{
    static const char *const no[] = { "exit", "branch", "0branch", "(do)", "(?do)", "(loop)", "(+loop)", "(of)", "(s\")", "unloop", "i", "j", ">r", "r>", "r@", "2>r", "2r>", "rp@", "rp!", NULL };
    w->body = NULL;
    for (int i = 0; i < nbody; i++) {
        if (body[i].kind != N_OP || body[i].w->kind != FW_CODE) return;
        for (int k = 0; no[k]; k++) if (is(&body[i], no[k])) return;
    }
    node_t *o = xcalloc(nbody + 1, sizeof *o);
    int m = optimise(body, nbody, o), cells = 0;
    for (int i = 0; i < m; i++) cells += 1 + o[i].nopnd;
    free(o);
    if (cells > INLINE_CELLS) return;
    w->body = xcalloc(nbody + 1, sizeof *w->body);
    if (nbody) memcpy(w->body, body, sizeof *body * nbody);
    w->nbody = nbody;
}
static void write_body(void)
{
    node_t *o = xcalloc(nbody + 1, sizeof *o);
    int m = optimise(body, nbody, o);
    for (int i = 0; i < m; i++) {
        if (o[i].kind == N_LABEL) emit(".Lf%d:\n", o[i].label);
        else if (o[i].kind == N_RAW) emit("%s", o[i].raw);
        else {
            emit("\t.word %s", o[i].w->label);
            for (int k = 0; k < o[i].nopnd; k++) emit(", %s", o[i].opnd[k]);
            emit("\n");
        }
    }
    free(o);
}

static void start_def(const char *name, int kind)
{
    fw_t *w = define(name, kind);
    current_def = w;
    emit("\n\t%s\n", kind == FW_COLON || kind == FW_CODE ? ".text" : ".text");
    emit("\t.align 2\n");
    if (want_headers) {
        size_t len = strlen(name);
        if (len > 31) { ferr("word name '%s' too long", name); len = 31; }
        flush_flag();
        emit("%s_h:\n", w->label);
        emit("\t.word %s\n", last_header_label ? last_header_label : "0");
        emit("\t.byte %d + %s_fl\n", 0x80 | (int)len, w->label);
        pending_fl = w;
        emit("\t.ascii \"");
        for (size_t i = 0; i < len; i++) { char c = name[i]; if (c == '"' || c == '\\') emit("\\"); emit("%c", c); }
        emit("\"\n\t.align 2\n");
        last_header_label = xsprintf("%s_h", w->label);
    }
    if (export_all) emit("\t.global %s\n", w->label);
    emit("%s:\n", w->label);
}

static void do_semicolon(void)
{
    if (!compiling) { ferr("';' outside a definition"); return; }
    if (cfp) { ferr("unterminated control structure in '%s'", current_def ? current_def->name : "?"); cfp = 0; }
    if (current_def) remember_body(current_def);
    ref("exit");
    write_body();
    compiling = false;
}

/* ----------------------------------------------------- [IF] conditionals */
static int skip_depth;
static void skip_conditional(bool stop_at_else)
{
    int depth = 1;
    for (;;) {
        char *t = next_token();
        if (!t) { ferr("unterminated [IF]"); return; }
        if (!strcasecmp(t, "[IF]")) depth++;
        else if (!strcasecmp(t, "[THEN]") || !strcasecmp(t, "[ENDIF]")) { if (--depth == 0) return; }
        else if (stop_at_else && !strcasecmp(t, "[ELSE]") && depth == 1) return;
    }
}

/* ------------------------------------------------------------- host words */
typedef void (*hostfn)(void);
static void h_add(void) { hv_t b = hpop(), a = hpop(); if (a.sym && b.sym) ferr("cannot add two symbols"); hv_t r = { a.v + b.v, a.sym ? a.sym : b.sym }; hs[hsp++] = r; }
static void h_sub(void) { hv_t b = hpop(), a = hpop(); if (b.sym) ferr("cannot subtract a symbol"); hv_t r = { a.v - b.v, a.sym }; hs[hsp++] = r; }
#define BINOP(fn, expr) static void fn(void) { long b = hpopn(), a = hpopn(); (void)a; (void)b; hpush(expr, NULL); }
BINOP(h_mul, a * b) BINOP(h_div, b ? a / b : 0) BINOP(h_mod, b ? a % b : 0) BINOP(h_and, a & b) BINOP(h_or, a | b) BINOP(h_xor, a ^ b)
BINOP(h_lsh, (long)((unsigned long)a << b)) BINOP(h_rsh, (long)((unsigned long)(a & 0xFFFF) >> b)) BINOP(h_eq, a == b ? -1 : 0)
BINOP(h_ne, a != b ? -1 : 0) BINOP(h_lt, a < b ? -1 : 0) BINOP(h_gt, a > b ? -1 : 0) BINOP(h_min, a < b ? a : b) BINOP(h_max, a > b ? a : b)
BINOP(h_ult, (unsigned)(a & 0xFFFF) < (unsigned)(b & 0xFFFF) ? -1 : 0)
static void h_neg(void) { hpush(-hpopn(), NULL); }
static void h_inv(void) { hpush(~hpopn(), NULL); }
static void h_inc(void) { hv_t a = hpop(); a.v++; hs[hsp++] = a; }
static void h_dec(void) { hv_t a = hpop(); a.v--; hs[hsp++] = a; }
static void h_2mul(void) { hpush(hpopn() * 2, NULL); }
static void h_2div(void) { hpush(hpopn() >> 1, NULL); }
static void h_abs(void) { long a = hpopn(); hpush(a < 0 ? -a : a, NULL); }
static void h_0eq(void) { hpush(hpopn() == 0 ? -1 : 0, NULL); }
static void h_dup(void) { hv_t a = hpop(); hs[hsp++] = a; hs[hsp++] = a; }
static void h_drop(void) { hpop(); }
static void h_swap(void) { hv_t b = hpop(), a = hpop(); hs[hsp++] = b; hs[hsp++] = a; }
static void h_over(void) { hv_t b = hpop(), a = hpop(); hs[hsp++] = a; hs[hsp++] = b; hs[hsp++] = a; }
static void h_rot(void) { hv_t c = hpop(), b = hpop(), a = hpop(); hs[hsp++] = b; hs[hsp++] = c; hs[hsp++] = a; }
static void h_hex(void) { base_ = 16; }
static void h_decimal(void) { base_ = 10; }
static void h_binary(void) { base_ = 2; }
static void h_dot(void) { hv_t v = hpop(); fprintf(stderr, "%s ", hv_text(v)); }
static void h_cr(void) { fputc('\n', stderr); }

static const struct { const char *n; hostfn f; } hosts[] = {
    { "+", h_add }, { "-", h_sub }, { "*", h_mul }, { "/", h_div }, { "mod", h_mod }, { "and", h_and }, { "or", h_or }, { "xor", h_xor },
    { "lshift", h_lsh }, { "rshift", h_rsh }, { "=", h_eq }, { "<>", h_ne }, { "<", h_lt }, { ">", h_gt }, { "u<", h_ult },
    { "min", h_min }, { "max", h_max }, { "negate", h_neg }, { "invert", h_inv }, { "1+", h_inc }, { "1-", h_dec },
    { "2*", h_2mul }, { "2/", h_2div }, { "abs", h_abs }, { "0=", h_0eq }, { "dup", h_dup }, { "drop", h_drop },
    { "swap", h_swap }, { "over", h_over }, { "rot", h_rot }, { "hex", h_hex }, { "decimal", h_decimal }, { "binary", h_binary },
    { ".", h_dot }, { "cr", h_cr }, { NULL, NULL }
};

/* data emission helper: keep data in .data; `,` and friends always switch there so CREATE'd data stays contiguous */
static void data_section(void) { emit("\t.data\n"); }

static void define_const_word(fw_t *w, hv_t v)
{
    w->val = v;
    emit("\t.equ %s, %s\n", constname(w->name), hv_text(v));
}
static void emit_pusher(fw_t *w, const char *what)
{
    current_def = w;
    /* code field that pushes an address/constant: st tos,-[sp] ; mov tos,#x ; jmp [ip]+ */
    emit("\n\t.text\n\t.align 2\n");
    if (want_headers) {
        size_t len = strlen(w->name);
        flush_flag();
        emit("%s_h:\n\t.word %s\n\t.byte %d + %s_fl\n\t.ascii \"", w->label, last_header_label ? last_header_label : "0", 0x80 | (int)(len > 31 ? 31 : len), w->label);
        pending_fl = w;
        for (size_t i = 0; i < len && i < 31; i++) { char c = w->name[i]; if (c == '"' || c == '\\') emit("\\"); emit("%c", c); }
        emit("\"\n\t.align 2\n");
        last_header_label = xsprintf("%s_h", w->label);
    }
    if (export_all) emit("\t.global %s\n", w->label);
    emit("%s:\n\tst tos,-[sp]\n\tmov tos,#%s\n\tjmp [ip]+\n", w->label, what);
}

/* {word-name} inside raw assembly expands to the assembler label of that Forth word */
static char *expand_braces(const char *l)
{
    if (!strchr(l, '{')) return (char *)l;
    buf_t b = {0};
    for (const char *p = l; *p;) {
        if (*p == '{') {
            const char *e = strchr(p, '}');
            if (e) {
                char *nm = xstrndup(p + 1, e - p - 1);
                fw_t *w = need(nm);
                buf_put(&b, w->label, strlen(w->label));
                free(nm);
                p = e + 1;
                continue;
            }
        }
        buf_put8(&b, *p++);
    }
    buf_put8(&b, 0);
    return (char *)b.p;
}

static void code_word(void)
{
    char *name = next_token();
    if (!name) { ferr("CODE needs a name"); return; }
    char *nm = xstrdup(name);
    start_def(nm, FW_CODE);
    /* raw lines until END-CODE (a "( stack comment )" right after the name is dropped) */
    bool first = true;
    for (;;) {
        char *l = rest_of_line();
        if (first) {
            char *t0 = l; while (*t0 == ' ' || *t0 == '\t') t0++;
            if (*t0 == '(') { char *e = strchr(t0, ')'); l = e ? e + 1 : t0 + strlen(t0); }
            first = false;
        }
        if (cur && *cur->p == '\n') { cur->p++; cur->line++; }
        char *t = l; while (*t == ' ' || *t == '\t') t++;
        if (!strncasecmp(t, "end-code", 8) && (!t[8] || isspace((unsigned char)t[8]))) break;
        if (!cur || (!*l && !*cur->p)) { ferr("CODE '%s' not terminated by END-CODE", nm); break; }
        /* Forth-style "\\ comment" inside the assembly body becomes an assembler comment */
        for (char *q = l; *q; q++) {
            if (*q == '"' || *q == '\'') { char d = *q++; while (*q && *q != d) q++; if (!*q) break; continue; }
            if (*q == '\\' && (q == l || isspace((unsigned char)q[-1])) && (!q[1] || isspace((unsigned char)q[1]))) { *q = ';'; break; }
        }
        emit("%s\n", expand_braces(l));
    }
}

static void handle_interpret(char *t);
static void handle_compile(char *t);

static void include_file(void)
{
    char *f = next_token();
    if (!f) { ferr("INCLUDE needs a file name"); return; }
    push_file(f);
}

static void process(void)
{
    char *t;
    while ((t = next_token())) {
        char *w = xstrdup(t);
        if (!strcasecmp(w, "\\")) { free(rest_of_line()); continue; }
        if (!strcasecmp(w, "(")) { free(parse_until(')')); continue; }
        if (!strcasecmp(w, ".(")) { char *s = parse_until(')'); fprintf(stderr, "%s", s); continue; }
        if (!strcasecmp(w, "[IF]")) { long f = hpopn(); if (!f) skip_conditional(true); continue; }
        if (!strcasecmp(w, "[ELSE]")) { skip_conditional(false); continue; }
        if (!strcasecmp(w, "[THEN]") || !strcasecmp(w, "[ENDIF]")) continue;
        if (!strcasecmp(w, "[DEFINED]")) { char *n = next_token(); hpush(n && find(n) && find(n)->defined ? -1 : 0, NULL); continue; }
        if (!strcasecmp(w, "[UNDEFINED]")) { char *n = next_token(); hpush(n && find(n) && find(n)->defined ? 0 : -1, NULL); continue; }
        if (!strcasecmp(w, "include")) { include_file(); continue; }
        if (compiling) handle_compile(w); else handle_interpret(w);
    }
}

static void handle_interpret(char *w)
{
    long n;
    if (!strcmp(w, ":")) {
        char *nm = next_token();
        if (!nm) { ferr("':' needs a name"); return; }
        start_def(xstrdup(nm), FW_COLON);
        emit("\tcall __docol\n");
        nbody = 0;
        compiling = true;
        return;
    }
    if (!strcasecmp(w, "code")) { code_word(); return; }
    if (!strcasecmp(w, "asm:")) {              /* raw assembly block (vector tables, entry stubs, ...) until a line ";asm" */
        for (;;) {
            char *l = rest_of_line();
            if (cur && *cur->p == '\n') { cur->p++; cur->line++; }
            char *t = l; while (*t == ' ' || *t == '\t') t++;
            if (!strncasecmp(t, ";asm", 4) && (!t[4] || isspace((unsigned char)t[4]))) break;
            if (!cur || (!*l && !*cur->p)) { ferr("ASM: block not terminated by ;ASM"); break; }
            for (char *q = l; *q; q++) {
                if (*q == '"' || *q == '\'') { char d = *q++; while (*q && *q != d) q++; if (!*q) break; continue; }
                if (*q == '\\' && (q == l || isspace((unsigned char)q[-1])) && (!q[1] || isspace((unsigned char)q[1]))) { *q = ';'; break; }
            }
            emit("%s\n", expand_braces(l));
        }
        return;
    }
    if (!strcasecmp(w, "variable") || !strcasecmp(w, "2variable") || !strcasecmp(w, "bytes")) {
        bool two = !strcasecmp(w, "2variable");
        bool bytes = !strcasecmp(w, "bytes");
        long nbytes = two ? 4 : 2;
        char *nm = next_token();
        if (!nm) { ferr("%s needs a name", w); return; }
        char *name = xstrdup(nm);
        if (bytes) nbytes = hpopn();
        fw_t *v = define(name, FW_VAR);
        char *dl = xsprintf("v%s", v->label + 1);          /* data label: v_name */
        emit("\n\t.bss\n\t.align 2\n");
        if (export_all) emit("\t.global %s\n", dl);
        emit("%s:\n\t.space %ld\n", dl, (nbytes + 1) & ~1L);
        v->val.sym = dl; v->val.v = 0;
        emit("\t.equ %s, %s\n", constname(name), dl);
        emit_pusher(v, dl);
        return;
    }
    if (!strcasecmp(w, "constant")) {
        char *nm = next_token();
        if (!nm) { ferr("CONSTANT needs a name"); return; }
        char *name = xstrdup(nm);
        hv_t v = hpop();
        fw_t *c = define(name, FW_CONST);
        define_const_word(c, v);
        emit_pusher(c, hv_text(v));
        return;
    }
    if (!strcasecmp(w, "create")) {
        char *nm = next_token();
        if (!nm) { ferr("CREATE needs a name"); return; }
        char *name = xstrdup(nm);
        fw_t *c = define(name, FW_CREATE);
        char *dl = xsprintf("d%s", c->label + 1);
        c->val.sym = dl; c->val.v = 0;
        data_section();
        emit("\t.align 2\n");
        if (export_all) emit("\t.global %s\n", dl);
        emit("%s:\n", dl);
        emit("\t.equ %s, %s\n", constname(name), dl);
        emit_pusher(c, dl);
        return;
    }
    if (!strcasecmp(w, "extern")) {              /* extern name [symbol]  : word implemented elsewhere (asm/C object) */
        char *nm = next_token();
        if (!nm) { ferr("EXTERN needs a name"); return; }
        fw_t *e = define(nm, FW_EXTERN);
        e->defined = true;
        return;
    }
    if (!strcasecmp(w, "immediate")) { /* header flag patching is done by the target-resident compiler; mark only */ if (current_def) current_def->immediate = true; emit("\t; immediate\n"); return; }
    if (!strcasecmp(w, ",")) { hv_t v = hpop(); data_section(); emit("\t.word %s\n", hv_text(v)); return; }
    if (!strcasecmp(w, "c,")) { long v = hpopn(); data_section(); emit("\t.byte %ld\n", v & 0xFF); return; }
    if (!strcasecmp(w, "allot")) { long v = hpopn(); data_section(); emit("\t.space %ld\n", v); return; }
    if (!strcasecmp(w, "align")) { data_section(); emit("\t.align 2\n"); return; }
    if (!strcasecmp(w, ",\"")) { char *s = parse_until('"'); data_section(); emit("\t.ascii \""); for (char *p = s; *p; p++) { if (*p == '"' || *p == '\\') emit("\\"); emit("%c", *p); } emit("\"\n"); return; }
    if (!strcasecmp(w, "section")) { char *nm = next_token(); if (nm) emit("\t.section %s,\"%s\"\n", nm, nm[1] == 't' ? "x" : "w"); return; }
    if (!strcasecmp(w, "asm\"") ) { char *s = parse_until('"'); emit("\t%s\n", s); return; }
    if (!strcasecmp(w, "char")) { char *c = next_token(); hpush(c ? (unsigned char)c[0] : 0, NULL); return; }
    if (!strcasecmp(w, "'")) {
        char *nm = next_token();
        fw_t *x = nm ? need(nm) : NULL;
        if (x) hpush(0, x->label);
        return;
    }
    if (!strcasecmp(w, "equ")) {       /* value EQU name   (host constant only, no target word) */
        char *nm = next_token();
        if (!nm) return;
        hv_t v = hpop();
        fw_t *c = define(nm, FW_CONST);
        c->val = v;
        emit("\t.equ %s, %s\n", constname(nm), hv_text(v));
        return;
    }
    if (!strcasecmp(w, "global-prefix")) { free(next_token()); return; }
    if (!strcasecmp(w, "headers")) { want_headers = !opt_nohead; return; }
    if (!strcasecmp(w, "noheaders")) { want_headers = false; return; }
    if (!strcasecmp(w, "latest-link")) {                 /* emits a word cell holding the head of the dictionary chain */
        data_section();
        emit("\t.word %s\n", last_header_label ? last_header_label : "0");
        return;
    }
    if (!strcasecmp(w, "[")) return;
    if (!strcasecmp(w, "]")) return;
    for (int i = 0; hosts[i].n; i++) if (!strcasecmp(w, hosts[i].n)) { hosts[i].f(); return; }
    fw_t *x = find(w);
    if (x && (x->kind == FW_CONST || x->kind == FW_VAR || x->kind == FW_CREATE) && x->defined) {
        hpush(x->val.v, x->val.sym);
        return;
    }
    if (parse_number(w, &n)) { hpush(n, NULL); return; }
    ferr("cannot interpret '%s' (undefined host word; target words can only be used inside definitions)", w);
}

static void handle_compile(char *w)
{
    long n;
    if (!strcmp(w, ";")) { do_semicolon(); return; }
    if (!strcasecmp(w, "immediate")) { if (current_def) current_def->immediate = true; emit("\t; immediate\n"); return; }
    if (!strcasecmp(w, "if")) { int l = newlab(); ref("0branch"); cell(".Lf%d", l); cfpush(CF_IF, l, 0); return; }
    if (!strcasecmp(w, "else")) {
        cf_t c = cfpop(CF_IF);
        int m = newlab();
        ref("branch"); cell(".Lf%d", m);
        label_here(c.l1);
        cfpush(CF_ELSE, m, 0);
        return;
    }
    if (!strcasecmp(w, "then") || !strcasecmp(w, "endif")) {
        cf_t c = cfpop(-1);
        if (c.kind != CF_IF && c.kind != CF_ELSE && c.kind != CF_WHILE) ferr("THEN without IF");
        label_here(c.l1);
        return;
    }
    if (!strcasecmp(w, "begin")) { int l = newlab(); label_here(l); cfpush(CF_BEGIN, l, 0); return; }
    if (!strcasecmp(w, "again")) { cf_t c = cfpop(CF_BEGIN); ref("branch"); cell(".Lf%d", c.l1); return; }
    if (!strcasecmp(w, "until")) { cf_t c = cfpop(CF_BEGIN); ref("0branch"); cell(".Lf%d", c.l1); return; }
    if (!strcasecmp(w, "while")) {           /* orig goes *under* the BEGIN entry so that several WHILEs can nest */
        int l = newlab();
        ref("0branch"); cell(".Lf%d", l);
        cf_t b = cfpop(CF_BEGIN);
        cfpush(CF_WHILE, l, 0);
        cfpush(CF_BEGIN, b.l1, 0);
        return;
    }
    if (!strcasecmp(w, "repeat")) {
        cf_t b = cfpop(CF_BEGIN), wh = cfpop(CF_WHILE);
        ref("branch"); cell(".Lf%d", b.l1);
        label_here(wh.l1);
        return;
    }
    if (!strcasecmp(w, "do") || !strcasecmp(w, "?do")) {
        int top = newlab(), exit_ = newlab();
        if (!strcasecmp(w, "do")) ref("(do)");
        else { ref("(?do)"); cell(".Lf%d", exit_); }
        label_here(top);
        cfpush(CF_DO, top, exit_);
        return;
    }
    if (!strcasecmp(w, "loop") || !strcasecmp(w, "+loop")) {
        cf_t c = cfpop(CF_DO);
        ref(!strcasecmp(w, "loop") ? "(loop)" : "(+loop)");
        cell(".Lf%d", c.l1);
        label_here(c.l2);
        return;
    }
    if (!strcasecmp(w, "leave")) {
        int i;
        for (i = cfp - 1; i >= 0 && cfs[i].kind != CF_DO; i--) ;
        if (i < 0) { ferr("LEAVE outside a loop"); return; }
        ref("unloop"); ref("branch"); cell(".Lf%d", cfs[i].l2);
        return;
    }
    if (!strcasecmp(w, "case")) { cfpush(CF_CASE, newlab(), 0); return; }
    if (!strcasecmp(w, "of")) { int l = newlab(); ref("(of)"); cell(".Lf%d", l); cfpush(CF_OF, l, 0); return; }
    if (!strcasecmp(w, "endof")) {
        cf_t o = cfpop(CF_OF);
        int i;
        for (i = cfp - 1; i >= 0 && cfs[i].kind != CF_CASE; i--) ;
        if (i < 0) { ferr("ENDOF outside CASE"); return; }
        ref("branch"); cell(".Lf%d", cfs[i].l1);
        label_here(o.l1);
        return;
    }
    if (!strcasecmp(w, "endcase")) { cf_t c = cfpop(CF_CASE); ref("drop"); label_here(c.l1); return; }
    if (!strcasecmp(w, "recurse")) { op(current_def); return; }
    if (!strcasecmp(w, "exit")) { ref("exit"); return; }
    if (!strcasecmp(w, "[")) {                       /* evaluate on the host until ] */
        for (;;) {
            char *t = next_token();
            if (!t) { ferr("missing ]"); return; }
            if (!strcmp(t, "]")) break;
            char *c = xstrdup(t);
            handle_interpret(c);
        }
        return;
    }
    if (!strcasecmp(w, "literal")) { hv_t v = hpop(); emit_lit(v); return; }
    if (!strcasecmp(w, "[char]")) { char *c = next_token(); emit_lit((hv_t){ c ? (unsigned char)c[0] : 0, NULL }); return; }
    if (!strcasecmp(w, "[']")) { char *nm = next_token(); if (!nm) return; fw_t *x = need(nm); emit_lit((hv_t){ 0, x->label }); return; }
    if (!strcasecmp(w, "'")) { char *nm = next_token(); if (!nm) return; fw_t *x = need(nm); emit_lit((hv_t){ 0, x->label }); return; }
    if (!strcasecmp(w, "s\"")) {
        char *s = parse_until('"');
        size_t len = strlen(s);
        ref("(s\")"); cell("%zu", len);
        raw("\t.ascii \"");
        for (char *p = s; *p; p++) { if (*p == '"' || *p == '\\') raw("\\"); raw("%c", *p); }
        raw("\"\n\t.align 2\n");
        return;
    }
    if (!strcasecmp(w, ".\"")) {
        char *s = parse_until('"');
        size_t len = strlen(s);
        ref("(s\")"); cell("%zu", len);
        raw("\t.ascii \"");
        for (char *p = s; *p; p++) { if (*p == '"' || *p == '\\') raw("\\"); raw("%c", *p); }
        raw("\"\n\t.align 2\n");
        ref("type");
        return;
    }
    if (!strcasecmp(w, "abort\"")) {
        char *s = parse_until('"');
        size_t len = strlen(s);
        int l = newlab();
        ref("0branch"); cell(".Lf%d", l);
        ref("(s\")"); cell("%zu", len);
        raw("\t.ascii \"");
        for (char *p = s; *p; p++) { if (*p == '"' || *p == '\\') raw("\\"); raw("%c", *p); }
        raw("\"\n\t.align 2\n");
        ref("(abort)");
        label_here(l);
        return;
    }
    if (!strcasecmp(w, "postpone") || !strcasecmp(w, "does>") || !strcasecmp(w, ":")) { ferr("'%s' is not supported by the cross compiler", w); return; }
    /* ordinary word */
    fw_t *x = find(w);
    if (x && x->defined) {
        if (x->kind == FW_CONST && !x->val.sym) { emit_lit(x->val); return; }
        if (x->kind == FW_CONST || x->kind == FW_VAR || x->kind == FW_CREATE) { emit_lit(x->val); return; }
        call_word(x);
        return;
    }
    if (parse_number(w, &n)) { emit_lit((hv_t){ n, NULL }); return; }
    if (x) { op(x); return; }      /* forward reference */
    x = need(w);
    op(x);
}

int main(int argc, char **argv)
{
    ysd_version_check(argc, argv, "ysd-forth");
    const char *outp = "-", *input[64];
    int nin = 0;
    bool do_c = false;
    char *ed = xstrdup(argv[0]);
    {
        char *d = strrchr(ed, '/');
        if (d) { *d = 0; } else strcpy(ed, ".");
    }
    incdirs = xrealloc(incdirs, sizeof(char *) * (ninc + 1));
    incdirs[ninc++] = xsprintf("%s/../forth", ed);
    for (int i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "-o") && i + 1 < argc) outp = argv[++i];
        else if (!strcmp(a, "-c")) do_c = true;
        else if (!strncmp(a, "-I", 2)) { incdirs = xrealloc(incdirs, sizeof(char *) * (ninc + 1)); incdirs[ninc++] = a[2] ? a + 2 : argv[++i]; }
        else if (!strcmp(a, "-nohead")) want_headers = false, opt_nohead = true;
        else if (!strcmp(a, "-O0") || !strcmp(a, "-O1") || !strcmp(a, "-O2")) opt_level = a[2] - '0';
        else if (!strcmp(a, "-h") || !strcmp(a, "--help")) { printf("usage: ysd-forth [-V] [-c] [-O0|-O1|-O2] [-nohead] [-I dir] [-o out] file.fs ...\n"); return 0; }
        else if (a[0] == '-' && a[1]) die("unknown option %s", a);
        else if (nin < 64) input[nin++] = a;
    }
    if (!nin) die("usage: ysd-forth [-V] [-c] [-O0|-O1|-O2] [-nohead] [-I dir] [-o out] file.fs ...");
    char *asmpath = do_c ? xsprintf("%s.s.tmp%d", outp, (int)getpid()) : (char *)outp;
    out = !strcmp(asmpath, "-") ? stdout : fopen(asmpath, "w");
    if (!out) die("cannot write %s", asmpath);
    fprintf(out, "; generated by ysd-forth\n\t.include \"forth.inc\"\n");
    for (int i = nin - 1; i >= 0; i--) push_file(input[i]);
    process();
    if (compiling) ferr("definition of '%s' not terminated", current_def ? current_def->name : "?");
    flush_flag();
    /* export the head of the dictionary chain */
    if (last_header_label) { emit("\n\t.global %s\n\t.equ %s, %s\n", chain_sym, chain_sym, last_header_label); }
    /* report forward references that were never defined */
    for (int h = 0; h < HASH; h++)
        for (fw_t *w = tab[h]; w; w = w->next)
            if (!w->defined) { fprintf(stderr, "warning: word '%s' referenced but not defined in this module (resolved by the linker)\n", w->name); emit("\t.global %s\n", w->label); }
    if (out != stdout) fclose(out);
    if (nerr) { if (do_c) unlink(asmpath); return 1; }
    if (do_c) {
        char *cmd = xsprintf("%s/ysd-as -I %s/../forth -o '%s' '%s'", ed, ed, outp, asmpath);
        int rc = system(cmd);
        if (!getenv("YSDFORTH_KEEP")) unlink(asmpath);
        return rc ? 1 : 0;
    }
    return 0;
}
