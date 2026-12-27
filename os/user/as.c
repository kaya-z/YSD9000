/* ============================================================
 * YSD9000_poc  os/user/as.c
 * Version : 0.1.0
 * Date    : 2026-12-27
 * History :
 *   0.1.0  2026-12-27  Initial release.
 *   0.1.0  2026-12-27  Faster: one pass writes the file; the instruction table is searched by the first letter.
 * ============================================================ */
/* as : the assembler of SORA (docs/ASM.md).  One source in, one program out (YXE, ready to run): no object files, no linker.
 * The syntax and the encodings are those of ysd-as (src/as/as.c), without macros, conditionals, includes, .reg, .comm, .org, .incbin.
 * The program is not kept in memory: the source is read again in each pass.  Layout passes until the symbols and the branch lengths
 * stay the same, then one pass writes the file: .text goes out at once, .rodata and .data are kept in memory and follow it.
 * The same source is built for the PC (-DPC_HOST, for the tests):  as file.s
 * On SORA:  run as   (it asks for the name of the source) */
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include "ysd_isa.h"
#ifndef PC_HOST
#include "ysdos.h"
#endif

#define TEXT_BASE 0x1000L
#define DATA_END 0xD000L
#define EXEC_MAX 0x8E00L                 /* the largest program file that SORA loads (pm.c) */
#define MAXBR 2048                       /* conditional branches in a source */
enum { S_TEXT, S_RODATA, S_DATA, S_BSS, NSEC };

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
static void say_num(unsigned long v)
{
    char t[12];
    int n = 11;
    t[11] = 0;
    do t[--n] = '0' + (int)(v % 10); while (v /= 10);
    say(t + n);
}

/* ================================================================ files (by name) */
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
static int line_no, nerr, pass, emitting, outmade;
static void die2(const char *a, const char *b) { say(a); say(b); say("\n"); quit(1); }
static void err2(const char *a, const char *b)          /* "file:line: error: ab" */
{
    say(src); say(":"); say_num(line_no); say(": error: "); say(a); say(b); say("\n");
    if (++nerr >= 10) die2("too many errors", "");
}
static void err(const char *a) { err2(a, ""); }

/* ================================================================ symbols */
typedef struct sym {
    struct sym *next;
    long v;                              /* the offset in the section, or the value */
    signed char sec;                     /* the section it is relative to, -1: a constant */
    char label, haslab;                  /* a label (not .equ); the .equ value came from a label */
    int def;                             /* the pass that defined it last (0: never) */
    char name[1];
} sym_t;
#define HASH 64
static sym_t *htab[HASH];
static int changed;

static sym_t *sym_get(const char *n)
{
    unsigned h = 0;
    const char *p;
    sym_t *s;
    for (p = n; *p; p++) h = h * 33 + (unsigned char)*p;
    h %= HASH;
    for (s = htab[h]; s; s = s->next) if (!strcmp(s->name, n)) return s;
    s = malloc(sizeof *s + strlen(n));
    if (!s) die2("as: out of memory", "");
    memset(s, 0, sizeof *s);
    strcpy(s->name, n);
    s->sec = -1;
    s->next = htab[h]; htab[h] = s;
    return s;
}

/* ================================================================ sections and output */
static int cur;                          /* the current section */
static long pos[NSEC], size[NSEC], base[NSEC];
static int salign[NSEC];
static unsigned char *side[NSEC];        /* .rodata and .data while the file is written */
#define OBUF 512
static unsigned char obuf[OBUF];
static int on;
static long ofs;

static void flush(void)
{
    if (on && f_write(outp, ofs, obuf, on) != on) die2("as: cannot write ", outp);
    ofs += on; on = 0;
}
static void rawb(unsigned c)
{
    obuf[on++] = (unsigned char)c;
    if (on == OBUF) flush();
}
static void putb(unsigned c)
{
    if (cur == S_BSS && (c & 255)) err("data in .bss");
    if (emitting) {
        if (cur == S_TEXT) rawb(c);
        else if (cur != S_BSS) side[cur][pos[cur]] = (unsigned char)c;
    }
    pos[cur]++;
}
static void putw_(unsigned w) { putb(w & 255); putb((w >> 8) & 255); }

/* ================================================================ expressions (the value at once, no trees) */
typedef struct { long v; int sec; char lab; } val_t;
static const char *p;                    /* the text being read */
static int numlab[10];

