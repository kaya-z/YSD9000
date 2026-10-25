/* ============================================================
 * YSD9000_poc  mk09/dev/cg9.c
 * Version : 0.1.0
 * Date    : 2026-10-26
 * History :
 *   0.1.0  2026-10-26  Initial release.
 * ============================================================ */
/* cg : the back end of the C compiler of MK09 (see cdef.h).   cg [-o out.s] file.ir
 *
 * Reads the statements of the intermediate language one at a time, makes a tree of each expression and writes YSD9000 assembly.  The values are
 * computed in r2..r7 (a long takes a pair: r2:r3, r4:r5, r6:r7), the results are returned in r0 (r0:r1); r8..r14 are not used.  A value that has to
 * wait while a call is made or when the registers are used up is moved to a slot of the frame.  The body of a function is first written to a
 * temporary file, because its frame (arguments of calls, locals, slots) is known only at its end; the markers @Ln @Pn @Tn (a local, a parameter,
 * a slot) and @RET (the return) are replaced when the body is copied. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "a9lib.h"

static FILE *inf, *outf, *fb;
static char fbname[120];
static int lineno, nerr;

static void err(const char *fmt, ...)
{
    va_list ap;
    char m[160];
    a9_snprintf(m, sizeof m, "cg: line %d: ", lineno);
    fputs(m, stderr);
    va_start(ap, fmt); a9_vsn(m, sizeof m, fmt, ap); va_end(ap);
    fputs(m, stderr);
    fputc('\n', stderr);
    if (++nerr >= 10) exit(1);
}
static void *xm(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) { fputs("cg: out of memory\n", stderr); exit(1); }
    return p;
}

/* ============================================================== trees */
typedef struct nd {
    char op, t, t2, o;
    struct nd *k[3], *nx;
    long v;
    char *s;
} nd_t;

static char buf[4000];                                /* the statement */
static char *ip;
#define CHUNK 64
static nd_t *chunks[40]; static unsigned nnodes;
static char strpool[1200]; static unsigned strpool_n;

static nd_t *newnd(void)
{
    unsigned c = nnodes / CHUNK;
    nd_t *n;
    if (c >= 40) { fputs("cg: the expression is too big\n", stderr); exit(1); }
    if (!chunks[c]) chunks[c] = xm(sizeof(nd_t) * CHUNK);       /* (the nodes do not move: the children are pointers) */
    n = &chunks[c][nnodes % CHUNK];
    nnodes++;
    memset(n, 0, sizeof *n);
    return n;
}
static char *token(void)
{
    char *t;
    while (*ip == ' ') ip++;
    t = ip;
    while (*ip && *ip != ' ' && *ip != '\n') ip++;
    if (*ip) *ip++ = 0;
    return t;
}
static int wide(int t) { return t == 'l' || t == 'm'; }
static int is_signed(int t) { return t == 'c' || t == 'i' || t == 'l'; }
/* indices are used while the statement is parsed (the pool may move), then the pointers are made: simply parse into a fresh pool each time */
static nd_t *parse(void)
{
    char *tk = token();
    nd_t *n;
    int i, cnt;
    n = newnd();
    n->op = tk[0];
    switch (n->op) {
    case 'K': n->t = tk[1]; n->v = atol(token()); break;
    case 'G': n->t = 'u'; { char *s = token(); size_t l = strlen(s) + 1; if (strpool_n + l > sizeof strpool) { err("too many names in a statement"); l = 1; s = (char *)""; } n->s = strcpy(strpool + strpool_n, s); strpool_n += l; } n->v = atol(token()); break;
    case 'L': case 'P': n->t = 'u'; n->v = atol(token()); break;
    case 'M': n->t = tk[1]; n->k[0] = parse(); break;
    case 'A': n->t = tk[1]; n->k[0] = parse(); n->k[1] = parse(); break;
    case 'a': n->o = tk[1]; n->t = tk[2]; n->t2 = tk[3]; n->k[0] = parse(); n->k[1] = parse(); break;
    case 'i': case 'j': n->t = tk[1]; n->k[0] = parse(); n->v = atol(token()); break;
    case 'n': case '~': case '!': n->t = tk[1]; n->k[0] = parse(); break;
    case 'Y': case 'Z': n->k[0] = parse(); n->k[1] = parse(); break;
    case '?': n->t = tk[1]; n->k[0] = parse(); n->k[1] = parse(); n->k[2] = parse(); break;
    case ',': n->t = tk[1]; n->k[0] = parse(); n->k[1] = parse(); break;
    case 'X': n->t = tk[1]; n->t2 = tk[2]; n->k[0] = parse(); break;
    case 'C': {
        nd_t **tail = &n->k[1];
        n->t = tk[1]; cnt = atoi(token()); n->v = cnt;
        n->k[0] = parse();
        for (i = 0; i < cnt; i++) { nd_t *a = parse(); *tail = a; tail = &a->nx; }
        break;
    }
    case 'Q': n->v = atol(token()); n->k[0] = parse(); n->k[1] = parse(); break;
    case 'W': n->v = atol(token()); n->k[0] = parse(); break;
    default: n->t = tk[1]; n->k[0] = parse(); n->k[1] = parse(); break;
    }
    return n;
}

