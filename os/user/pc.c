/* ============================================================
 * YSD9000_poc  os/user/pc.c
 * Version : 0.1.0
 * Date    : 2026-12-26
 * History :
 *   0.1.0  2026-12-26  Stage 1: the run time, the output file, writeln of strings and constant integers.
 *   0.1.0  2026-12-26  Stages 2 and 3: the whole language of mk09/dev/pas1.c.
 * ============================================================ */
/* pc : the Pascal compiler of SORA (docs/PASC.md).  One pass: the source is read and the machine code is written at once; the output
 * is a YXE file made of the run time (/lib/pasrt.bin, tools/mkpasrt.py) and the code of the program.  The lexer, the types, the
 * symbols and the parser follow mk09/dev/pas1.c (the language is the same, docs/PASCAL.md); an expression becomes a tree, and the
 * trees of one statement become code.
 * Code: a value is computed in r0 (longint: r0 low, r1 high), the second operand in r2 (r3); values in work are on the stack.
 * A procedure: sub sp,#frame at the start; the locals are at [sp+o], the parameters at [sp+frame+2+o] (pushed from the last to the
 * first; the static link of a nested procedure is the first); a procedure with nested procedures keeps everything in its locals.
 * The same source is built for the PC (-DPC_HOST, for the tests):  pc [-r pasrt.bin] file.pas
 * On SORA:  run pc   (it asks for the name of the source) */
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "ysd_isa.h"
#ifdef PC_HOST
typedef unsigned short u16;
#else
#include "ysdos.h"
typedef unsigned int u16;
#endif

#define RT_FILE "/lib/pasrt.bin"
#define TEXT_BASE 0x1000u
#define DATA_BASE 0xA000u
#define DATA_END 0xD000u                            /* __heap_limit (os/ld/pasrt.ld) */
#define EXEC_MAX 0x8E00L                            /* the largest program file that SORA loads (pm.c) */
#define RT_VERSION 1
enum { R_WS, R_WC, R_WB, R_WL, R_WI, R_NL, R_ABS, R_ABSL, R_HALT, R_EOF, R_EOLN, R_RC, R_RL, R_RI, R_RNL, R_NEW, R_DISPOSE, R_MULL, R_DIVL, R_MODL, NRT };
static u16 rt_addr[NRT];
#define SP 15

static void quit(int code);
static void say(const char *s)
{
#ifdef PC_HOST
    fputs(s, stdout);
#else
    while (*s) putchar(*s++);
    ysd_flush();
#endif
}

/* ================================================================ files (by name: the file server of SORA has no handles) */
#ifdef PC_HOST
static int f_read(const char *path, long off, void *buf, int n)
{
    FILE *f = fopen(path, "rb");
    int r;
    if (!f) return -1;
    fseek(f, off, SEEK_SET); r = (int)fread(buf, 1, n, f); fclose(f);
    return r;
}
static int f_create(const char *path) { FILE *f = fopen(path, "wb"); if (!f) return -1; fclose(f); return 0; }
static int f_write(const char *path, long off, const void *buf, int n)
{
    FILE *f = fopen(path, "r+b");
    int r;
    if (!f) return -1;
    fseek(f, off, SEEK_SET); r = (int)fwrite(buf, 1, n, f); fclose(f);
    return r;
}
static void f_remove(const char *path) { remove(path); }
#else
static int f_read(const char *path, long off, void *buf, int n) { return ysd_fs_read(path, (unsigned long)off, buf, (unsigned)n); }
static int f_create(const char *path)
{
    int r = ysd_fs_create(path, FS_TYPE_FILE);
    if (r == FS_EEXIST) r = ysd_fs_trunc(path, 0);
    return r < 0 ? -1 : 0;
}
static int f_write(const char *path, long off, const void *buf, int n) { return ysd_fs_write(path, (unsigned long)off, buf, (unsigned)n); }
static void f_remove(const char *path) { ysd_fs_unlink(path); }
#endif

/* ================================================================ errors */
static char src[64], outp[64];
static int cur_line = 1, nerr, outmade;
static void say_num(unsigned v)
{
    char t[8];
    int n = 7;
    t[7] = 0;
    do t[--n] = '0' + v % 10; while (v /= 10);
    say(t + n);
}
static void die2(const char *a, const char *b)
{
    say(a); say(b); say("\n");
    quit(1);
}
static void err2(const char *a, const char *b)         /* "file:line: error: ab" */
{
    say(src); say(":"); say_num(cur_line); say(": error: "); say(a); say(b); say("\n");
    if (++nerr >= 10) die2("too many errors", "");
}
static void err(const char *a) { err2(a, ""); }
static void fatal(const char *a) { err(a); quit(1); }