static void skipws(void) { while (*p == ' ' || *p == '\t') p++; }
static int isids(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '.' || c == '$'; }
static int isdig(int c) { return c >= '0' && c <= '9'; }
static int isidc(int c) { return isids(c) || isdig(c); }
static int hexv(int c) { return isdig(c) ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 99; }
static int ident(char *out)              /* -> length, 0 if there is no name */
{
    int n = 0;
    skipws();
    if (!isids((unsigned char)*p)) return 0;
    while (isidc((unsigned char)*p)) { if (n < 32) out[n++] = *p; p++; }
    out[n] = 0;
    return n;
}
static void numname(char *out, int n, int k)        /* the name of the k-th numeric label n */
{
    int i = 6;
    out[0] = ' '; out[1] = '0' + n;
    do out[i--] = '0' + k % 10; while ((k /= 10) && i > 2);
    while (i > 1) out[i--] = '0';
    out[7] = 0;
}
static int esc_char(void)
{
    int c = (unsigned char)*p++, v, n;
    if (c != '\\' || !*p) return c;
    c = (unsigned char)*p++;
    if (c >= '0' && c <= '7') {
        v = c - '0';
        for (n = 1; n < 3 && *p >= '0' && *p <= '7'; n++) v = v * 8 + (*p++ - '0');
        return v & 255;
    }
    switch (c) {
    case 'n': return '\n'; case 'r': return '\r'; case 't': return '\t';
    case 'a': return 7; case 'b': return 8; case 'f': return 12; case 'v': return 11;
    case 'x': for (v = 0; hexv((unsigned char)*p) < 16; p++) v = v * 16 + hexv((unsigned char)*p); return v & 255;
    }
    return c;
}
static void expr(val_t *v);
static void use_sym(const char *name, val_t *v)
{
    sym_t *s = sym_get(name);
    v->v = s->v; v->sec = s->sec;
    /* (a label, or a name that is not defined above this line, is not a short constant: as in ysd-as) */
    v->lab = s->label || s->haslab || s->def != pass;
    if (emitting && !s->def) err2("not defined: ", name[0] == ' ' ? "a numeric label" : name);
}
static void primary(val_t *v)
{
    char nm[34];
    int base_ = 10, d;
    v->v = 0; v->sec = -1; v->lab = 0;
    skipws();
    if (*p == '(') {
        p++;
        expr(v);
        skipws();
        if (*p == ')') p++; else err("missing )");
    } else if (*p == '-' || *p == '~' || *p == '+') {
        int op = *p++;
        primary(v);
        if (op != '+') {
            if (v->sec >= 0 && emitting) err("this cannot be done with a label");
            v->v = op == '-' ? -v->v : ~v->v; v->sec = -1;
        }
    } else if (*p == '\'') {
        p++;
        v->v = esc_char();
        if (*p == '\'') p++; else err("bad character constant");
    } else if (isdig((unsigned char)*p) || (*p == '$' && hexv((unsigned char)p[1]) < 16)) {
        if (isdig((unsigned char)*p) && (p[1] == 'b' || p[1] == 'f') && !isidc((unsigned char)p[2])) {
            int n = *p - '0';
            numname(nm, n, numlab[n] + (p[1] == 'f'));
            p += 2;
            use_sym(nm, v);
            return;
        }
        if (*p == '$') { base_ = 16; p++; }
        else if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) { base_ = 16; p += 2; }
        else if (p[0] == '0' && (p[1] == 'b' || p[1] == 'B')) { base_ = 2; p += 2; }
        while ((d = hexv((unsigned char)*p)) < base_) { v->v = v->v * base_ + d; p++; }
    } else if (ident(nm)) {
        if (!strcmp(nm, ".")) { v->v = pos[cur]; v->sec = cur; v->lab = 1; }
        else use_sym(nm, v);
    } else {
        err("syntax error in an expression");
        if (*p) p++;
    }
}
static int binop(int *len)               /* -> the operator, its precedence in *len >> 4 */
{
    skipws();
    *len = 1;
    switch (*p) {
    case '|': *len = 0x11; break;
    case '^': *len = 0x21; break;
    case '&': *len = 0x31; break;
    case '<': case '>': if (p[1] != *p) return 0; *len = 0x42; break;
    case '+': case '-': *len = 0x51; break;
    case '*': case '/': case '%': *len = 0x61; break;
    default: return 0;
    }
    return *p;
}
static void binary(val_t *a, int minp)
{
    val_t b;
    int op, len;
    primary(a);
    while ((op = binop(&len)) != 0 && (len >> 4) >= minp) {
        p += len & 15;
        binary(&b, (len >> 4) + 1);
        a->lab |= b.lab;
        if (op == '+' && (a->sec < 0 || b.sec < 0)) { a->v += b.v; if (b.sec >= 0) a->sec = b.sec; continue; }
        if (op == '-' && (b.sec < 0 || b.sec == a->sec)) { a->v -= b.v; if (b.sec >= 0) a->sec = -1; continue; }
        if (a->sec >= 0 || b.sec >= 0) { if (emitting) err("this cannot be done with a label"); a->sec = -1; }
        switch (op) {
        case '+': a->v += b.v; break;
        case '-': a->v -= b.v; break;
        case '*': a->v *= b.v; break;
        case '/': if (b.v) a->v /= b.v; else if (emitting) err("division by zero"); break;
        case '%': if (b.v) a->v %= b.v; else if (emitting) err("division by zero"); break;
        case '&': a->v &= b.v; break;
        case '|': a->v |= b.v; break;
        case '^': a->v ^= b.v; break;
        case '<': a->v = (long)((unsigned long)a->v << (b.v & 31)); break;
        default: a->v = (long)((unsigned long)a->v >> (b.v & 31)); break;
        }
    }
}
static void expr(val_t *v) { binary(v, 1); }
static long address_of(const val_t *v) { return v->sec < 0 ? v->v : base[v->sec] + v->v; }
static long const_expr(void)             /* a number that the layout needs */
{
    val_t v;
    expr(&v);
    if (v.sec >= 0) { err("a constant is needed"); return 0; }
    return v.v;
}
static unsigned word_of(const val_t *v)
{
    long x = address_of(v);
    if (emitting && (x < -32768L || x > 65535L)) err("the value does not fit in 16 bits");
    return (unsigned)x;
}