/* ============================================================== the body of a function */
static void em(const char *fmt, ...)
{
    va_list ap;
    char m[200];
    va_start(ap, fmt); a9_vsn(m, sizeof m, fmt, ap); va_end(ap);
    fputc('\t', fb); fputs(m, fb); fputc('\n', fb);
}
static void emlabel(int n) { char m[24]; a9_snprintf(m, sizeof m, ".M%d:\n", n); fputs(m, fb); }
static int mlabels;                                   /* labels made by the back end */
static int newlab(void) { return ++mlabels; }

/* the frame */
static int out_words, tmp_top, tmp_max;
static int tmp_alloc(int size) { int o = tmp_top; tmp_top += size; if (tmp_top > tmp_max) tmp_max = tmp_top; return o; }
static void tmp_free(int off, int size) { if (off + size == tmp_top) tmp_top = off; }

/* ============================================================== registers and values */
typedef struct { int reg, slot; uint8_t wide, active, locked; } v_t;
#define NV 12
static v_t vals[NV];
static v_t *owner[16];                                 /* the value that is in a register */

static v_t *newv_unlocked(int w);
static int spill_one(int w);

static int find_free(int w)
{
    int r;
    if (w) { for (r = 2; r <= 6; r += 2) if (!owner[r] && !owner[r + 1]) return r; }
    else for (r = 2; r <= 7; r++) if (!owner[r]) return r;
    return -1;
}
static void spill(v_t *v)
{
    v->slot = tmp_alloc(v->wide ? 4 : 2);
    em("st r%d,[sp+@T%d]", v->reg, v->slot);
    if (v->wide) em("st r%d,[sp+@T%d]", v->reg + 1, v->slot + 2);
    owner[v->reg] = NULL;
    if (v->wide) owner[v->reg + 1] = NULL;
    v->reg = -1;
}
static int spill_one(int w)
{
    int i;
    for (i = 0; i < NV; i++) {
        v_t *v = &vals[i];
        if (v->active && !v->locked && v->reg >= 0 && (v->wide || !w)) { spill(v); return 1; }
    }
    for (i = 0; i < NV; i++) {                         /* two singles may make the pair */
        v_t *v = &vals[i];
        if (v->active && !v->locked && v->reg >= 0) { spill(v); return 1; }
    }
    return 0;
}
static int get_regs(int w)
{
    int r;
    for (;;) {
        r = find_free(w);
        if (r >= 0) return r;
        if (!spill_one(w)) { err("the expression is too complex"); return w ? 2 : 2; }
    }
}
static v_t *newv(int w)
{
    int i, r;
    v_t *v = NULL;
    for (i = 0; i < NV; i++) if (!vals[i].active) { v = &vals[i]; break; }
    if (!v) { err("too many values"); v = &vals[0]; }
    r = get_regs(w);
    v->reg = r; v->wide = w; v->active = 1; v->locked = 0; v->slot = 0;
    owner[r] = v; if (w) owner[r + 1] = v;
    return v;
}
static void freev(v_t *v)
{
    if (!v || !v->active) return;
    if (v->reg >= 0) { owner[v->reg] = NULL; if (v->wide) owner[v->reg + 1] = NULL; }
    else tmp_free(v->slot, v->wide ? 4 : 2);
    v->active = 0; v->locked = 0; v->reg = -1;
}
/* the register of the value (it is brought back if it waits in the frame); locked until unlock_all */
static int R(v_t *v)
{
    if (v->reg < 0) {
        int r;
        v->locked = 1;
        r = get_regs(v->wide);
        em("mov r%d,[sp+@T%d]", r, v->slot);
        if (v->wide) em("mov r%d,[sp+@T%d]", r + 1, v->slot + 2);
        tmp_free(v->slot, v->wide ? 4 : 2);
        v->reg = r; owner[r] = v; if (v->wide) owner[r + 1] = v;
    }
    v->locked = 1;
    return v->reg;
}
static void unlock_all(void) { int i; for (i = 0; i < NV; i++) vals[i].locked = 0; }
static void spill_all(void)
{
    int i;
    for (i = 0; i < NV; i++) if (vals[i].active && vals[i].reg >= 0) spill(&vals[i]);
}

/* ============================================================== operands */
typedef struct {
    int kind;                                           /* 0: a register (reg), 1: sp-relative, 2: a symbol, 3: [reg+off] */
    char base;                                          /* 'L', 'P' for kind 1 */
    long off;
    const char *sym;
    v_t *v;                                             /* the register holding the address */
    int keep;                                           /* the register belongs to somebody else (V) */
} mem_t;

static void mtext(const mem_t *m, int extra, char *out, size_t n)
{
    long o = m->off + extra;
    switch (m->kind) {
    case 1: a9_snprintf(out, n, "[sp+@%c%ld]", m->base, o); break;
    case 2: if (o) a9_snprintf(out, n, "[%s%s%ld]", m->sym, o < 0 ? "-" : "+", o < 0 ? -o : o); else a9_snprintf(out, n, "[%s]", m->sym); break;
    default: if (o) a9_snprintf(out, n, "[r%d%s%ld]", m->v->reg, o < 0 ? "-" : "+", o < 0 ? -o : o); else a9_snprintf(out, n, "[r%d]", m->v->reg); break;
    }
}

static v_t *gen(nd_t *n);
static void gen_void(nd_t *n);
static void branch_if(nd_t *n, const char *label, int sense);