/* ================================================================ memory: blocks that are never freed, and those of one statement */
typedef struct blk { struct blk *next; } blk_t;
typedef struct { blk_t *head; char *cur; unsigned left; } pool_t;
static pool_t perm, tmpp;
static void *palloc(pool_t *p, unsigned n)
{
    char *r;
    n = (n + 1) & ~1u;
    if (n > p->left) {
        unsigned sz = n > 1000 ? n : 1000;
        blk_t *b = malloc(sizeof(blk_t) + sz);
        if (!b) die2("pc: out of memory", "");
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
    p->cur = 0; p->left = 0;
}
static char *pstr(pool_t *p, const char *s) { return strcpy(palloc(p, strlen(s) + 1), s); }

/* ================================================================ output */
#define OBUF 1024
static unsigned char obuf[OBUF];
static unsigned on;                                    /* bytes in obuf */
static long ofs;                                       /* the file offset of obuf[0] */

static void flush(void)
{
    if (on && f_write(outp, ofs, obuf, on) != (int)on) die2("pc: cannot write ", outp);
    ofs += on; on = 0;
}
static void putb(unsigned c)
{
    obuf[on++] = (unsigned char)c;
    if (on == OBUF) flush();
}
static void putw_(unsigned w) { putb(w & 255); putb(w >> 8); }
static unsigned here(void) { return (unsigned)(TEXT_BASE + (ofs + on) - 16); }     /* the address of the next byte (16: the YXE header) */
static void patch(long off, unsigned w)                /* a word at the file offset off */
{
    unsigned char b[2];
    b[0] = w & 255; b[1] = w >> 8;
    if (off >= ofs) { obuf[off - ofs] = b[0]; obuf[off - ofs + 1] = b[1]; return; }
    if (f_write(outp, off, b, 2) != 2) die2("pc: cannot write ", outp);
}
static void patch_to(long off, unsigned addr) { patch(off, addr); }
static void patch_here(long off) { patch(off, here()); }

/* ---- instructions (docs/ISA.md) */
static int depth;                                      /* bytes pushed above the locals */
static void ins(int op, int a, int b, int x) { putw_(I_ENC(op, a, b, x)); }
static void alu(int op, int a, int b) { ins(op, a, b, M_REG); }
static void alui(int op, int r, unsigned v) { ins(op, r, 0, M_IMM16); putw_(v); }
static void mov_imm(int r, unsigned v) { alui(OP_MOV, r, v); }
static void push(int r) { ins(OP_ST, r, SP, M_PREDEC); depth += 2; }
static void pop(int r) { ins(OP_MOV, r, SP, M_POSTINC); depth -= 2; }
static void drop(unsigned n) { if (n) alui(OP_ADD, SP, n); depth -= n; }
static void call_abs(unsigned a) { ins(OP_CALL, CC_AL, 0, M_IMM16); putw_(a); }
static void rtcall(int f, int nbytes) { call_abs(rt_addr[f]); drop(nbytes); }
static long jump(void) { ins(OP_JMP, CC_AL, 0, M_IMM16); putw_(0); return ofs + on - 2; }    /* -> the place of the address */
static void jump_to(unsigned a) { ins(OP_JMP, CC_AL, 0, M_IMM16); putw_(a); }
static void ret(void) { ins(OP_SYS, CTL_RET, 0, SYS_CTL); }
static int inverse(int cc) { return ((cc - 1) ^ 1) + 1; }                                    /* eq-ne, cs-cc, ..., gt-le are pairs from 1 */
static long branch(int cc) { putw_(I_ENC_BCC(inverse(cc), 2)); return jump(); }              /* jump if cc (any distance) */
static void load(int r, int size, int sgn, int base, unsigned off, int mode)
{
    ins(size == 1 ? (sgn ? OP_LDBS : OP_LDB) : OP_MOV, r, base, mode);
    if (mode == M_IDX || mode == M_ABS) putw_(off);
}
static void store_op(int r, int size, int base, unsigned off, int mode)
{
    ins(size == 1 ? OP_STB : OP_ST, r, base, mode);
    if (mode == M_IDX || mode == M_ABS) putw_(off);
}

/* ================================================================ lexer (mk09/dev/pas1.c) */
enum {
    T_EOF = 0, T_ID = 256, T_NUM, T_STR, T_ASSIGN, T_DOTDOT, T_LE, T_GE, T_NE,
    K_AND, K_ARRAY, K_BEGIN, K_CASE, K_CONST, K_DIV, K_DO, K_DOWNTO, K_ELSE, K_END, K_FOR, K_FORWARD, K_FUNCTION, K_IF, K_MOD, K_NIL, K_NOT, K_OF, K_OR,
    K_OTHERWISE, K_PACKED, K_PROCEDURE, K_PROGRAM, K_RECORD, K_REPEAT, K_THEN, K_TO, K_TYPE, K_UNTIL, K_VAR, K_WHILE, K_XOR
};
static const char *const kwnames[] = {
    "and", "array", "begin", "case", "const", "div", "do", "downto", "else", "end", "for", "forward", "function", "if", "mod", "nil", "not", "of", "or",
    "otherwise", "packed", "procedure", "program", "record", "repeat", "then", "to", "type", "until", "var", "while", "xor", 0
};
static int tk;                                     /* the current token */
static long tv;                                    /* its value (a number) */
static char tname[34];                             /* an identifier (lower case) */
static char tstr[258]; static int tslen;           /* a string */
static int ch, ch2;                                /* the next characters */
static unsigned char sbuf[256]; static int sn, sp_;
static long spos;

static int rd(void)
{
    int c;
    if (sp_ == sn) {
        sn = f_read(src, spos, sbuf, sizeof sbuf);
        sp_ = 0;
        if (sn <= 0) { sn = 0; return -1; }
        spos += sn;
    }
    c = sbuf[sp_++];
    if (c == '\n') cur_line++;
    return c;
}
static void adv(void) { ch = ch2; ch2 = rd(); }
static int isalpha_(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
static int isdigit_(int c) { return c >= '0' && c <= '9'; }
static int hexv(int c) { return isdigit_(c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static void next(void)
{
    for (;;) {
        while (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') adv();
        if (ch == '{') { while (ch != '}' && ch >= 0) adv(); if (ch < 0) fatal("a comment is not closed"); adv(); continue; }
        if (ch == '(' && ch2 == '*') {
            adv(); adv();
            while (!(ch == '*' && ch2 == ')') && ch >= 0) adv();
            if (ch < 0) fatal("a comment is not closed");
            adv(); adv();
            continue;
        }
        break;
    }
    if (ch < 0) { tk = T_EOF; return; }
    if (isalpha_(ch)) {
        int n = 0, i;
        while (isalpha_(ch) || isdigit_(ch)) { if (n < 32) tname[n++] = ch >= 'A' && ch <= 'Z' ? ch + 32 : ch; adv(); }
        tname[n] = 0;
        tk = T_ID;
        for (i = 0; kwnames[i]; i++) if (!strcmp(kwnames[i], tname)) { tk = K_AND + i; break; }
        return;
    }
    if (isdigit_(ch) || ch == '$') {
        long v = 0;
        int base = 10, d;
        if (ch == '$') { base = 16; adv(); }
        while ((d = hexv(ch)) >= 0 && d < base) {
            if (v > (2147483647L - d) / base) fatal("the number is too big");
            v = v * base + d; adv();
        }
        tk = T_NUM; tv = v;
        return;
    }
    if (ch == '\'') {
        int n = 0;
        adv();
        for (;;) {
            if (ch < 0 || ch == '\n') fatal("a string is not closed");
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
static int accept(int t) { if (tk == t) { next(); return 1; } return 0; }
static void expect(int t, const char *what) { if (!accept(t)) err2(what, " expected"); }

/* ================================================================ types and symbols (pas1.c) */
typedef struct sym sym_t;
typedef struct ty {
    char k;                 /* i integer, l longint, c char, B boolean, e enumeration, s subrange, a array, r record, p pointer, n nil */
    char ir;                /* the letter of the stored scalar (c b i l u), 0 for an array or a record */
    int size;
    long lo, hi;            /* the range (ordinal types, index of an array) */
    struct ty *base;        /* the base of a subrange, the element of an array, the object of a pointer */
    sym_t *fields;          /* a record */
    char *fwd;              /* a pointer to a type that is not declared yet */
} ty_t;
typedef struct fix { struct fix *next; long at; } fix_t;       /* a call of a procedure whose address is not known yet */
struct sym {
    sym_t *next;            /* the scope list */
    sym_t *pnext;           /* the next formal parameter of a procedure; the next field of a record */
    char *name;
    char k;                 /* c constant, t type, v variable, p procedure, f function, F field */
    char where;             /* variable: g global, l local (in the frame), p parameter */
    char byref, fwdp;       /* var parameter; a forward procedure waiting for its body */
    char copied;            /* a parameter that is copied into the frame by the first statements */
    int poff;               /* the offset of a parameter */
    ty_t *t;                /* the type (of a function: the type of the result) */
    long v;                 /* constant value; offset; address of a global */
    char *str;              /* a string constant */
    int level;              /* the level of the procedure that owns a variable / of a procedure */
    unsigned addr;          /* a procedure: its code */
    fix_t *fix;
    sym_t *formals;         /* a procedure */
    int nformals;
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
    return 0;
}
static int is_ord(const ty_t *t) { return t->k == 'i' || t->k == 'l' || t->k == 'c' || t->k == 'B' || t->k == 'e' || t->k == 's'; }
static int is_scalar(const ty_t *t) { return t->ir != 0; }
static const ty_t *root(const ty_t *t) { while (t->k == 's') t = t->base; return t; }
static int is_long(const ty_t *t) { return root(t)->k == 'l'; }
static int is_intlike(const ty_t *t) { return root(t)->k == 'i' || root(t)->k == 'l'; }
static int is_bool(const ty_t *t) { return root(t)->k == 'B'; }
static int is_char(const ty_t *t) { return root(t)->k == 'c'; }
static int is_ptr(const ty_t *t) { return t->k == 'p' || t->k == 'n'; }
static int compat(const ty_t *a, const ty_t *b)       /* may values of these simple types be assigned or compared */
{
    if (is_intlike(a) && is_intlike(b)) return 1;
    return root(a) == root(b);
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
    return t;
}
static ty_t *str_type(int n)
{
    ty_t *t = new_ty('a', 0, n);
    t->base = &ty_char;
    t->lo = 1; t->hi = n;
    return t;
}

/* ================================================================ expressions: trees */
enum { N_CONST, N_GADDR, N_LADDR, N_PADDR, N_LOAD, N_ADD, N_INDEX, N_BIN, N_NOT, N_NEG, N_SXL, N_TRL, N_CALL, N_RT, N_SQR };
typedef struct ex {
    ty_t *t;
    char op, lv, cst, wide;         /* lv: the tree is the address of a variable; wide: the value is 32 bit */
    int o;                          /* N_BIN: the operator; N_LOAD: the size; N_RT: the function; N_INDEX: the size of an element */
    long v;                         /* the constant, the offset, the address */
    struct ex *a, *b;
    struct ex *next;                /* the next argument */
    sym_t *p;                       /* N_CALL */
} ex_t;

static ex_t *node(int op, ty_t *t, ex_t *a, ex_t *b)
{
    ex_t *e = palloc(&tmpp, sizeof(ex_t));
    e->op = op; e->t = t; e->a = a; e->b = b;
    e->wide = is_long(t);
    return e;
}
static ex_t *mk_const(ty_t *t, long v)
{
    ex_t *e = node(N_CONST, t, 0, 0);
    e->cst = 1; e->v = v;
    return e;
}

/* the variables of the procedure that is compiled */
typedef struct {
    int level;              /* 0: the program */
    int loff;               /* bytes of the frame */
    int nested;             /* has nested procedures: all the variables are in the frame */
    sym_t *proc;            /* the procedure (0 for the program) */
    int res;                /* the offset of the result of a function */
} ctx_t;
static ctx_t *cx;
static unsigned gsize;                                /* bytes of the global variables */
static unsigned gbase;                                /* their address */

static int alloc_local(int size)
{
    int o = cx->loff;
    cx->loff += (size + 1) & ~1;
    if (cx->loff > 3000) fatal("too many local variables");
    return o;
}
static ex_t *load_of(ex_t *addr, int size, int sgn)
{
    ex_t *e = node(N_LOAD, sgn ? &ty_int : &ty_char, addr, 0);
    e->o = size; e->wide = size == 4;
    return e;
}
/* the address of the frame of the procedure of level k (< the current level): the static links */
static ex_t *frame_base(int k)
{
    ex_t *s, *l;
    int lev;
    if (k == cx->level) { s = node(N_LADDR, &ty_int, 0, 0); return s; }
    l = node(cx->nested ? N_LADDR : N_PADDR, &ty_int, 0, 0);      /* (the static link: the first parameter, or its copy at local 0) */
    s = load_of(l, 2, 1);
    for (lev = cx->level - 1; lev > k; lev--) s = load_of(s, 2, 1);
    return s;
}
static ex_t *addr_plus(ex_t *a, long off)
{
    if (!off) return a;
    if (a->op == N_GADDR || a->op == N_LADDR || a->op == N_PADDR || a->op == N_ADD) { a->v += off; return a; }
    a = node(N_ADD, &ty_int, a, 0);
    a->v = off;
    return a;
}
static ex_t *var_ref(sym_t *s)
{
    ex_t *a;
    if (s->where == 'g') { a = node(N_GADDR, &ty_int, 0, 0); a->v = s->v; }
    else if (s->level == cx->level) { a = node(s->where == 'p' ? N_PADDR : N_LADDR, &ty_int, 0, 0); a->v = s->v; }
    else a = addr_plus(frame_base(s->level), s->v);
    if (s->byref) a = load_of(a, 2, 1);
    a->t = s->t; a->lv = 1; a->wide = 0;
    return a;
}
static ex_t *rvalue(ex_t *e)                           /* the value of a variable */
{
    if (e->lv && is_scalar(e->t)) {
        ty_t *t = e->t;
        ex_t *l;
        e->lv = 0;
        l = node(N_LOAD, t, e, 0);
        l->o = t->size;
        if (t->ir == 'c') l->v = 1;                    /* sign extend */
        return l;
    }
    return e;
}
static ex_t *to_long(ex_t *e)
{
    if (is_long(e->t) || e->wide) return e;
    if (e->cst) return mk_const(&ty_long, e->v);
    return node(N_SXL, &ty_long, e, 0);
}
static ex_t *to_int(ex_t *e, ty_t *t)
{
    if (!is_long(e->t)) return e;
    if (e->cst) return mk_const(t, (long)(short)e->v);
    return node(N_TRL, t, e, 0);
}
/* a value for a variable (or a parameter) of the type t */
static ex_t *coerce(ex_t *e, ty_t *t, const char *what)
{
    e = rvalue(e);
    if (t->k == 'p') {
        if (e->t->k == 'n') return e;
        if (e->t->k == 'p' && (e->t->base == t->base || !e->t->base || !t->base)) return e;
        err2(what, ": a pointer of another type");
        return e;
    }
    if (!is_scalar(t) || !is_scalar(e->t) || is_ptr(e->t) || !compat(t, e->t)) { err2(what, ": the types do not fit"); return e; }
    if (is_long(t)) return to_long(e);
    return to_int(e, &ty_int);
}

static ex_t *expr(void);
static ex_t *call_proc(sym_t *p);
static ex_t *designator(sym_t *s);

static void string_lit(const char *s, int n)          /* the bytes in the code, jumped over */
{
    int i;
    for (i = 0; i < n; i++) putb((unsigned char)s[i]);
    if (n & 1) putb(0);
}
static ex_t *string_ref(const char *s, int n)
{
    long over = jump();
    ex_t *e = node(N_GADDR, str_type(n), 0, 0);
    e->v = here(); e->lv = 1; e->wide = 0;
    string_lit(s, n);
    patch_here(over);
    return e;
}

static int is_rel(int op) { return op == '=' || op == T_NE || op == '<' || op == '>' || op == T_LE || op == T_GE; }
static ex_t *bin(int op, ty_t *t, ex_t *a, ex_t *b)
{
    ex_t *e = node(N_BIN, t, a, b);
    e->o = op;
    return e;
}
static long fold(int op, long x, long y)
{
    switch (op) {
    case '=': return x == y;
    case T_NE: return x != y;
    case '<': return x < y;
    case '>': return x > y;
    case T_LE: return x <= y;
    case T_GE: return x >= y;
    case K_AND: return x & y;
    case K_OR: return x | y;
    case K_XOR: return x ^ y;
    case '+': return x + y;
    case '-': return x - y;
    case '*': return x * y;
    }
    if (!y) { err("division by zero"); y = 1; }
    return op == K_DIV ? x / y : x % y;
}
static ex_t *binary(int op, ex_t *a, ex_t *b)
{
    int l;
    a = rvalue(a); b = rvalue(b);
    if (is_rel(op)) {
        if (is_ptr(a->t) || is_ptr(b->t)) {
            if (!(is_ptr(a->t) && is_ptr(b->t)) || (op != '=' && op != T_NE)) err("pointers can only be compared with = and <>");
            return bin(op, &ty_bool, a, b);
        }
        if (!is_scalar(a->t) || !is_scalar(b->t)) { err("these values cannot be compared"); return mk_const(&ty_bool, 0); }
        if (a->cst && b->cst) return mk_const(&ty_bool, fold(op, a->v, b->v));
        if (!compat(a->t, b->t)) err("these values cannot be compared (the types do not fit)");
        if (is_long(a->t) || is_long(b->t)) { a = to_long(a); b = to_long(b); }
        return bin(op, &ty_bool, a, b);
    }
    if ((op == K_AND || op == K_OR || op == K_XOR) && is_bool(a->t) && is_bool(b->t)) {
        if (a->cst && b->cst) return mk_const(&ty_bool, fold(op, a->v, b->v));
        return bin(op, &ty_bool, a, b);
    }
    if (!is_intlike(a->t) || !is_intlike(b->t)) { err("an integer is needed here"); return mk_const(&ty_int, 0); }
    l = is_long(a->t) || is_long(b->t);
    if (a->cst && b->cst) {
        long r = fold(op, a->v, b->v);
        return mk_const(l || r > 32767 || r < -32768 ? &ty_long : &ty_int, r);
    }
    if (l) { a = to_long(a); b = to_long(b); }
    return bin(op, l ? &ty_long : &ty_int, a, b);
}

static ex_t *rtfunc(int f, ty_t *t, ex_t *arg)
{
    ex_t *e = node(N_RT, t, arg, 0);
    e->o = f;
    return e;
}
static int is_stdf(const char *nm)
{
    static const char *const names[] = { "abs", "sqr", "odd", "ord", "chr", "succ", "pred", "eof", "eoln", 0 };
    int i;
    for (i = 0; names[i]; i++) if (!strcmp(nm, names[i])) return 1;
    return 0;
}
static ex_t *std_function(const char *nm)
{
    ex_t *a;
    int up;
    if (!strcmp(nm, "eof") || !strcmp(nm, "eoln")) {
        if (accept('(')) { if (tk != ')') expr(); expect(')', ")"); }
        return rtfunc(nm[2] == 'f' ? R_EOF : R_EOLN, &ty_bool, 0);
    }
    expect('(', "(");
    a = rvalue(expr());
    expect(')', ")");
    if (!strcmp(nm, "ord")) {
        if (!is_ord(a->t)) { err("ord needs an ordinal value"); return a; }
        a->t = is_long(a->t) ? &ty_long : &ty_int;
        return a;
    }
    if (!strcmp(nm, "succ") || !strcmp(nm, "pred")) {
        up = nm[0] == 's';
        if (!is_ord(a->t)) { err2(nm, " needs an ordinal value"); return a; }
        if (a->cst) return mk_const(a->t, a->v + (up ? 1 : -1));
        return bin(up ? '+' : '-', a->t, a, mk_const(is_long(a->t) ? &ty_long : &ty_int, 1));
    }
    if (!is_intlike(a->t)) { err2(nm, " needs an integer"); return a; }
    if (!strcmp(nm, "abs")) {
        if (a->cst) return mk_const(a->t, a->v < 0 ? -a->v : a->v);
        return rtfunc(is_long(a->t) ? R_ABSL : R_ABS, is_long(a->t) ? &ty_long : &ty_int, a);
    }
    if (!strcmp(nm, "sqr")) {
        if (a->cst) return mk_const(&ty_int, a->v * a->v);
        return node(N_SQR, is_long(a->t) ? &ty_long : &ty_int, a, 0);
    }
    if (!strcmp(nm, "odd")) {
        a = to_int(a, &ty_int);
        if (a->cst) return mk_const(&ty_bool, a->v & 1);
        return bin(K_AND, &ty_bool, a, mk_const(&ty_int, 1));
    }
    a = to_int(a, &ty_int);                          /* chr */
    if (a->cst) return mk_const(&ty_char, a->v);
    a->t = &ty_char;
    return a;
}

static ex_t *factor(void)
{
    ex_t *e;
    if (tk == T_NUM) { e = mk_const(tv > 32767 ? &ty_long : &ty_int, tv); next(); return e; }
    if (tk == T_STR) {
        if (tslen == 1) { e = mk_const(&ty_char, (unsigned char)tstr[0]); next(); return e; }
        if (tslen == 0) { err("an empty string"); next(); return mk_const(&ty_char, 32); }
        e = string_ref(tstr, tslen); next(); return e;
    }
    if (accept('(')) { e = expr(); expect(')', ")"); return e; }
    if (accept(K_NOT)) {
        e = rvalue(factor());
        if (is_bool(e->t)) return e->cst ? mk_const(&ty_bool, !e->v) : bin(K_XOR, &ty_bool, e, mk_const(&ty_bool, 1));
        if (!is_intlike(e->t)) { err("not needs a boolean or an integer"); return e; }
        if (e->cst) return mk_const(e->t, ~e->v);
        return node(N_NOT, e->t, e, 0);
    }
    if (accept(K_NIL)) return mk_const(&ty_nil, 0);
    if (tk == T_ID) {
        sym_t *s = lookup(tname);
        char nm[34];
        strcpy(nm, tname);
        next();
        if (!s) {
            if (is_stdf(nm)) return std_function(nm);
            err2(nm, " is not declared");
            return mk_const(&ty_int, 0);
        }
        if (s->k == 'c') {
            if (s->str) return string_ref(s->str, (int)strlen(s->str));
            return mk_const(s->t, s->v);
        }
        if (s->k == 'f') return call_proc(s);
        if (s->k == 'p') { err2(nm, " is a procedure, it has no value"); return mk_const(&ty_int, 0); }
        if (s->k == 't') { err2(nm, " is a type"); return mk_const(&ty_int, 0); }
        return designator(s);
    }
    err("an expression is expected");
    if (tk != T_EOF) next();
    return mk_const(&ty_int, 0);
}

/* variable [ index ] .field ^ */
static ex_t *designator(sym_t *s)
{
    ex_t *e = var_ref(s);
    for (;;) {
        ty_t *t = e->t;
        if (accept('[')) {
            do {
                ex_t *ix;
                ty_t *el;
                t = e->t;
                if (t->k != 'a') { err("this is not an array"); break; }
                ix = rvalue(expr());
                if (!is_ord(ix->t)) err("the index must be ordinal");
                ix = to_int(ix, &ty_int);
                el = t->base;
                if (ix->cst) {
                    if (ix->v < t->lo || ix->v > t->hi) err("the index is out of range");
                    e = addr_plus(e, (ix->v - t->lo) * el->size);
                } else {
                    if (t->lo) ix = bin('-', &ty_int, ix, mk_const(&ty_int, t->lo));
                    e = node(N_INDEX, &ty_int, e, ix);
                    e->o = el->size;
                }
                e->t = el; e->lv = 1; e->wide = 0;
            } while (accept(','));
            expect(']', "]");
        } else if (accept('.')) {
            sym_t *f;
            if (tk != T_ID) { err("a field name is expected"); break; }
            if (t->k != 'r') { err("this is not a record"); next(); break; }
            for (f = t->fields; f; f = f->pnext) if (!strcmp(f->name, tname)) break;
            if (!f) { err2(tname, " is not a field"); next(); break; }
            next();
            e = addr_plus(e, f->v);
            e->t = f->t; e->lv = 1; e->wide = 0;
        } else if (accept('^')) {
            if (t->k != 'p') { err("this is not a pointer"); break; }
            if (!t->base) { err("the type of the object is not declared"); break; }
            e = rvalue(e);
            e->t = t->base; e->lv = 1; e->wide = 0;
        } else break;
    }
    return e;
}

static ex_t *term(void)
{
    ex_t *a = factor();
    while (tk == '*' || tk == K_DIV || tk == K_MOD || tk == K_AND) {
        int op = tk;
        next();
        a = binary(op, a, factor());
    }
    return a;
}
static ex_t *simple_expr(void)
{
    ex_t *a;
    int neg = 0;
    if (accept('-')) neg = 1; else accept('+');
    a = term();
    if (neg) {
        a = rvalue(a);
        if (!is_intlike(a->t)) err("a minus needs an integer");
        else if (a->cst) a = mk_const(a->v < -32768L || a->v > 32768L ? &ty_long : &ty_int, -a->v);
        else a = node(N_NEG, is_long(a->t) ? &ty_long : &ty_int, a, 0);
    }
    while (tk == '+' || tk == '-' || tk == K_OR || tk == K_XOR) {
        int op = tk;
        next();
        a = binary(op, a, term());
    }
    return a;
}
static ex_t *expr(void)
{
    ex_t *a = simple_expr();
    if (is_rel(tk)) {
        int op = tk;
        next();
        a = binary(op, a, simple_expr());
    }
    return a;
}
static long const_expr(ty_t **t)
{
    ex_t *e = expr();
    if (!e->cst) { err("a constant is needed here"); if (t) *t = &ty_int; return 0; }
    if (t) *t = e->t;
    return e->v;
}

/* ================================================================ code of the trees */
static void gen(ex_t *e);

static int log2_(int n)
{
    int k = 0;
    while ((1 << k) < n) k++;
    return (1 << k) == n ? k : -1;
}
/* the operand [base + off] of an address: the code computes the base (in register r if it is not sp or absolute) */
static void address(ex_t *e, int r, int *base, unsigned *off, int *mode)
{
    *mode = M_IDX; *base = r; *off = 0;
    switch (e->op) {
    case N_GADDR: *mode = M_ABS; *base = 0; *off = (unsigned)e->v; return;
    case N_LADDR: *base = SP; *off = (unsigned)(e->v + depth); return;
    case N_PADDR: *base = SP; *off = (unsigned)(e->v + depth + cx->loff + 2); return;
    case N_ADD: gen(e->a); *off = (unsigned)e->v; break;
    default: gen(e); break;
    }
    if (r) alu(OP_MOV, r, 0);
}
static void gen_addr(ex_t *e)                 /* the address in r0 */
{
    switch (e->op) {
    case N_GADDR: mov_imm(0, (unsigned)e->v); return;
    case N_LADDR: ins(OP_LEA, 0, SP, M_IDX); putw_((unsigned)(e->v + depth)); return;
    case N_PADDR: ins(OP_LEA, 0, SP, M_IDX); putw_((unsigned)(e->v + depth + cx->loff + 2)); return;
    case N_ADD: gen(e->a); alui(OP_ADD, 0, (unsigned)e->v); return;
    default: gen(e);
    }
}
static int simple(ex_t *e)                    /* can be loaded into r2 without using r0 */
{
    return e->op == N_CONST || (e->op == N_LOAD && !e->wide && (e->a->op == N_GADDR || e->a->op == N_LADDR || e->a->op == N_PADDR));
}
static void load_value(ex_t *e, int r)        /* e is simple */
{
    int base, mode;
    unsigned off;
    if (e->op == N_CONST) { mov_imm(r, (unsigned)e->v); if (e->wide) mov_imm(r + 1, (unsigned)((unsigned long)e->v >> 16)); return; }
    address(e->a, 0, &base, &off, &mode);
    load(r, e->o, (int)e->v, base, off, mode);
}
/* a in r0 (r1), b in r2 (r3) */
static void operands(ex_t *a, ex_t *b)
{
    if (simple(b)) { gen(a); load_value(b, 2); return; }
    gen(b);
    if (b->wide) push(1);
    push(0);
    gen(a);
    pop(2);
    if (b->wide) pop(3);
}
static void gen_call(ex_t *e)
{
    sym_t *p = e->p, *f = p->formals;
    ex_t *args[16], *x;
    int n = 0, bytes = 0, i;
    char ref[16];
    for (x = e->a; x; x = x->next, f = f ? f->pnext : 0) {
        if (n == 16) fatal("too many parameters");
        ref[n] = f && (f->byref || !is_scalar(f->t));
        args[n++] = x;
    }
    for (i = n - 1; i >= 0; i--) {
        if (ref[i]) gen_addr(args[i]); else gen(args[i]);
        if (!ref[i] && args[i]->wide) { push(1); bytes += 2; }
        push(0); bytes += 2;
    }
    if (p->level >= 2) { gen_addr(frame_base(p->level - 1)); push(0); bytes += 2; }
    call_abs(p->addr);
    if (!p->addr) {
        fix_t *x2 = palloc(&perm, sizeof *x2);
        x2->at = ofs + on - 2; x2->next = p->fix; p->fix = x2;
    }
    drop(bytes);
}
static int cc_of(int op)
{
    return op == '=' ? CC_EQ : op == T_NE ? CC_NE : op == '<' ? CC_LT : op == '>' ? CC_GT : op == T_LE ? CC_LE : CC_GE;
}
/* compare and give the condition that is true */
static int gen_compare(ex_t *e)
{
    int op = e->o, wide = e->a->wide || e->b->wide;
    ex_t *a = e->a, *b = e->b;
    if (!wide) {
        operands(a, b);
        alu(OP_CMP, 0, 2);
        return cc_of(op);
    }
    if (op == '>' || op == T_LE) { a = e->b; b = e->a; op = op == '>' ? '<' : T_GE; }
    operands(a, b);
    if (op == '=' || op == T_NE) { alu(OP_XOR, 0, 2); alu(OP_XOR, 1, 3); alu(OP_OR, 0, 1); }
    else { alu(OP_SUB, 0, 2); alu(OP_SBC, 1, 3); }
    return cc_of(op);
}
static void long_rt(ex_t *e, int f)          /* a 32 bit routine of the run time: f(a, b) */
{
    gen(e->b); push(1); push(0);
    gen(e->a); push(1); push(0);
    rtcall(f, 8);
}
static void gen_bin(ex_t *e)
{
    int op = e->o;
    if (is_rel(op)) {
        int cc = gen_compare(e);
        ins(OP_SCC, 0, cc, 0);
        return;
    }
    if (e->wide && (op == '*' || op == K_DIV || op == K_MOD)) { long_rt(e, op == '*' ? R_MULL : op == K_DIV ? R_DIVL : R_MODL); return; }
    operands(e->a, e->b);
    switch (op) {
    case '+': alu(OP_ADD, 0, 2); if (e->wide) alu(OP_ADC, 1, 3); break;
    case '-': alu(OP_SUB, 0, 2); if (e->wide) alu(OP_SBC, 1, 3); break;
    case '*': ins(OP_MULDIV, 0, 2, MD_MUL); break;
    case K_DIV: ins(OP_MULDIV, 0, 2, MD_DIV); break;
    case K_MOD: ins(OP_MULDIV, 0, 2, MD_MOD); break;
    default: {
        int o = op == K_AND ? OP_AND : op == K_OR ? OP_OR : OP_XOR;
        alu(o, 0, 2); if (e->wide) alu(o, 1, 3);
    }
    }
}
static void gen(ex_t *e)
{
    int base, mode;
    unsigned off;
    switch (e->op) {
    case N_CONST: load_value(e, 0); return;
    case N_GADDR: case N_LADDR: case N_PADDR: case N_ADD: gen_addr(e); return;
    case N_LOAD:
        address(e->a, 0, &base, &off, &mode);
        if (e->o == 4) {                      /* the high word first: the base may be r0 */
            if (mode == M_IDX && base == 0) { alu(OP_MOV, 2, 0); base = 2; }
            load(1, 2, 0, base, off + 2, mode);
            load(0, 2, 0, base, off, mode);
        } else load(0, e->o, (int)e->v, base, off, mode);
        return;
    case N_INDEX:
        gen(e->b);
        if (e->o > 1) {
            if (log2_(e->o) >= 0) ins(OP_SHL, 0, log2_(e->o), M_IMM4);
            else { mov_imm(2, e->o); ins(OP_MULDIV, 0, 2, MD_MUL); }
        }
        if (e->a->op == N_GADDR) { alui(OP_ADD, 0, (unsigned)e->a->v); return; }
        push(0);
        gen_addr(e->a);
        pop(2);
        alu(OP_ADD, 0, 2);
        return;
    case N_BIN: gen_bin(e); return;
    case N_NOT: gen(e->a); ins(OP_UNARY, 0, U_NOT, 0); if (e->wide) ins(OP_UNARY, 1, U_NOT, 0); return;
    case N_NEG:
        gen(e->a);
        if (!e->wide) { ins(OP_UNARY, 0, U_NEG, 0); return; }
        ins(OP_UNARY, 0, U_NOT, 0); ins(OP_UNARY, 1, U_NOT, 0);
        alui(OP_ADD, 0, 1); alui(OP_ADC, 1, 0);
        return;
    case N_SXL: gen(e->a); alu(OP_MOV, 1, 0); ins(OP_SAR, 1, 15, M_IMM4); return;
    case N_TRL: gen(e->a); return;
    case N_SQR:
        if (e->wide) { e->b = e->a; long_rt(e, R_MULL); return; }
        gen(e->a); alu(OP_MOV, 2, 0); ins(OP_MULDIV, 0, 2, MD_MUL);
        return;
    case N_CALL: gen_call(e); return;
    default:                                   /* N_RT: a function of the run time with one argument or none */
        if (e->a) {
            int n = 2;
            gen(e->a);
            if (e->a->wide) { push(1); n = 4; }
            push(0);
            rtcall(e->o, n);
        } else rtcall(e->o, 0);
        return;
    }
}
/* jump if the condition is false; -> the place of the address */
static long jump_false(ex_t *c)
{
    c = rvalue(c);
    if (!is_bool(c->t)) err("a boolean expression is needed");
    if (c->op == N_BIN && is_rel(c->o)) return branch(inverse(gen_compare(c)));
    gen(c);
    alu(OP_TST, 0, 0);
    return branch(CC_EQ);
}

/* ---- calls */
static ex_t *call_proc(sym_t *p)
{
    ex_t *e, **tail;
    sym_t *f;
    e = node(N_CALL, p->k == 'f' ? p->t : &ty_int, 0, 0);
    e->p = p;
    tail = &e->a;
    if (p->nformals) {
        if (!accept('(')) { err2("the arguments are missing: ", p->name); return e; }
        for (f = p->formals; f; f = f->pnext) {
            ex_t *a = expr();
            if (f->byref) {
                if (!a->lv) err2("a variable is needed for the parameter ", f->name);
                else if (a->t != f->t && !(a->t->k == f->t->k && is_scalar(a->t) && a->t->size == f->t->size && a->t->ir == f->t->ir)) err2("the type of the variable does not fit: ", f->name);
            } else if (!is_scalar(f->t)) {
                if (!a->lv || (a->t != f->t && !(a->t->k == f->t->k && a->t->size == f->t->size))) err2("the type of the argument does not fit: ", f->name);
            } else a = coerce(a, f->t, f->name);
            *tail = a; tail = &a->next;
            if (f->pnext) expect(',', ",");
        }
        expect(')', ")");
    }
    return e;
}

/* ================================================================ statements */
static void statement(void);

static void copy_block(unsigned n)            /* r3 -> r2, n bytes */
{
    mov_imm(4, n);
    ins(OP_LDB, 5, 3, M_POSTINC);
    ins(OP_STB, 5, 2, M_POSTINC);
    ins(OP_UNARY, 4, U_DEC, 0);
    putw_(I_ENC_BCC(CC_NE, -4));
}
static void gen_store(ex_t *lv, ex_t *v)       /* the value v (coerced) to the variable lv */
{
    int base, mode, size = lv->t->size;
    unsigned off;
    int direct = lv->op == N_GADDR || lv->op == N_LADDR || lv->op == N_PADDR;
    gen(v);
    if (!direct) {
        if (size == 4) push(1);
        push(0);
        gen_addr(lv);
        alu(OP_MOV, 2, 0);
        pop(0);
        if (size == 4) pop(1);
        store_op(0, size == 4 ? 2 : size, 2, 0, M_IND);
        if (size == 4) store_op(1, 2, 2, 2, M_IDX);
        return;
    }
    address(lv, 2, &base, &off, &mode);
    store_op(0, size == 4 ? 2 : size, base, off, mode);
    if (size == 4) store_op(1, 2, base, off + 2, mode);
}
static void assign(ex_t *lv, ex_t *v, const char *what)
{
    if (!lv->lv) { err("this cannot be assigned to"); return; }
    if (is_scalar(lv->t)) gen_store(lv, coerce(v, lv->t, what));
    else {
        if (!v->lv || !(v->t == lv->t || (v->t->k == lv->t->k && v->t->size == lv->t->size && (lv->t->k == 'a' ? v->t->base == lv->t->base : 1)))) { err2(what, ": the types do not fit"); return; }
        gen_addr(v); push(0);
        gen_addr(lv); alu(OP_MOV, 2, 0);
        pop(3);
        copy_block(lv->t->size);
    }
}

static void push_int(ex_t *e) { gen(e); push(0); }
static void write_args(int ln)
{
    if (accept('(')) {
        do {
            ex_t *a = expr(), *w = mk_const(&ty_int, 0);
            if (accept(':')) { w = rvalue(expr()); if (!is_intlike(w->t)) err("the width must be an integer"); w = to_int(w, &ty_int); }
            push_int(w);
            if (a->lv && a->t->k == 'a' && is_char(a->t->base)) {
                push_int(mk_const(&ty_int, a->t->size));
                gen_addr(a); push(0);
                rtcall(R_WS, 6);
            } else {
                a = rvalue(a);
                if (is_long(a->t)) { gen(to_long(a)); push(1); push(0); rtcall(R_WL, 6); }
                else {
                    if (!is_scalar(a->t) || is_ptr(a->t)) err("this value cannot be written");
                    push_int(a);
                    rtcall(is_char(a->t) ? R_WC : is_bool(a->t) ? R_WB : R_WI, 4);
                }
            }
        } while (accept(','));
        expect(')', ")");
    }
    if (ln) rtcall(R_NL, 0);
}
static void read_args(int ln)
{
    if (accept('(')) {
        do {
            ex_t *v = expr(), *r;
            if (!v->lv || !is_scalar(v->t) || is_ptr(v->t) || is_bool(v->t)) err("read needs a variable");
            else {
                r = rtfunc(is_long(v->t) ? R_RL : is_char(v->t) ? R_RC : R_RI, is_long(v->t) ? &ty_long : is_char(v->t) ? &ty_char : &ty_int, 0);
                gen_store(v, r);
            }
        } while (accept(','));
        expect(')', ")");
    }
    if (ln) rtcall(R_RNL, 0);
}

static int std_procedure(const char *nm)
{
    if (!strcmp(nm, "write")) write_args(0);
    else if (!strcmp(nm, "writeln")) write_args(1);
    else if (!strcmp(nm, "read")) read_args(0);
    else if (!strcmp(nm, "readln")) read_args(1);
    else if (!strcmp(nm, "new") || !strcmp(nm, "dispose")) {
        ex_t *p;
        expect('(', "(");
        p = expr();
        expect(')', ")");
        if (!p->lv || p->t->k != 'p' || !p->t->base) { err2(nm, " needs a pointer variable"); return 1; }
        if (nm[0] == 'n') {
            ex_t *r = rtfunc(R_NEW, p->t, mk_const(&ty_int, p->t->base->size));
            gen_store(p, r);
        } else {
            ex_t *v = rvalue(p);
            gen(v); push(0); rtcall(R_DISPOSE, 2);
        }
    } else if (!strcmp(nm, "halt")) {
        ex_t *c = mk_const(&ty_int, 0);
        if (accept('(')) { c = to_int(rvalue(expr()), &ty_int); expect(')', ")"); }
        push_int(c);
        rtcall(R_HALT, 2);
    } else return 0;
    return 1;
}

static void compound(void)
{
    do statement(); while (accept(';'));
}

static void for_stmt(void)
{
    sym_t *s;
    ex_t *v, *a, *b;
    int down;
    unsigned top;
    long end1, end2;
    if (tk != T_ID || !(s = lookup(tname)) || s->k != 'v') { err("a control variable is expected"); return; }
    next();
    v = var_ref(s);
    if (!is_ord(v->t) || is_long(v->t)) err("the control variable must be an ordinal variable (not longint)");
    expect(T_ASSIGN, ":=");
    a = expr();
    if (tk == K_TO) down = 0; else if (tk == K_DOWNTO) down = 1; else { err("to or downto expected"); return; }
    next();
    b = expr();
    expect(K_DO, "do");
    a = coerce(a, v->t, "for");
    push_int(coerce(b, v->t, "for"));                 /* the limit stays on the stack */
    gen_store(v, a);
    gen(rvalue(var_ref(s)));
    ins(OP_CMP, 0, SP, M_IND);
    end1 = branch(down ? CC_LT : CC_GT);
    top = here();
    statement();
    gen(rvalue(var_ref(s)));
    ins(OP_CMP, 0, SP, M_IND);
    end2 = branch(CC_EQ);
    alui(down ? OP_SUB : OP_ADD, 0, 1);
    v = var_ref(s);
    if (v->op == N_GADDR || v->op == N_LADDR || v->op == N_PADDR) {
        int base, mode;
        unsigned off;
        address(v, 2, &base, &off, &mode);
        store_op(0, v->t->size, base, off, mode);
    } else { push(0); gen_addr(v); alu(OP_MOV, 2, 0); pop(0); store_op(0, v->t->size, 2, 0, M_IND); }
    jump_to(top);
    patch_here(end1);
    patch_here(end2);
    drop(2);
}

#define NEND 64
static void case_stmt(void)
{
    ex_t *sel = rvalue(expr());
    long ends[NEND], lo, hi, body, next_arm, skip;
    long bj[16];
    int ne = 0, nb, i;
    ty_t *ct;
    expect(K_OF, "of");
    if (!is_ord(sel->t)) err("the selector of case must be ordinal");
    push_int(to_int(sel, &ty_int));                   /* the selector stays on the stack */
    while (tk != K_ELSE && tk != K_OTHERWISE && tk != K_END && tk != T_EOF) {
        nb = 0;
        do {                                          /* the labels of one arm */
            lo = const_expr(&ct);
            hi = lo;
            if (accept(T_DOTDOT)) hi = const_expr(&ct);
            load(0, 2, 0, SP, 0, M_IND);
            if (nb == 16) fatal("too many labels");
            if (lo == hi) { alui(OP_CMP, 0, (unsigned)lo); bj[nb++] = branch(CC_EQ); }
            else {
                alui(OP_CMP, 0, (unsigned)lo);
                skip = branch(CC_LT);
                alui(OP_CMP, 0, (unsigned)hi);
                bj[nb++] = branch(CC_LE);
                patch_here(skip);
            }
        } while (accept(','));
        expect(':', ":");
        next_arm = jump();
        body = here();
        for (i = 0; i < nb; i++) patch_to(bj[i], (unsigned)body);
        statement();
        if (ne == NEND) fatal("too many cases");
        ends[ne++] = jump();
        patch_here(next_arm);
        if (!accept(';')) break;
    }
    if (tk == K_ELSE || tk == K_OTHERWISE) { next(); compound(); accept(';'); }
    for (i = 0; i < ne; i++) patch_here(ends[i]);
    drop(2);
    expect(K_END, "end");
}

static void statement(void)
{
    pfree(&tmpp);
    if (accept(K_BEGIN)) { compound(); expect(K_END, "end"); return; }
    if (accept(K_IF)) {
        long lf = jump_false(expr()), le;
        expect(K_THEN, "then");
        statement();
        if (accept(K_ELSE)) {
            le = jump();
            patch_here(lf);
            statement();
            patch_here(le);
        } else patch_here(lf);
        return;
    }
    if (accept(K_WHILE)) {
        unsigned top = here();
        long end = jump_false(expr());
        expect(K_DO, "do");
        statement();
        jump_to(top);
        patch_here(end);
        return;
    }
    if (accept(K_REPEAT)) {
        unsigned top = here();
        compound();
        expect(K_UNTIL, "until");
        patch_to(jump_false(expr()), top);
        return;
    }
    if (accept(K_FOR)) { for_stmt(); return; }
    if (accept(K_CASE)) { case_stmt(); return; }
    if (tk == T_ID) {
        sym_t *s = lookup(tname);
        char nm[34];
        strcpy(nm, tname);
        next();
        if (!s) {
            if (std_procedure(nm)) return;
            err2(nm, " is not declared");
            while (tk != ';' && tk != K_END && tk != T_EOF) next();
            return;
        }
        if (s->k == 'p') { gen(call_proc(s)); return; }
        if (s->k == 'f') {
            if (s == cx->proc && accept(T_ASSIGN)) {
                ex_t *r = node(N_LADDR, s->t, 0, 0);
                r->v = cx->res; r->lv = 1; r->wide = 0;
                assign(r, expr(), "the result");
                return;
            }
            err2(nm, " is a function: use it in an expression");
            return;
        }
        if (s->k == 'v') {
            ex_t *lv = designator(s);
            expect(T_ASSIGN, ":=");
            assign(lv, expr(), "assignment");
            return;
        }
        err2(nm, " cannot start a statement");
    }
    /* the empty statement */
}

/* ================================================================ declarations (pas1.c) */
static ty_t *parse_type(void);
static struct pend { struct pend *next; ty_t *t; } *pending;

static void ident_list(char names[][34], int *n)
{
    *n = 0;
    do {
        if (tk != T_ID) { err("a name is expected"); return; }
        if (*n < 8) { strcpy(names[*n], tname); (*n)++; } else err("too many names in one list");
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
    accept(K_PACKED);
    if (accept('^')) {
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
    if (accept(K_ARRAY)) {
        ty_t *idx[8], *el;
        int n = 0, i;
        expect('[', "[");
        do { ty_t *x = index_type(); if (n < 8) idx[n++] = x; } while (accept(','));
        expect(']', "]");
        expect(K_OF, "of");
        el = parse_type();
        for (i = n - 1; i >= 0; i--) {
            long cnt = idx[i]->hi - idx[i]->lo + 1;
            ty_t *a = new_ty('a', 0, 0);
            a->base = el; a->lo = idx[i]->lo; a->hi = idx[i]->hi;
            if (cnt * el->size > 16000L) { err("the array is too big"); cnt = 1; }
            a->size = (int)(cnt * el->size);
            el = a;
        }
        return el;
    }
    if (accept(K_RECORD)) {
        sym_t *last = 0;
        int off = 0;
        sym_t *mark = syms;
        t = new_ty('r', 0, 0);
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
                for (g = t->fields; g; g = g->pnext) if (!strcmp(g->name, names[i])) err2("the field is declared twice: ", names[i]);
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
    if (accept('(')) {
        long n = 0;
        t = new_ty('e', 'b', 1);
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
        sym_t *s;
        strcpy(nm, tname);
        next();
        expect('=', "=");
        t = parse_type();
        s = new_sym(nm, 't'); s->t = t;
        expect(';', ";");
        pfree(&tmpp);
    }
    while (pending) {
        sym_t *s = lookup(pending->t->fwd);
        if (!s || s->k != 't') err2("the type is not declared: ", pending->t->fwd);
        else pending->t->base = s->t;
        pending = pending->next;
    }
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
            sym_t *s = new_sym(names[i], 'v');
            s->t = t; s->level = cx->level;
            if (cx->level == 0) {
                unsigned sz = (t->size + 1) & ~1;
                s->where = 'g';
                s->v = gbase + gsize;
                if (sz > DATA_END - gbase - gsize) fatal("the global variables are too big");
                gsize += sz;
            } else {
                s->where = 'l';
                s->v = alloc_local(t->size);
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
    sym_t *p, *old = 0, *s;
    sym_t *mark;
    if (tk != T_ID) { err("a name is expected"); return; }
    strcpy(nm, tname);
    next();
    for (s = syms; s; s = s->next) if (s->level == cx->level + 1 && (s->k == 'p' || s->k == 'f') && s->fwdp && !strcmp(s->name, nm)) { old = s; break; }
    if (old) {
        p = old;
        if (tk == '(') { err("the parameters of a forward procedure are not repeated"); while (tk != ')' && tk != T_EOF) next(); next(); }
        if (is_func && accept(':')) parse_type();
        p->fwdp = 0;
        mark = syms;
        {   /* the parameters are in scope again */
            sym_t *f;
            for (f = p->formals; f; f = f->pnext) { f->next = syms; syms = f; }
        }
    } else {
        sym_t *f, *last = 0;
        int off;
        p = new_sym(nm, is_func ? 'f' : 'p');
        p->level = cx->level + 1;
        mark = syms;
        off = p->level >= 2 ? 2 : 0;
        if (accept('(')) {
            for (;;) {
                char names[8][34];
                int n, i, byref;
                ty_t *t = &ty_int;
                byref = accept(K_VAR);
                ident_list(names, &n);
                expect(':', ":");
                if (tk != T_ID) { err("a type name is expected"); break; }
                {
                    sym_t *ts = lookup(tname);
                    if (!ts || ts->k != 't') err2(tname, " is not a type"); else t = ts->t;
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
        if (is_func) {
            p->t = &ty_int;
            expect(':', ":");
            if (tk == T_ID) {
                sym_t *ts = lookup(tname);
                if (!ts || ts->k != 't' || !is_scalar(ts->t)) err("the type of the result must be a simple type");
                else p->t = ts->t;
                next();
            } else err("a type name is expected");
        }
    }
    expect(';', ";");
    if (accept(K_FORWARD)) {
        expect(';', ";");
        p->fwdp = 1;
        syms = mark;                       /* (p itself is below the mark: it stays in the scope) */
        return;
    }
    block(p);
    syms = mark;
    expect(';', ";");
}

/* a procedure that has nested procedures keeps its variables in the frame: the parameters are copied there */
static void go_nested(sym_t *p)
{
    sym_t *f;
    if (cx->nested) return;
    cx->nested = 1;
    for (f = p->formals; f; f = f->pnext)
        if (f->where == 'p') { f->where = 'l'; f->v = alloc_local(f->byref ? 2 : f->t->size); f->copied = 1; }
}

static long main_jump;                      /* the address in the run time that is patched */

static void block(sym_t *p)
{
    ctx_t c;
    ctx_t *saved = cx;
    sym_t *f;
    memset(&c, 0, sizeof c);
    c.level = p ? p->level : 0;
    c.proc = p;
    c.loff = c.level >= 2 ? 2 : 0;          /* (local 0: the copy of the static link) */
    cx = &c;
    if (p) {
        for (f = p->formals; f; f = f->pnext)
            if (!f->byref && !is_scalar(f->t)) { f->where = 'l'; f->v = alloc_local(f->t->size); f->copied = 1; }   /* an aggregate by value: a copy in the frame */
        if (p->k == 'f') c.res = alloc_local(p->t->size);
    }
    /* declarations */
    for (;;) {
        if (accept(K_CONST)) const_section();
        else if (accept(K_TYPE)) type_section();
        else if (accept(K_VAR)) var_section();
        else if (tk == K_PROCEDURE || tk == K_FUNCTION) {
            int fn = tk == K_FUNCTION;
            if (c.level > 0) go_nested(p);
            next();
            proc_decl(fn);
        } else break;
    }
    for (f = syms; f; f = f->next) if (f->fwdp && f->level == c.level + 1) { err2("a forward procedure has no body: ", f->name); f->fwdp = 0; }
    expect(K_BEGIN, "begin");
    /* the body */
    depth = 0;
    if (p) {
        fix_t *x;
        p->addr = here();
        for (x = p->fix; x; x = x->next) patch_to(x->at, p->addr);
        p->fix = 0;
        if (c.loff) alui(OP_SUB, SP, c.loff);
        if (c.nested && c.level >= 2) { load(0, 2, 0, SP, c.loff + 2, M_IDX); store_op(0, 2, SP, 0, M_IND); }
        for (f = p->formals; f; f = f->pnext) {
            unsigned from = c.loff + 2 + f->poff;
            if (!f->copied) continue;
            if (!f->byref && !is_scalar(f->t)) {
                load(3, 2, 0, SP, from, M_IDX);
                ins(OP_LEA, 2, SP, M_IDX); putw_((unsigned)f->v);
                copy_block(f->t->size);
            } else {
                int n = f->byref ? 2 : f->t->size, k;
                for (k = 0; k < (n == 4 ? 2 : 1); k++) {
                    load(0, n == 1 ? 1 : 2, 0, SP, from + 2 * k, M_IDX);
                    store_op(0, n == 1 ? 1 : 2, SP, (unsigned)f->v + 2 * k, M_IDX);
                }
            }
        }
    } else patch_to(main_jump, here());
    compound();
    expect(K_END, "end");
    if (p) {
        if (p->k == 'f') {
            int size = p->t->size;
            if (size == 4) load(1, 2, 0, SP, c.res + 2, M_IDX);
            load(0, size == 4 ? 2 : size, p->t->ir == 'c', SP, c.res, M_IDX);
        }
        if (c.loff) alui(OP_ADD, SP, c.loff);
        ret();
    } else {
        mov_imm(0, 0);
        ret();
    }
    cx = saved;
}

/* ================================================================ the output file: header, the run time, the program */
static u16 rt_entry, rt_tsize, rt_dfile, rt_dmem, rt_patch;
static const char *rtfile = RT_FILE;

static unsigned rd16(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8; }
static void copy_from_rt(long off, unsigned n)
{
    static unsigned char t[256];
    while (n) {
        unsigned k = n > sizeof t ? sizeof t : n, i;
        if (f_read(rtfile, off, t, k) != (int)k) die2("pc: cannot read ", rtfile);
        for (i = 0; i < k; i++) putb(t[i]);
        off += k; n -= k;
    }
}
static void predefine(void)
{
    static const struct { const char *name; char k; char ty; int v; } pre[] = {
        { "integer", 't', 0, 0 }, { "longint", 't', 1, 0 }, { "char", 't', 2, 0 }, { "boolean", 't', 3, 0 },
        { "false", 'c', 3, 0 }, { "true", 'c', 3, 1 }, { "maxint", 'c', 0, 32767 } };
    ty_t *tys[4];
    int i;
    tys[0] = &ty_int; tys[1] = &ty_long; tys[2] = &ty_char; tys[3] = &ty_bool;
    ty_int.k = 'i'; ty_int.ir = 'i'; ty_int.size = 2;
    ty_long.k = 'l'; ty_long.ir = 'l'; ty_long.size = 4;
    ty_char.k = 'c'; ty_char.ir = 'b'; ty_char.size = 1;
    ty_bool.k = 'B'; ty_bool.ir = 'b'; ty_bool.size = 1; ty_bool.hi = 1;
    ty_nil.k = 'n'; ty_nil.ir = 'u'; ty_nil.size = 2;
    ty_char.hi = 255; ty_int.lo = -32768L; ty_int.hi = 32767;
    for (i = 0; i < 7; i++) {
        sym_t *s = new_sym(pre[i].name, pre[i].k);
        s->t = tys[(int)pre[i].ty]; s->v = pre[i].v;
    }
}
static void compile(void)
{
    unsigned char h[16 + 2 * NRT];
    unsigned i, text;
    ctx_t top;
    if (f_read(rtfile, 0, h, sizeof h) != (int)sizeof h || rd16(h) != 0x5250) die2("pc: cannot read ", rtfile);
    if (rd16(h + 2) != RT_VERSION || rd16(h + 4) != NRT) die2("pc: the version of the run time does not fit: ", rtfile);
    rt_entry = rd16(h + 6); rt_tsize = rd16(h + 8); rt_dfile = rd16(h + 10); rt_dmem = rd16(h + 12); rt_patch = rd16(h + 14);
    for (i = 0; i < NRT; i++) rt_addr[i] = rd16(h + 16 + 2 * i);
    gbase = DATA_BASE + ((rt_dmem + 1) & ~1);
    if (f_create(outp)) die2("pc: cannot write ", outp);
    outmade = 1;
    for (i = 0; i < 16; i++) putb(0);
    copy_from_rt(sizeof h, rt_tsize);
    main_jump = 16 + (long)rt_patch;

    predefine();
    memset(&top, 0, sizeof top);
    cx = &top;
    ch2 = rd(); adv(); next();
    expect(K_PROGRAM, "program");
    if (tk == T_ID) next(); else err("the name of the program is expected");
    if (accept('(')) { while (tk != ')' && tk != T_EOF) next(); next(); }
    expect(';', ";");
    block(0);
    if (tk != '.') err("a . is expected after the last end");
    if (nerr) quit(1);

    text = here() - TEXT_BASE;
    if (TEXT_BASE + text > DATA_BASE) fatal("the program is too big");
    copy_from_rt(sizeof h + rt_tsize, rt_dfile);
    if (ofs + on > EXEC_MAX) fatal("the program is too big");
    flush();
    patch(0, 0x5859); patch(2, rt_entry); patch(4, TEXT_BASE); patch(6, text); patch(8, DATA_BASE);
    patch(10, rt_dfile); patch(12, gbase + gsize - DATA_BASE); patch(14, 0x1000);
    outmade = 0;
    say(outp); say(": "); say_num((unsigned)ofs); say(" bytes\n");
}

static void quit(int code)
{
    if (outmade) f_remove(outp);                /* no output when there are errors */
    exit(code);
}

static void set_names(const char *s)
{
    int n = strlen(s);
    if (n < 5 || n >= (int)sizeof src || strcmp(s + n - 4, ".pas")) die2("pc: a name that ends in .pas is needed: ", s);
    strcpy(src, s);
    strcpy(outp, s);
    outp[n - 4] = 0;
}

#ifdef PC_HOST
int main(int argc, char **argv)
{
    int i;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-r") && i + 1 < argc) rtfile = argv[++i];
        else set_names(argv[i]);
    }
    if (!src[0]) die2("usage: pc [-r pasrt.bin] file.pas", "");
    compile();
    return 0;
}
#else
int main(void)
{
    static char name[64];
    int n = 0, c;
    say("source: ");
    for (;;) {                                  /* (the console gives raw keys) */
        c = getchar();
        if (c == '\r' || c == '\n') break;
        if (c == 3 || c == 4) { putchar('\n'); return 130; }
        if (c == 8 || c == 127) { if (n) { n--; say("\b \b"); } continue; }
        if (c > ' ' && n < (int)sizeof name - 1) { name[n++] = c; putchar(c); ysd_flush(); }
    }
    putchar('\n');
    name[n] = 0;
    set_names(name);
    compile();
    return 0;
}
#endif