/* ================================================================ operands */
enum { O_NONE, O_REG, O_IMM, O_IND, O_IDX, O_POST, O_PRE, O_ABS, O_BARE, O_LIST };
typedef struct { int kind, reg, force16; unsigned mask; val_t v; char sr; } opnd_t;

static int reg_at(void)                  /* -> the register, -1 (and p is not moved) */
{
    const char *s;
    char nm[34];
    int n;
    skipws();
    s = p;
    n = ident(nm);
    if (n == 2 && !strcmp(nm, "sp")) return 15;
    if (n >= 2 && nm[0] == 'r' && isdig((unsigned char)nm[1])) {
        if (n == 2) return nm[1] - '0';
        if (n == 3 && nm[1] == '1' && nm[2] >= '0' && nm[2] <= '5') return 10 + nm[2] - '0';
    }
    p = s;
    return -1;
}
static void close_br(void)
{
    skipws();
    if (*p == ']') p++; else err("missing ]");
}
static int after_blanks(const char *s) { while (*s == ' ' || *s == '\t') s++; return *s; }
static void operand(opnd_t *o)
{
    memset(o, 0, sizeof *o);
    o->sr = -1;
    skipws();
    if (!*p) return;
    if (*p == '{') {
        p++;
        o->kind = O_LIST;
        for (;;) {
            int r = reg_at(), r2 = r, i;
            if (r < 0) { err("a register is needed in the list"); break; }
            skipws();
            if (*p == '-') { p++; r2 = reg_at(); if (r2 < 0) { err("a register is needed"); break; } }
            for (i = r; i <= r2; i++) o->mask |= 1u << i;
            skipws();
            if (*p != ',') break;
            p++;
        }
        skipws();
        if (*p == '}') p++; else err("missing }");
    } else if (*p == '#') {
        p++;
        if (*p == '#') { o->force16 = 1; p++; }
        o->kind = O_IMM;
        expr(&o->v);
    } else if (*p == '-' && after_blanks(p + 1) == '[') {
        p++; skipws(); p++;
        o->reg = reg_at();
        if (o->reg < 0) { err("a register is needed in -[ ]"); o->reg = 0; }
        close_br();
        o->kind = O_PRE;
    } else if (*p == '[') {
        int r;
        p++;
        r = reg_at();
        if (r >= 0) {
            o->reg = r;
            skipws();
            if (*p == '+' || *p == '-') {
                if (*p == '+') p++;
                expr(&o->v);
                o->kind = O_IDX;
            } else o->kind = O_IND;
            close_br();
            if (o->kind == O_IND) { skipws(); if (*p == '+') { p++; o->kind = O_POST; } }
        } else {
            o->kind = O_ABS;
            expr(&o->v);
            close_br();
        }
    } else {
        int r = reg_at();
        if (r >= 0) { o->kind = O_REG; o->reg = r; }
        else {
            const char *s = p;
            char nm[34];
            int i;
            if (ident(nm)) for (i = 0; i < 12; i++) if (!strcmp(nm, ysd_sr_names[i])) o->sr = i;
            if (o->sr >= 0) { o->kind = O_BARE; return; }
            p = s;
            o->kind = O_BARE;
            expr(&o->v);
        }
    }
}

/* ================================================================ instructions */
enum { K_ALU, K_SHIFT, K_LDB, K_TSTR, K_ST, K_MULDIV, K_UNARY, K_JMP, K_JMPR, K_LEA, K_XCHG, K_CTL, K_TRAP, K_MFSR, K_MTSR, K_SYSRR, K_LDU,
       K_PUSHM, K_PUSH, K_POP, K_CLR, K_SETCC, K_BCC };