/* the address of a tree as an operand: constants are added to the offset; otherwise a register holds it */
static void addr_opd(nd_t *a, mem_t *m)
{
    long off = 0;
    while (a->op == '+' && a->k[1]->op == 'K') { off += a->k[1]->v; a = a->k[0]; }
    memset(m, 0, sizeof *m);
    switch (a->op) {
    case 'L': m->kind = 1; m->base = 'L'; m->off = a->v + off; return;
    case 'P': m->kind = 1; m->base = 'P'; m->off = a->v + off; return;
    case 'G': m->kind = 2; m->sym = a->s; m->off = a->v + off; return;
    }
    if (a->op == 'V') { m->kind = 3; m->off = off; m->v = &vals[a->v]; m->keep = 1; R(m->v); return; }
    m->kind = 3; m->off = off; m->v = gen(a);
    R(m->v);
}
static void mem_done(mem_t *m) { if (m->kind == 3 && !m->keep) freev(m->v); }

/* a source operand of an instruction: a constant, a word in memory, or a register */
typedef struct { char txt[40], hi[40]; int has_mem; mem_t m; v_t *v; } src_t;

static int is_mem_load(nd_t *n)                       /* M of a word or a long: usable as a source */
{
    return n->op == 'M' && (n->t == 'i' || n->t == 'u' || wide(n->t));
}

static void imm_text(char *out, size_t n, long v) { a9_snprintf(out, n, "#%ld", v); }

/* w: the operand is the low word of a long (or the whole of an int); hi: the text of the high word is made too */
static void get_src(nd_t *n, src_t *s)
{
    memset(s, 0, sizeof *s);
    if (n->op == 'K') {
        if (wide(n->t)) { imm_text(s->txt, sizeof s->txt, (long)(int16_t)(n->v & 0xFFFF)); imm_text(s->hi, sizeof s->hi, (long)(int16_t)((n->v >> 16) & 0xFFFF)); }
        else imm_text(s->txt, sizeof s->txt, n->t == 'u' ? (n->v & 0xFFFF) : (long)(int16_t)n->v);
        return;
    }
    if (is_mem_load(n)) {
        addr_opd(n->k[0], &s->m);
        s->has_mem = 1;
        mtext(&s->m, 0, s->txt, sizeof s->txt);
        if (wide(n->t)) mtext(&s->m, 2, s->hi, sizeof s->hi);
        return;
    }
    s->v = gen(n);
    a9_snprintf(s->txt, sizeof s->txt, "r%d", R(s->v));
    if (s->v->wide) a9_snprintf(s->hi, sizeof s->hi, "r%d", s->v->reg + 1);
}
static void src_done(src_t *s)
{
    if (s->has_mem) mem_done(&s->m);
    if (s->v) freev(s->v);
    unlock_all();
}
static int simple_node(nd_t *n)                       /* a source that needs no register */
{
    if (n->op == 'K') return 1;
    if (is_mem_load(n)) {
        nd_t *a = n->k[0];
        while (a->op == '+' && a->k[1]->op == 'K') a = a->k[0];
        return a->op == 'L' || a->op == 'P' || a->op == 'G';
    }
    return 0;
}

/* ============================================================== values */
static char vt_of(const nd_t *n)                       /* the type letter of the value of a node */
{
    switch (n->op) {
    case 'K': case 'n': case '~': case '?': case ',': case '+': case '-': case '*': case '/': case '%': case '&': case '|': case '^': case 'l': case 'r':
    case 'X': case 'C':
        return n->t;
    case 'G': case 'L': case 'P': case 'Q': return 'u';
    case 'M': case 'A': case 'a': case 'i': case 'j': return n->t == 'c' || n->t == 'b' ? 'i' : n->t;
    case 'W': return 'v';
    case 'V': return n->t;
    default: return 'i';                               /* comparisons, !, && and || */
    }
}
static int is_cmp(int op) { return op == '<' || op == '>' || op == '{' || op == '}' || op == '=' || op == '#'; }

static const char *ccname(int op, int sg)              /* the condition of a comparison */
{
    switch (op) {
    case '<': return sg ? "lt" : "lo";
    case '>': return sg ? "gt" : "hi";
    case '{': return sg ? "le" : "ls";
    case '}': return sg ? "ge" : "hs";
    case '=': return "eq";
    default: return "ne";
    }
}
static const char *ccinv(const char *c)
{
    static const char *const pairs[5][2] = { {"eq","ne"}, {"lt","ge"}, {"gt","le"}, {"lo","hs"}, {"hi","ls"} };
    int i;
    for (i = 0; i < 5; i++) { if (!strcmp(c, pairs[i][0])) return pairs[i][1]; if (!strcmp(c, pairs[i][1])) return pairs[i][0]; }
    return "ne";
}
static int swapop(int op) { return op == '<' ? '>' : op == '>' ? '<' : op == '{' ? '}' : op == '}' ? '{' : op; }

/* a comparison: the flags are set; returns the condition that holds when it is true */
static const char *gen_compare(nd_t *n)
{
    nd_t *a = n->k[0], *b = n->k[1];
    int op = n->op, sg = is_signed(n->t);
    src_t sb;
    v_t *va;
    if (wide(n->t)) {
        if (op == '>' || op == '{') { nd_t *x = a; a = b; b = x; op = swapop(op); }
        va = gen(a);
        get_src(b, &sb);
        R(va);
        if (op == '=' || op == '#') {                  /* the words are compared with xor and or */
            em("xor r%d,%s", va->reg, sb.txt);
            em("xor r%d,%s", va->reg + 1, sb.hi);
            em("or r%d,r%d", va->reg, va->reg + 1);
        } else {                                       /* a - b: cmp of the low words, sbc of the high words (the flags of the 32 bit subtraction) */
            em("cmp r%d,%s", va->reg, sb.txt);
            em("sbc r%d,%s", va->reg + 1, sb.hi);
        }
        src_done(&sb);
        freev(va);
        return ccname(op, sg);
    }
    if (a->op == 'K' && b->op != 'K') { nd_t *x = a; a = b; b = x; op = swapop(op); }
    va = gen(a);
    get_src(b, &sb);
    em("cmp r%d,%s", R(va), sb.txt);
    src_done(&sb);
    freev(va);
    return ccname(op, sg);
}

static void load_const(v_t *v, nd_t *n)
{
    long x = n->v;
    em("mov r%d,#%ld", R(v), wide(n->t) ? (long)(int16_t)(x & 0xFFFF) : (n->t == 'u' ? (x & 0xFFFF) : (long)(int16_t)x));
    if (v->wide) em("mov r%d,#%ld", v->reg + 1, (long)(int16_t)((x >> 16) & 0xFFFF));
}

static void load_mem(v_t *v, char t, mem_t *m)
{
    char a[48], b[48];
    mtext(m, 0, a, sizeof a);
    if (t == 'c') em("ldbs r%d,%s", R(v), a);
    else if (t == 'b') em("ldb r%d,%s", R(v), a);
    else {
        em("mov r%d,%s", R(v), a);
        if (wide(t)) { mtext(m, 2, b, sizeof b); em("mov r%d,%s", v->reg + 1, b); }
    }
}
static void store_mem(v_t *v, char t, mem_t *m)
{
    char a[48], b[48];
    mtext(m, 0, a, sizeof a);
    if (t == 'c' || t == 'b') em("stb r%d,%s", R(v), a);
    else {
        em("st r%d,%s", R(v), a);
        if (wide(t)) { mtext(m, 2, b, sizeof b); em("st r%d,%s", v->reg + 1, b); }
    }
}

static const char *int_opname(int op, int sg)
{
    switch (op) {
    case '+': return "add"; case '-': return "sub"; case '&': return "and"; case '|': return "or"; case '^': return "xor";
    case 'l': return "shl"; case 'r': return sg ? "sar" : "shr";
    }
    return NULL;
}

/* the values a (and b) in the out area, a call of the run time routine, the result (a long) */
static v_t *call_helper(const char *name, v_t *a, v_t *b, int bwide)
{
    v_t *r;
    em("st r%d,[sp+0]", R(a)); em("st r%d,[sp+2]", a->reg + 1);
    if (bwide) { em("st r%d,[sp+4]", R(b)); em("st r%d,[sp+6]", b->reg + 1); if (out_words < 4) out_words = 4; }
    else { em("st r%d,[sp+4]", R(b)); if (out_words < 3) out_words = 3; }
    unlock_all();
    freev(a); freev(b);
    spill_all();
    em("call %s", name);
    r = newv(1);
    em("mov r%d,r0", R(r));
    em("mov r%d,r1", r->reg + 1);
    unlock_all();
    return r;
}

static int ispow2(long v) { return v > 0 && (v & (v - 1)) == 0; }
static int ilog2(long v) { int n = 0; while (v > 1) { v >>= 1; n++; } return n; }

static v_t *gen_arith(nd_t *n)
{
    int op = n->op;
    char t = n->t;
    nd_t *a = n->k[0], *b = n->k[1];
    v_t *va, *vb;
    src_t s;
    int sg = is_signed(t);
    if (wide(t)) {
        if (op == '+' || op == '-' || op == '&' || op == '|' || op == '^') {
            if ((op == '+' || op == '&' || op == '|' || op == '^') && simple_node(a) && !simple_node(b)) { nd_t *x = a; a = b; b = x; }
            va = gen(a);
            get_src(b, &s);
            R(va);
            if (op == '+') { em("add r%d,%s", va->reg, s.txt); em("adc r%d,%s", va->reg + 1, s.hi); }
            else if (op == '-') { em("sub r%d,%s", va->reg, s.txt); em("sbc r%d,%s", va->reg + 1, s.hi); }
            else { const char *o = int_opname(op, 0); em("%s r%d,%s", o, va->reg, s.txt); em("%s r%d,%s", o, va->reg + 1, s.hi); }
            src_done(&s);
            return va;
        }
        va = gen(a);
        vb = gen(b);
        switch (op) {
        case '*': return call_helper("___mulsi3", va, vb, 1);
        case '/': return call_helper(sg ? "___divsi3" : "___udivsi3", va, vb, 1);
        case '%': return call_helper(sg ? "___modsi3" : "___umodsi3", va, vb, 1);
        case 'l': return call_helper("___ashlsi3", va, vb, 0);
        default: return call_helper(sg ? "___ashrsi3" : "___lshrsi3", va, vb, 0);
        }
    }
    if ((op == '+' || op == '&' || op == '|' || op == '^' || op == '*') && simple_node(a) && !simple_node(b)) { nd_t *x = a; a = b; b = x; }
    if (op == '*' && b->op == 'K' && ispow2(b->v)) { op = 'l'; b = newnd(); b->op = 'K'; b->t = 'i'; b->v = ilog2(n->k[1]->op == 'K' && a == n->k[0] ? n->k[1]->v : n->k[0]->v); }
    if ((op == '/' || op == '%') && !sg && b->op == 'K' && ispow2(b->v)) {
        if (op == '/') { op = 'r'; b = newnd(); b->op = 'K'; b->t = 'i'; b->v = ilog2(n->k[1]->v); }
        else { op = '&'; b = newnd(); b->op = 'K'; b->t = 'u'; b->v = n->k[1]->v - 1; }
    }
    va = gen(a);
    if (op == '*' || op == '/' || op == '%') {
        vb = gen(b);
        R(va); R(vb);
        em("%s r%d,r%d", op == '*' ? "mul" : op == '/' ? (sg ? "div" : "divu") : (sg ? "mod" : "modu"), va->reg, vb->reg);
        freev(vb);
        unlock_all();
        return va;
    }
    get_src(b, &s);
    em("%s r%d,%s", int_opname(op, sg), R(va), s.txt);
    src_done(&s);
    return va;
}