typedef struct { const char *name; char k, op, sub; } mn_t;
static const mn_t mntab[] = {
    {"mov", K_ALU, OP_MOV, 0}, {"ld", K_ALU, OP_MOV, 0}, {"add", K_ALU, OP_ADD, 0}, {"adc", K_ALU, OP_ADC, 0},
    {"sub", K_ALU, OP_SUB, 0}, {"sbc", K_ALU, OP_SBC, 0}, {"and", K_ALU, OP_AND, 0}, {"or", K_ALU, OP_OR, 0},
    {"xor", K_ALU, OP_XOR, 0}, {"cmp", K_ALU, OP_CMP, 0}, {"tst", K_TSTR, OP_TST, 0},
    {"shl", K_SHIFT, OP_SHL, 0}, {"shr", K_SHIFT, OP_SHR, 0}, {"sar", K_SHIFT, OP_SAR, 0},
    {"ldb", K_LDB, OP_LDB, 0}, {"ldbs", K_LDB, OP_LDBS, 0}, {"st", K_ST, OP_ST, 0}, {"stb", K_ST, OP_STB, 0},
    {"mul", K_MULDIV, 0, MD_MUL}, {"mulh", K_MULDIV, 0, MD_MULH}, {"mulhu", K_MULDIV, 0, MD_MULHU},
    {"div", K_MULDIV, 0, MD_DIV}, {"divu", K_MULDIV, 0, MD_DIVU}, {"mod", K_MULDIV, 0, MD_MOD}, {"modu", K_MULDIV, 0, MD_MODU},
    {"not", K_UNARY, 0, U_NOT}, {"neg", K_UNARY, 0, U_NEG}, {"sxt", K_UNARY, 0, U_SXT}, {"zxt", K_UNARY, 0, U_ZXT},
    {"swab", K_UNARY, 0, U_SWAB}, {"rol", K_UNARY, 0, U_ROL}, {"ror", K_UNARY, 0, U_ROR}, {"rcl", K_UNARY, 0, U_RCL},
    {"rcr", K_UNARY, 0, U_RCR}, {"inc", K_UNARY, 0, U_INC}, {"dec", K_UNARY, 0, U_DEC}, {"tstz", K_UNARY, 0, U_TSTZ},
    {"jmp", K_JMP, OP_JMP, CC_AL}, {"call", K_JMP, OP_CALL, CC_AL}, {"jmpr", K_JMPR, OP_JMP, CC_AL}, {"callr", K_JMPR, OP_CALL, CC_AL},
    {"lea", K_LEA, 0, 0}, {"xchg", K_XCHG, 0, 0},
    {"nop", K_CTL, 0, CTL_NOP}, {"halt", K_CTL, 0, CTL_HALT}, {"ret", K_CTL, 0, CTL_RET}, {"reti", K_CTL, 0, CTL_RETI},
    {"ei", K_CTL, 0, CTL_EI}, {"di", K_CTL, 0, CTL_DI}, {"brk", K_CTL, 0, CTL_BRK}, {"wait", K_CTL, 0, CTL_WAIT},
    {"clc", K_CTL, 0, CTL_CLC}, {"sec", K_CTL, 0, CTL_SEC}, {"clv", K_CTL, 0, CTL_CLV},
    {"trap", K_TRAP, 0, 0}, {"mfsr", K_MFSR, 0, 0}, {"mtsr", K_MTSR, 0, 0},
    {"mapw", K_SYSRR, 0, SYS_MAPW}, {"mapr", K_SYSRR, 0, SYS_MAPR}, {"ldu", K_LDU, 0, SYS_LDU}, {"stu", K_LDU, 0, SYS_STU},
    {"pushm", K_PUSHM, OP_PUSHM, 0}, {"popm", K_PUSHM, OP_POPM, 0}, {"push", K_PUSH, 0, 0}, {"pop", K_POP, 0, 0},
    {"clr", K_CLR, 0, 0}, {0, 0, 0, 0}
};
static int cc_lookup(const char *n)
{
    static const char *const alias[8] = { "hs", "lo", "z", "nz", "c", "nc", "ra", "mp" };
    static const char code[8] = { CC_CS, CC_CC, CC_EQ, CC_NE, CC_CS, CC_CC, CC_AL, CC_AL };
    int i;
    for (i = 0; i < 16; i++) if (!strcmp(n, ysd_cc_names[i])) return i;
    for (i = 0; i < 8; i++) if (!strcmp(n, alias[i])) return code[i];
    return -1;
}

/* branch lengths: a bit for each conditional branch, in the order of the source */
static unsigned char lg[MAXBR / 8], nlg[MAXBR / 8];
static int nbr;