static v_t *gen_conv(nd_t *n)
{
    char to = n->t, from = n->t2;
    v_t *c = gen(n->k[0]), *r;
    if (to == 'c') { em("sxt r%d", R(c)); unlock_all(); return c; }
    if (to == 'b') { em("zxt r%d", R(c)); unlock_all(); return c; }
    if (wide(to) && !wide(from)) {
        r = newv(1);
        em("mov r%d,r%d", R(r), R(c));
        if (from == 'u') em("mov r%d,#0", r->reg + 1);
        else { em("mov r%d,r%d", r->reg + 1, r->reg); em("sar r%d,#15", r->reg + 1); }
        freev(c); unlock_all();
        return r;
    }
    if (!wide(to) && wide(from)) {
        r = newv(0);
        em("mov r%d,r%d", R(r), R(c));
        freev(c); unlock_all();
        return r;
    }
    return c;
}

/* the node n as a node that holds the already computed value v (the address of an assignment is used twice) */
static nd_t *vnode(v_t *v, char t)
{
    nd_t *n = newnd();
    n->op = 'V'; n->t = t; n->v = v - vals;
    return n;
}
static nd_t *mknode(int op, char t, nd_t *a, nd_t *b)
{
    nd_t *n = newnd();
    n->op = op; n->t = t; n->k[0] = a; n->k[1] = b;
    return n;
}

/* the address of an lvalue made ready for a second use: simple addresses stay trees, others are computed into a register */
static nd_t *stable_addr(nd_t *a, v_t **hold)
{
    nd_t *x = a;
    *hold = NULL;
    while (x->op == '+' && x->k[1]->op == 'K') x = x->k[0];
    if (x->op == 'L' || x->op == 'P' || x->op == 'G') return a;
    *hold = gen(a);
    R(*hold); unlock_all();
    return vnode(*hold, 'u');
}

static v_t *gen_assign(nd_t *n, int need)
{
    nd_t *addr = n->k[0];
    char mt = n->t;
    v_t *vv, *hold;
    mem_t m;
    if (addr->op == '+' || addr->op == 'L' || addr->op == 'P' || addr->op == 'G') { }
    vv = gen(n->k[1]);
    R(vv);
    addr_opd(addr, &m);
    store_mem(vv, mt, &m);
    mem_done(&m);
    unlock_all();
    (void)hold;
    if (need && mt == 'c') { em("sxt r%d", vv->reg); }
    if (need && mt == 'b') { em("zxt r%d", vv->reg); }
    return vv;
}

/* a o= b */
static v_t *gen_compound(nd_t *n, int need)
{
    char mt = n->t, at = n->t2, vc = mt == 'c' || mt == 'b' ? 'i' : mt;
    nd_t *addr, *cur, *calc, *val = n->k[1];
    v_t *hold, *r;
    mem_t m;
    addr = stable_addr(n->k[0], &hold);
    cur = mknode('M', mt, addr, NULL);
    if (wide(at) && !wide(vc)) { cur = mknode('X', at, cur, NULL); cur->t2 = vc == 'u' ? 'u' : 'i'; }
    calc = mknode(n->o, at, cur, val);
    r = gen(calc);
    if (!wide(at) == 0 && !wide(vc)) { v_t *t = newv(0); em("mov r%d,r%d", R(t), R(r)); freev(r); r = t; }   /* (a long result: the low word) */
    addr_opd(addr, &m);
    store_mem(r, mt, &m);
    mem_done(&m);
    unlock_all();
    if (hold) freev(hold);
    if (need && mt == 'c') em("sxt r%d", r->reg);
    if (need && mt == 'b') em("zxt r%d", r->reg);
    return r;
}