/* an instruction with a source-style operand */
static void emit_src(int op, int a, opnd_t *o, int shift, int wide_only, const char *mn)
{
    int x, b = o->reg;
    switch (o->kind) {
    case O_REG: x = M_REG; break;
    case O_IND: x = M_IND; break;
    case O_POST: x = M_POSTINC; break;
    case O_PRE: x = M_PREDEC; break;
    case O_IDX: x = M_IDX; break;
    case O_ABS: x = M_ABS; b = 0; break;
    case O_IMM:
        x = M_IMM16; b = 0;
        if (!o->force16 && !o->v.lab && (shift ? o->v.v >= 0 && o->v.v <= 15 : (short)o->v.v >= -8 && (short)o->v.v <= 7)) {
            b = (int)o->v.v & 15;
            if (!wide_only) x = M_IMM4;          /* (ldb has no short form; ysd-as leaves the value in B, which the CPU ignores) */
        }
        break;
    default: err2(mn, ": bad operand"); return;
    }
    putw_(I_ENC(op, a, b, x));
    if (x == M_IMM16 || x == M_IDX || x == M_ABS) putw_(word_of(&o->v));
}
static void pcrel(int op, int a, int cc, const val_t *v)
{
    long d;
    putw_(I_ENC(op, a, cc, M_PCREL));
    d = address_of(v) - (base[cur] + pos[cur] + 2);
    if (emitting && v->sec < 0) err("a label is needed");
    putw_((unsigned)d);
}