/* ++a, a++ (the old value if need) */
static v_t *gen_incdec(nd_t *n, int need)
{
    char mt = n->t, vc = mt == 'c' || mt == 'b' ? 'i' : mt;
    nd_t *addr;
    v_t *hold, *cur, *old = NULL;
    mem_t m;
    addr = stable_addr(n->k[0], &hold);
    addr_opd(addr, &m);
    cur = newv(wide(vc));
    load_mem(cur, mt, &m);
    if (n->op == 'j' && need) {
        old = newv(wide(vc));
        em("mov r%d,r%d", R(old), R(cur));
        if (wide(vc)) em("mov r%d,r%d", old->reg + 1, cur->reg + 1);
    }
    R(cur);
    if (n->v >= 0) em("add r%d,#%ld", cur->reg, n->v); else em("sub r%d,#%ld", cur->reg, -n->v);
    if (wide(vc)) em(n->v >= 0 ? "adc r%d,#0" : "sbc r%d,#0", cur->reg + 1);
    store_mem(cur, mt, &m);
    mem_done(&m);
    unlock_all();
    if (hold) freev(hold);
    if (old) {
        freev(cur);
        return old;
    }
    if (need && mt == 'c') em("sxt r%d", cur->reg);
    if (need && mt == 'b') em("zxt r%d", cur->reg);
    return cur;
}

static v_t *gen_call(nd_t *n)
{
    nd_t *f = n->k[0], *a;
    v_t *h[16], *vf = NULL, *r;
    nd_t *an[16];
    int i, cnt = 0, words = 0, slot[16];
    for (a = n->k[1]; a; a = a->nx) {
        if (cnt == 16) { err("too many arguments"); break; }
        an[cnt] = a; h[cnt] = NULL; slot[cnt] = words;
        words += wide(vt_of(a)) ? 2 : 1;
        cnt++;
    }
    if (words > out_words) out_words = words;
    if (f->op != 'G') { vf = gen(f); R(vf); unlock_all(); }
    for (i = 0; i < cnt; i++) {
        if (simple_node(an[i])) continue;
        h[i] = gen(an[i]);
        R(h[i]); unlock_all();
    }
    for (i = 0; i < cnt; i++) {
        v_t *v = h[i] ? h[i] : gen(an[i]);
        em("st r%d,[sp+%d]", R(v), slot[i] * 2);
        if (v->wide) em("st r%d,[sp+%d]", v->reg + 1, slot[i] * 2 + 2);
        unlock_all();
        freev(v);
    }
    spill_all();
    if (vf) em("call r%d", R(vf));
    else if (f->v) em("call %s%s%ld", f->s, f->v < 0 ? "-" : "+", f->v < 0 ? -f->v : f->v);
    else em("call %s", f->s);
    unlock_all();
    if (vf) freev(vf);
    if (n->t == 'v') return NULL;
    r = newv(wide(n->t));
    em("mov r%d,r0", R(r));
    if (r->wide) em("mov r%d,r1", r->reg + 1);
    unlock_all();
    return r;
}

/* copy n bytes: the addresses are in da and sa; zero fill when sa is NULL */
static void copy_bytes(v_t *da, v_t *sa, long n)
{
    if (sa == NULL) {
        v_t *z = newv(0);
        long o;
        em("mov r%d,#0", R(z));
        if (n <= 32) {
            for (o = 0; o + 2 <= n; o += 2) em("st r%d,[r%d+%ld]", z->reg, R(da), o);
            if (n & 1) em("stb r%d,[r%d+%ld]", z->reg, R(da), n - 1);
        } else {
            v_t *c = newv(0);
            int l = newlab();
            em("mov r%d,#%ld", R(c), n / 2);
            emlabel(l);
            em("st r%d,[r%d]+", R(z), R(da));
            em("sub r%d,#1", c->reg);
            em("bne .M%d", l);
            if (n & 1) em("stb r%d,[r%d]", z->reg, R(da));
            freev(c);
        }
        freev(z);
        unlock_all();
        return;
    }
    {
        v_t *t = newv(0);
        long o;
        if (n <= 16) {
            for (o = 0; o + 2 <= n; o += 2) { em("mov r%d,[r%d+%ld]", R(t), R(sa), o); em("st r%d,[r%d+%ld]", t->reg, R(da), o); }
            if (n & 1) { em("ldb r%d,[r%d+%ld]", R(t), R(sa), n - 1); em("stb r%d,[r%d+%ld]", t->reg, R(da), n - 1); }
        } else {
            v_t *c = newv(0), *d2 = newv(0), *s2 = newv(0);
            int l = newlab();
            em("mov r%d,r%d", R(d2), R(da)); em("mov r%d,r%d", R(s2), R(sa));
            em("mov r%d,#%ld", R(c), n / 2);
            emlabel(l);
            em("mov r%d,[r%d]+", R(t), s2->reg);
            em("st r%d,[r%d]+", t->reg, d2->reg);
            em("sub r%d,#1", c->reg);
            em("bne .M%d", l);
            if (n & 1) { em("ldb r%d,[r%d]", t->reg, s2->reg); em("stb r%d,[r%d]", t->reg, d2->reg); }
            freev(c); freev(d2); freev(s2);
        }
        freev(t);
        unlock_all();
    }
}

static v_t *gen2(nd_t *n, int need)
{
    v_t *v, *w;
    switch (n->op) {
    case 'V': return &vals[n->v];
    case 'K': v = newv(wide(n->t)); load_const(v, n); unlock_all(); return v;
    case 'G':
        v = newv(0);
        if (n->v) em("mov r%d,#%s%s%ld", R(v), n->s, n->v < 0 ? "-" : "+", n->v < 0 ? -n->v : n->v); else em("mov r%d,#%s", R(v), n->s);
        unlock_all();
        return v;
    case 'L': case 'P':
        v = newv(0);
        em("lea r%d,[sp+@%c%ld]", R(v), n->op, n->v);
        unlock_all();
        return v;
    case 'M': {
        mem_t m;
        addr_opd(n->k[0], &m);
        if (m.kind == 3 && !m.keep && !wide(n->t) && m.v->active) { v = m.v; load_mem(v, n->t, &m); unlock_all(); return v; }   /* the register of the address takes the value */
        v = newv(wide(n->t));
        load_mem(v, n->t, &m);
        mem_done(&m);
        unlock_all();
        return v;
    }
    case 'A': return gen_assign(n, need);
    case 'a': return gen_compound(n, need);
    case 'i': case 'j': return gen_incdec(n, need);
    case 'n': case '~': {
        v = gen(n->k[0]);
        R(v);
        if (n->op == '~') { em("not r%d", v->reg); if (v->wide) em("not r%d", v->reg + 1); }
        else if (!v->wide) em("neg r%d", v->reg);
        else { em("not r%d", v->reg); em("not r%d", v->reg + 1); em("add r%d,#1", v->reg); em("adc r%d,#0", v->reg + 1); }
        unlock_all();
        return v;
    }
    case 'X': return gen_conv(n);
    case 'C': return gen_call(n);
    case ',': gen_void(n->k[0]); return gen(n->k[1]);
    case '?': {
        int lf = newlab(), le = newlab();
        char l1[16];
        spill_all();
        a9_snprintf(l1, sizeof l1, ".M%d", lf);
        branch_if(n->k[0], l1, 0);
        v = gen(n->k[1]);
        em("mov r0,r%d", R(v)); if (v->wide) em("mov r1,r%d", v->reg + 1);
        freev(v); unlock_all();
        em("bra .M%d", le);
        emlabel(lf);
        v = gen(n->k[2]);
        em("mov r0,r%d", R(v)); if (v->wide) em("mov r1,r%d", v->reg + 1);
        freev(v); unlock_all();
        emlabel(le);
        v = newv(wide(n->t));
        em("mov r%d,r0", R(v)); if (v->wide) em("mov r%d,r1", v->reg + 1);
        unlock_all();
        return v;
    }
    case 'Q': case 'W': {
        v_t *d = gen(n->k[0]), *s = NULL;
        R(d);
        if (n->op == 'Q') { s = gen(n->k[1]); R(s); }
        copy_bytes(d, s, n->v);
        if (s) freev(s);
        return d;
    }
    case '!': case 'Y': case 'Z': goto boolean;
    default:
        if (is_cmp(n->op)) {
            const char *cc;
        boolean:
            if (n->op != '!' && n->op != 'Y' && n->op != 'Z') {
                cc = gen_compare(n);
                v = newv(0);
                em("set%s r%d", cc, R(v));
                unlock_all();
                return v;
            } else {
                int lf = newlab(), le = newlab();
                char l1[16];
                spill_all();
                a9_snprintf(l1, sizeof l1, ".M%d", lf);
                branch_if(n, l1, 0);
                v = newv(0);
                em("mov r%d,#1", R(v));
                em("bra .M%d", le);
                emlabel(lf);
                em("mov r%d,#0", v->reg);
                emlabel(le);
                unlock_all();
                return v;
            }
        }
        w = gen_arith(n);
        return w;
    }
}
static v_t *gen(nd_t *n) { return gen2(n, 1); }
static void gen_void(nd_t *n)
{
    v_t *v;
    if (n->op == 'V' || n->op == 'K') return;
    v = gen2(n, 0);
    if (v) freev(v);
    unlock_all();
}

/* jump to the label when the value of the tree is non-zero (sense 1) or zero (sense 0) */
static void branch_if(nd_t *n, const char *label, int sense)
{
    char l1[16];
    switch (n->op) {
    case 'K':
        if ((n->v != 0) == (sense != 0)) em("bra %s", label);
        return;
    case '!':
        branch_if(n->k[0], label, !sense);
        return;
    case 'Y':
        if (!sense) { branch_if(n->k[0], label, 0); branch_if(n->k[1], label, 0); }
        else { a9_snprintf(l1, sizeof l1, ".M%d", newlab()); branch_if(n->k[0], l1, 0); branch_if(n->k[1], label, 1); fputs(l1, fb); fputs(":\n", fb); }
        return;
    case 'Z':
        if (sense) { branch_if(n->k[0], label, 1); branch_if(n->k[1], label, 1); }
        else { a9_snprintf(l1, sizeof l1, ".M%d", newlab()); branch_if(n->k[0], l1, 1); branch_if(n->k[1], label, 0); fputs(l1, fb); fputs(":\n", fb); }
        return;
    }
    if (is_cmp(n->op)) {
        const char *cc = gen_compare(n);
        em("b%s %s", sense ? cc : ccinv(cc), label);
        return;
    }
    {
        v_t *v = gen(n);
        R(v);
        if (v->wide) em("or r%d,r%d", v->reg, v->reg + 1); else em("cmp r%d,#0", v->reg);
        freev(v);
        unlock_all();
        em("b%s %s", sense ? "ne" : "eq", label);
    }
}