static void instruction(const char *mn)
{
    const mn_t *m;
    opnd_t o1, o2;
    int kind, op = 0, sub = 0, cc;
    for (m = mntab; m->name; m++) if (m->name[0] == mn[0] && !strcmp(m->name, mn)) break;
    if (m->name) { kind = m->k; op = m->op; sub = m->sub; }
    else if (mn[0] == 'j' && (cc = cc_lookup(mn + 1)) >= 0) { kind = K_JMP; op = OP_JMP; sub = cc; }
    else if (!strncmp(mn, "call", 4) && (cc = cc_lookup(mn + 4)) >= 0) { kind = K_JMP; op = OP_CALL; sub = cc; }
    else if (!strncmp(mn, "set", 3) && (cc = cc_lookup(mn + 3)) >= 0) { kind = K_SETCC; sub = cc; }
    else if (mn[0] == 'b' && (cc = cc_lookup(mn + 1)) >= 0) { kind = K_BCC; sub = cc; }
    else { err2("unknown instruction ", mn); return; }
    operand(&o1);
    skipws();
    if (*p == ',') { p++; operand(&o2); } else memset(&o2, 0, sizeof o2);
    skipws();
    if (*p) err2("junk after the operands: ", p);
    if (pos[cur] & 1) err("an instruction at an odd address");
    if (kind <= K_UNARY || (kind >= K_PUSH && kind <= K_SETCC) || kind == K_LEA || kind == K_XCHG || kind == K_SYSRR || kind == K_LDU) {
        if (!(kind == K_ALU && op == OP_MOV && o1.kind >= O_IND && o1.kind <= O_ABS) && o1.kind != O_REG) { err2(mn, ": a register is needed"); return; }
    }
    switch (kind) {
    case K_ALU: case K_SHIFT: case K_LDB:
        if (op == OP_MOV && o1.kind >= O_IND && o1.kind <= O_ABS && o2.kind == O_REG) { emit_src(OP_ST, o2.reg, &o1, 0, 0, mn); break; }
        if (o1.kind != O_REG) { err2(mn, ": a register is needed"); break; }
        emit_src(op, o1.reg, &o2, kind == K_SHIFT, kind == K_LDB, mn);
        break;
    case K_TSTR:
        if (o2.kind == O_NONE) putw_(I_ENC(OP_TST, o1.reg, o1.reg, M_REG));
        else emit_src(OP_TST, o1.reg, &o2, 0, 0, mn);
        break;
    case K_ST:
        if (o2.kind < O_IND || o2.kind > O_ABS) { err2(mn, ": a memory destination is needed"); break; }
        emit_src(op, o1.reg, &o2, 0, 0, mn);
        break;
    case K_PUSH: putw_(I_ENC(OP_ST, o1.reg, 15, M_PREDEC)); break;
    case K_POP: putw_(I_ENC(OP_MOV, o1.reg, 15, M_POSTINC)); break;
    case K_CLR: putw_(I_ENC(OP_MOV, o1.reg, 0, M_IMM4)); break;
    case K_MULDIV:
        if (o2.kind != O_REG) { err2(mn, ": a register is needed"); break; }
        putw_(I_ENC(OP_MULDIV, o1.reg, o2.reg, sub));
        break;
    case K_UNARY: putw_(I_ENC(OP_UNARY, o1.reg, sub, 0)); break;
    case K_JMP:
        if (o1.kind == O_BARE || o1.kind == O_IMM) { putw_(I_ENC(op, sub, 0, M_IMM16)); putw_(word_of(&o1.v)); }
        else emit_src(op, sub, &o1, 0, 0, mn);
        break;
    case K_JMPR:
        if (o1.kind != O_BARE) { err2(mn, ": a label is needed"); break; }
        pcrel(op, sub, 0, &o1.v);
        break;
    case K_BCC: {
        int isl;
        long d;
        if (o1.kind != O_BARE) { err2(mn, ": a label is needed"); break; }
        if (nbr >= MAXBR) die2("as: too many branches", "");
        isl = lg[nbr >> 3] >> (nbr & 7) & 1;
        d = o1.v.v - (pos[cur] + 2);
        /* (a label that is not known yet, in the first pass: leave it) */
        if (!(pass == 1 && o1.v.sec < 0 && o1.v.lab) && (o1.v.sec != cur || (d & 1) || d / 2 < -256 || d / 2 > 255)) nlg[nbr >> 3] |= 1 << (nbr & 7);
        nbr++;
        if (!isl) putw_(I_ENC_BCC(sub, (int)(d / 2)));
        else { putw_(I_ENC(OP_JMP, sub, 0, M_IMM16)); putw_(word_of(&o1.v)); }
        break;
    }
    case K_SETCC: putw_(I_ENC(OP_SCC, o1.reg, sub, 0)); break;
    case K_LEA:
        if (o2.kind == O_BARE) pcrel(OP_LEA, o1.reg, 0, &o2.v);
        else if (o2.kind == O_IND || o2.kind == O_IDX) emit_src(OP_LEA, o1.reg, &o2, 0, 0, mn);
        else err("lea: [reg], [reg+disp] or a label is needed");
        break;
    case K_XCHG:
        if (o2.kind == O_REG || (o2.kind >= O_IND && o2.kind <= O_ABS)) emit_src(OP_XCHG, o1.reg, &o2, 0, 0, mn);
        else err("xchg: a register or memory is needed");
        break;
    case K_CTL: putw_(I_ENC(OP_SYS, sub, 0, SYS_CTL)); break;
    case K_TRAP:
        if (o1.kind != O_IMM || o1.v.sec >= 0 || o1.v.v < 0 || o1.v.v > 15) { err("trap #0..15 is needed"); break; }
        putw_(I_ENC(OP_SYS, (int)o1.v.v, 0, SYS_TRAP));
        break;
    case K_MFSR: case K_MTSR: {
        opnd_t *r = kind == K_MFSR ? &o1 : &o2, *s = kind == K_MFSR ? &o2 : &o1;
        int n = s->sr >= 0 ? s->sr : (int)s->v.v;
        if (r->kind != O_REG || s->kind == O_NONE || n < 0 || n > 15) { err2(mn, ": bad operands"); break; }
        putw_(I_ENC(OP_SYS, r->reg, n, kind == K_MFSR ? SYS_MFSR : SYS_MTSR));
        break;
    }
    case K_SYSRR: case K_LDU:
        if (o2.kind != (kind == K_LDU ? O_IND : O_REG)) { err2(mn, ": bad operands"); break; }
        putw_(I_ENC(OP_SYS, o1.reg, o2.reg, sub));
        break;
    case K_PUSHM:
        if (o1.kind == O_LIST) { putw_(I_ENC(op, 0, 0, 0)); putw_(o1.mask & 0x7FFF); }
        else if (o1.kind == O_IMM && o1.v.sec < 0) { putw_(I_ENC(op, 0, 0, 0)); putw_(word_of(&o1.v)); }
        else err2(mn, ": #mask or {registers} is needed");
        break;
    }
}