/* ============================================================== statements and functions */
static char fname[60]; static int fglobal, in_func, retn;

static void begin_function(const char *name, int global)
{
    a9_snprintf(fname, sizeof fname, "%s", name);
    fglobal = global; in_func = 1;
    out_words = 0; tmp_top = tmp_max = 0;
    fb = fopen(fbname, "w");
    if (!fb) { fputs("cg: cannot write the temporary file\n", stderr); exit(1); }
}

static void end_function(long locsize)
{
    long loc = (locsize + 1) & ~1L, tmp = (tmp_max + 1) & ~1L, out = out_words * 2L, frame = out + loc + tmp;
    FILE *r;
    char l[300];
    em("@RET");
    fclose(fb);
    r = fopen(fbname, "r");
    if (!r) { fputs("cg: cannot read the temporary file\n", stderr); exit(1); }
    fputs("\t.text\n", outf);
    if (fglobal) { fputs("\t.global ", outf); fputs(fname, outf); fputc('\n', outf); }
    fputs(fname, outf); fputs(":\n", outf);
    if (frame) { a9_snprintf(l, sizeof l, "\tsub sp,#%ld\n", frame); fputs(l, outf); }
    while (fgets(l, sizeof l, r)) {
        char *p = l;
        if (!strncmp(l, "\t@RET", 5)) {
            if (frame) { char m[40]; a9_snprintf(m, sizeof m, "\tadd sp,#%ld\n", frame); fputs(m, outf); }
            fputs("\tret\n", outf);
            continue;
        }
        while (*p) {
            if (*p == '@' && (p[1] == 'L' || p[1] == 'P' || p[1] == 'T') && isdigit((unsigned char)p[2])) {
                char kind = p[1];
                long v = 0, base;
                char m[16];
                p += 2;
                while (isdigit((unsigned char)*p)) v = v * 10 + *p++ - '0';
                base = kind == 'L' ? out : kind == 'T' ? out + loc : frame + 2;
                a9_snprintf(m, sizeof m, "%ld", base + v);
                fputs(m, outf);
                continue;
            }
            fputc(*p++, outf);
        }
    }
    fclose(r);
    remove(fbname);
    in_func = 0;
}

static void statement(void)
{
    char op = buf[0];
    char *lab;
    nd_t *t;
    nnodes = 0; strpool_n = 0;
    ip = buf + 1;
    switch (op) {
    case 'F': {
        char *nm = token();
        begin_function(nm, atoi(token()));
        return;
    }
    case 'E': end_function(atol(token())); return;
    case 'S': {
        char *p = buf + 1;
        if (*p == ' ') p++;
        fputs(p, outf);
        if (!strchr(p, '\n')) fputc('\n', outf);
        return;
    }
    case 'D': { char *l = token(); fputs(l, fb); fputs(":\n", fb); return; }
    case 'J': em("bra %s", token()); return;
    case 'X':
        t = parse();
        gen_void(t);
        break;
    case 'R':
        while (*ip == ' ') ip++;
        if (*ip && *ip != '\n') {
            v_t *v;
            t = parse();
            v = gen(t);
            if (v) {
                em("mov r0,r%d", R(v));
                if (v->wide) em("mov r1,r%d", v->reg + 1);
                freev(v); unlock_all();
            }
        }
        em("@RET");
        break;
    case 'T': case 'U':
        t = parse();
        lab = token();
        branch_if(t, lab, op == 'T');
        break;
    default:
        err("unknown statement %c", op);
        return;
    }
    {   /* every value must be gone */
        int i;
        for (i = 0; i < NV; i++) if (vals[i].active) { freev(&vals[i]); }
        unlock_all();
        tmp_top = 0;
    }
}

int main(int argc, char **argv)
{
    a9_args(&argc, &argv);
    const char *input = NULL, *outp = NULL;
    int i;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) outp = argv[++i];
        else if (argv[i][0] == '-' && argv[i][1]) { fputs("usage: cg [-o out.s] file.ir\n", stderr); return 1; }
        else input = argv[i];
    }
    if (!input) { fputs("usage: cg [-o out.s] file.ir\n", stderr); return 1; }
    inf = fopen(input, "r");
    if (!inf) { fputs("cg: cannot read the input\n", stderr); return 1; }
    outf = outp ? fopen(outp, "w") : stdout;
    if (!outf) { fputs("cg: cannot write the output\n", stderr); return 1; }
    {   /* the temporary file: the output name with another extension */
        const char *base = outp ? outp : input;
        const char *sl = strrchr(base, '/'), *dot = strrchr(sl ? sl : base, '.');
        int len = dot ? (int)(dot - base) : (int)strlen(base);
        a9_snprintf(fbname, sizeof fbname, "%.*s.tmf", len, base);
    }
    fputs("; generated by cg (the C compiler of MK09)\n", outf);
    while (fgets(buf, sizeof buf, inf)) {
        lineno++;
        if (strlen(buf) == sizeof buf - 1 && !strchr(buf, '\n')) { err("line too long"); while (fgets(buf, sizeof buf, inf) && !strchr(buf, '\n')) ; continue; }
        if (buf[0] == '\n' || !buf[0]) continue;
        statement();
    }
    if (outp) fclose(outf);
    return nerr ? 1 : 0;
}