/* ================================================================ lines and directives */
static void define(const char *name, long v, int sec, int label, int haslab)
{
    sym_t *s = sym_get(name);
    if (s->def == pass && (label || s->label)) { err2("defined twice: ", name); return; }
    if (s->v != v || s->sec != sec) changed = 1;
    s->v = v; s->sec = sec; s->label = label; s->haslab = haslab; s->def = pass;
}
static void do_align(long n)
{
    if (n < 1 || n > 4096 || (n & (n - 1))) { err(".align needs a power of two"); return; }
    if (n > salign[cur]) salign[cur] = (int)n;
    while (pos[cur] & (n - 1)) putb(0);
}
static void equ(const char *name)
{
    val_t v;
    expr(&v);
    define(name, v.v, v.sec, 0, v.lab);
}
static void directive(const char *d)
{
    static const char *const secn[NSEC] = { ".text", ".rodata", ".data", ".bss" };
    char nm[34];
    int i;
    for (i = 0; i < NSEC; i++) if (!strcmp(d, secn[i])) { cur = i; return; }
    if (!strcmp(d, ".section")) {
        if (!ident(nm)) { err("a section name is needed"); return; }
        for (i = 0; i < NSEC; i++) if (!strncmp(nm, secn[i], strlen(secn[i]))) { cur = i; return; }
        err2("an unknown section: ", nm);
    } else if (!strcmp(d, ".global") || !strcmp(d, ".globl") || !strcmp(d, ".extern") || !strcmp(d, ".weak")) {
        return;                                  /* one source: every name is known to it */
    } else if (!strcmp(d, ".equ") || !strcmp(d, ".set")) {
        if (!ident(nm)) { err("a name is needed"); return; }
        skipws();
        if (*p != ',') { err(".equ name,value"); return; }
        p++;
        equ(nm);
    } else if (!strcmp(d, ".word") || !strcmp(d, ".short") || !strcmp(d, ".byte") || !strncmp(d, ".asci", 5) || !strcmp(d, ".string")) {
        int w = !strcmp(d, ".byte") ? 1 : 2, z = strcmp(d, ".ascii") != 0, isstr = d[1] == 'a' || (d[1] == 's' && d[2] == 't');
        for (;;) {
            skipws();
            if (!*p) break;
            if (*p == '"' && (isstr || w == 1)) {
                p++;
                while (*p && *p != '"') putb(esc_char());
                if (*p == '"') p++; else err("a string is not closed");
                if (isstr && z) putb(0);
            } else if (isstr) { err("a string is needed"); return; }
            else {
                val_t v;
                expr(&v);
                if (w == 2) putw_(word_of(&v));
                else {
                    long x = address_of(&v);
                    if (emitting && (x < -128 || x > 255)) err("the value does not fit in a byte");
                    putb((unsigned)x & 255);
                }
            }
            skipws();
            if (*p != ',') break;
            p++;
        }
    } else if (!strcmp(d, ".space") || !strcmp(d, ".skip")) {
        long n = const_expr(), fill = 0;
        skipws();
        if (*p == ',') { p++; fill = const_expr(); }
        if (n < 0 || n > 0x9000L) { err("bad .space"); return; }
        while (n--) putb((unsigned)fill & 255);
    } else if (!strcmp(d, ".even")) do_align(2);
    else if (!strcmp(d, ".align")) do_align(const_expr());
    else { err2("not supported: ", d); return; }
    skipws();
    if (*p) err2("junk at the end of the line: ", p);
}

static void statement(char *line)
{
    char nm[34], *c;
    const char *s;
    int q = 0, i;
    for (c = line; *c; c++) {                    /* cut the comment */
        if (q) { if (*c == '\\' && c[1]) c++; else if (*c == q) q = 0; continue; }
        if (*c == '"' || *c == '\'') { q = *c; continue; }
        if (*c == ';' || (*c == '/' && c[1] == '/')) { *c = 0; break; }
    }
    p = line;
    for (;;) {                                   /* labels, name = value */
        skipws();
        if (isdig((unsigned char)*p) && p[1] == ':') {
            int n = *p - '0';
            numname(nm, n, ++numlab[n]);
            define(nm, pos[cur], cur, 1, 0);
            p += 2;
            continue;
        }
        s = p;
        if (!ident(nm)) break;
        skipws();
        if (*p == ':') { p++; define(nm, pos[cur], cur, 1, 0); continue; }
        if (*p == '=') { p++; equ(nm); return; }
        p = s;
        break;
    }
    skipws();
    if (!*p) return;
    for (i = 0; *p && *p != ' ' && *p != '\t'; p++) if (i < 15) nm[i++] = *p >= 'A' && *p <= 'Z' ? *p + 32 : *p;
    nm[i] = 0;
    skipws();
    if (nm[0] == '.') directive(nm); else instruction(nm);
}

static void run_pass(void)                       /* the whole source once; lines end with LF, CR or CR LF */
{
    static unsigned char in[512];
    static char line[256];
    long at = 0;
    int n, i, len = 0, last = 0;
    memset(pos, 0, sizeof pos);
    memset(numlab, 0, sizeof numlab);
    memset(nlg, 0, sizeof nlg);
    cur = S_TEXT; nbr = 0; line_no = 1;
    while ((n = f_read(src, at, in, sizeof in)) > 0) {
        at += n;
        for (i = 0; i < n; i++) {
            int c = in[i];
            if (c == '\n' && last == '\r') { last = c; continue; }
            last = c;
            if (c == '\n' || c == '\r') { line[len] = 0; statement(line); len = 0; line_no++; }
            else if (len < (int)sizeof line - 1) line[len++] = c;
            else if (len == sizeof line - 1) { err("the line is too long"); len++; }
        }
    }
    if (n < 0) die2("as: cannot read ", src);
    if (len) { if (len > (int)sizeof line - 1) len = sizeof line - 1; line[len] = 0; statement(line); }
}

static long align_to(long v, long a) { return (v + a - 1) & ~(a - 1); }
static void place(void)
{
    base[S_TEXT] = TEXT_BASE;
    base[S_RODATA] = align_to(base[S_TEXT] + size[S_TEXT], salign[S_RODATA]);
    base[S_DATA] = align_to(base[S_RODATA] + size[S_RODATA], 4096);
    base[S_BSS] = align_to(base[S_DATA] + size[S_DATA], salign[S_BSS]);
}

static void assemble(void)
{
    long tsize, dsize, dmem, entry;
    sym_t *s;
    int i;
    for (i = 0; i < NSEC; i++) salign[i] = 2;
    place();
    for (pass = 1; ; pass++) {
        long old[NSEC];
        int same;
        if (pass > 40) die2("as: the layout does not settle", "");
        changed = 0;
        memcpy(old, size, sizeof old);
        run_pass();
        if (nerr) quit(1);
        memcpy(size, pos, sizeof size);
        same = !changed && !memcmp(old, size, sizeof old);
        for (i = 0; i < (int)sizeof lg; i++) {                 /* (a long branch stays long) */
            if (nlg[i] & ~lg[i]) same = 0;
            lg[i] |= nlg[i];
        }
        place();
        if (same && pass > 1) break;
    }
    tsize = base[S_RODATA] + size[S_RODATA] - TEXT_BASE;
    dsize = size[S_DATA];
    dmem = base[S_BSS] + size[S_BSS] - base[S_DATA];
    if (16 + tsize + dsize > EXEC_MAX || (dmem && base[S_DATA] + dmem > DATA_END)) die2("as: the program is too big", "");
    s = sym_get("_start");
    entry = s->def ? base[s->sec < 0 ? 0 : s->sec] + s->v : TEXT_BASE;

    if (f_create(outp)) die2("as: cannot write ", outp);
    outmade = 1;
    {
        unsigned h[8];
        h[0] = 0x5859; h[1] = (unsigned)entry; h[2] = (unsigned)TEXT_BASE; h[3] = (unsigned)tsize;
        h[4] = dmem ? (unsigned)base[S_DATA] : 0; h[5] = (unsigned)dsize; h[6] = (unsigned)dmem; h[7] = 0x2000;
        for (i = 0; i < 8; i++) { rawb(h[i] & 255); rawb(h[i] >> 8 & 255); }
    }
    emitting = 1;
    for (i = S_RODATA; i <= S_DATA; i++)
        if (!(side[i] = malloc((unsigned)size[i] + 1))) die2("as: out of memory", "");
    pass++;                                      /* (.equ: defined above this line, as in the layout passes) */
    run_pass();
    if (nerr) quit(1);
    for (i = (int)(base[S_RODATA] - base[S_TEXT] - size[S_TEXT]); i > 0; i--) rawb(0);
    for (i = 0; i < (int)size[S_RODATA]; i++) rawb(side[S_RODATA][i]);
    for (i = 0; i < (int)size[S_DATA]; i++) rawb(side[S_DATA][i]);
    flush();
    outmade = 0;
    say(outp); say(": "); say_num((unsigned long)ofs); say(" bytes\n");
}

static void quit(int code)
{
    if (outmade) f_remove(outp);                 /* no output when there are errors */
    exit(code);
}

static void set_names(const char *s)
{
    int n = strlen(s);
    if (n < 3 || n >= (int)sizeof src || strcmp(s + n - 2, ".s")) die2("as: a name that ends in .s is needed: ", s);
    strcpy(src, s);
    strcpy(outp, s);
    outp[n - 2] = 0;
}

#ifdef PC_HOST
int main(int argc, char **argv)
{
    if (argc != 2) die2("usage: as file.s", "");
    set_names(argv[1]);
    assemble();
    return 0;
}
#else
int main(void)
{
    static char name[64];
    int n = 0, c;
    say("source: ");
    for (;;) {                                   /* (the console gives raw keys) */
        c = getchar();
        if (c == '\r' || c == '\n') break;
        if (c == 3 || c == 4) { putchar('\n'); return 130; }
        if (c == 8 || c == 127) { if (n) { n--; say("\b \b"); } continue; }
        if (c > ' ' && n < (int)sizeof name - 1) { name[n++] = c; putchar(c); ysd_flush(); }
    }
    putchar('\n');
    name[n] = 0;
    set_names(name);
    assemble();
    return 0;
}
#endif
