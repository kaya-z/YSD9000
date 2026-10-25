/* ============================================================
 * YSD9000_poc  mk09/dev/as9.c
 * Version : 0.1.0
 * Date    : 2026-10-26
 * History :
 *   0.1.0  2026-10-26  Initial release.
 * ============================================================ */
/* as9 : the assembler of MK09 (the program "as" in /BIN).  It reads the same assembly language as the cross assembler src/as/as.c and writes the
 * same YOF1 objects, but it keeps almost nothing in memory: the source is read again for every pass (the layout passes decide the length of the
 * branches, a last pass writes the code), so a source file can be as long as the disk allows.  The memory holds the symbol table only.
 *
 * Not supported (the cross assembler has them): .macro, .rept, .incbin, label differences in .space / .org.
 * The object is written through two temporary files "<out>.tmd" (the code, in chunks) and "<out>.tmr" (the relocations; the extension of the output name is replaced), which are removed at the end.
 * The order of the symbols and the relocations in the object is different from that of the cross assembler (the contents are the same). */
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "yof.h"
#include "ysd_isa.h"

#include "a9lib.h"

#define LINEMAX 255
#define IDMAX   48
#define MAXSEC  8
#define MAXSRC  8
#define HASH    256
#define MAXCOND 16
#define MAXINC  4
#define CHUNK   100

/* ------------------------------------------------------------------ symbols */
enum { SK_UNDEF, SK_LABEL, SK_EQU, SK_REG, SK_COMMON };
/* (16 bytes and the name behind: the memory is the limit of the assembler) */
typedef struct sym {
    struct sym *next;
    char *name;
    struct sym *base;           /* EQU: value = base + off (base NULL: a constant) */
    uint32_t off;               /* label: offset in its section; common: size; EQU: the value (a signed number); register: --- */
    int16_t outidx;
    uint8_t defp;               /* the pass of the last definition */
    uint8_t kind, bind, sec, reg, late;     /* reg: the register of an alias, the alignment of a common */
} sym_t;

static sym_t *htab[HASH];

static unsigned hash(const char *s) { unsigned h = 5381; while (*s) h = h * 33 + (unsigned char)*s++; return h % HASH; }
static sym_t *sym_find(const char *n)
{
    for (sym_t *s = htab[hash(n)]; s; s = s->next) if (!strcmp(s->name, n)) return s;
    return NULL;
}
static void *xm(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) { fputs("as: out of memory\n", stderr); exit(1); }
    return p;
}
/* the symbols are never freed: they come from blocks of 1 KB (no header of malloc for each of them) */
static char *symblk; static unsigned symleft;
static sym_t *symalloc(size_t n)
{
    char *p;
    n = (n + 1) & ~(size_t)1;
    if (n > symleft) { symblk = xm(1024); symleft = 1024; }
    p = symblk; symblk += n; symleft -= n;
    return (sym_t *)p;
}
static sym_t *sym_get(const char *n)
{
    sym_t *s = sym_find(n);
    unsigned h;
    size_t l;
    if (s) return s;
    l = strlen(n);
    s = symalloc(sizeof(sym_t) + l + 1);
    memset(s, 0, sizeof *s);
    s->name = (char *)(s + 1);
    memcpy(s->name, n, l + 1);
    s->outidx = -1;
    h = hash(n);
    s->next = htab[h]; htab[h] = s;
    return s;
}

/* ----------------------------------------------------------------- sections */
typedef struct { char *name; uint32_t flags, align, size, cur; int secsym; } sec_t;
static sec_t secs[MAXSEC];
static int nsecs, cur;

static int sec_find(const char *name, uint32_t flags)
{
    int i;
    for (i = 0; i < nsecs; i++) if (!strcmp(secs[i].name, name)) return i;
    if (nsecs == MAXSEC) { fputs("as: too many sections\n", stderr); exit(1); }
    secs[nsecs].name = strcpy(xm(strlen(name) + 1), name);
    secs[nsecs].flags = flags;
    secs[nsecs].align = 2;
    secs[nsecs].secsym = -1;
    return nsecs++;
}

/* -------------------------------------------------------------------- state */
static int pass, emit, changed, nerrors, opt_g;
static const char *cur_file; static int cur_line;
static int numlab[10], dotn;
static uint8_t *brbits; static unsigned brcap, brn;     /* the long form of the branches (a bit for each) */
static const char *incdirs[MAXINC]; static int nincdirs;

static void vmsg(const char *fmt, va_list ap)
{
    char m[160];
    a9_snprintf(m, sizeof m, "%s:%d: error: ", cur_file ? cur_file : "<asm>", cur_line);
    fputs(m, stderr);
    a9_vsn(m, sizeof m, fmt, ap);
    fputs(m, stderr);
    fputc('\n', stderr);
}
/* a syntax error: reported in the first pass (the later passes see the same) and in the last one */
static void err(const char *fmt, ...)
{
    va_list ap;
    if (pass != 1 && !emit) return;
    va_start(ap, fmt); vmsg(fmt, ap); va_end(ap);
    if (++nerrors >= 25) { fputs("too many errors\n", stderr); exit(1); }
}
/* an error that needs the final values: only the last pass can know */
static void errf(const char *fmt, ...)
{
    va_list ap;
    if (!emit) return;
    va_start(ap, fmt); vmsg(fmt, ap); va_end(ap);
    if (++nerrors >= 25) { fputs("too many errors\n", stderr); exit(1); }
}

/* ------------------------------------------------------------------- output */
static FILE *fd_, *fr_;                 /* code chunks, relocations */
static char chunk[CHUNK]; static int nchunk, chunksec = -1;
static uint32_t nrel;
typedef struct { char *name; int32_t sect; uint32_t value; uint8_t bind; uint32_t size; } osym_t;
static osym_t *osym; static int nosym, cosym;

static void flush_chunk(void)
{
    if (nchunk) {
        fputc(chunksec, fd_); fputc(nchunk, fd_);
        fwrite(chunk, 1, nchunk, fd_);
        nchunk = 0;
    }
}
static void put_byte(int b)
{
    if (nchunk == CHUNK) flush_chunk();
    chunksec = cur;
    chunk[nchunk++] = b;
}
static void put16(uint16_t v) { put_byte(v & 0xFF); put_byte(v >> 8); }
/* bytes for a section that is switched to: the chunk belongs to one section */
static void begin_data(void)
{
    if (nchunk && chunksec != cur) flush_chunk();
}
static void w32(FILE *f, uint32_t v) { fputc(v & 0xFF, f); fputc((v >> 8) & 0xFF, f); fputc((v >> 16) & 0xFF, f); fputc((v >> 24) & 0xFF, f); }

static int new_osym(const char *name, int32_t sect, uint32_t value, int bind, uint32_t size)
{
    if (nosym == cosym) {
        cosym = cosym ? cosym * 2 : 32;
        osym = realloc(osym, sizeof(osym_t) * cosym);
        if (!osym) { fputs("as: out of memory\n", stderr); exit(1); }
    }
    osym[nosym].name = (char *)name; osym[nosym].sect = sect; osym[nosym].value = value;
    osym[nosym].bind = bind; osym[nosym].size = size;
    return nosym++;
}
static int out_sym(sym_t *s)
{
    int32_t sect = SYM_UNDEF; uint32_t value = 0, size = 0; int bind;
    if (s->outidx >= 0) return s->outidx;
    bind = s->bind;
    if (s->kind == SK_UNDEF && !bind) bind = BIND_GLOBAL;
    switch (s->kind) {
    case SK_LABEL: sect = s->sec; value = s->off; break;
    case SK_COMMON: sect = SYM_COMMON; value = s->reg; size = s->off; break;
    case SK_EQU: if (!s->base) { sect = SYM_ABS; value = (int32_t)s->off; } break;
    }
    s->outidx = new_osym(s->name, sect, value, bind, size);
    return s->outidx;
}
static int sec_symbol(int sidx)
{
    sec_t *sc = &secs[sidx];
    if (sc->secsym < 0) sc->secsym = new_osym(sc->name, sidx, 0, BIND_LOCAL, 0);
    return sc->secsym;
}

/* --------------------------------------------------------------- expressions */
typedef struct { sym_t *sym; int32_t add; uint8_t late; } val_t;   /* late: the value is not known at this place of the source (the cross assembler would not have folded it) */
enum { T_OROR = 256, T_ANDAND, T_EQ, T_NE, T_LE, T_GE, T_SHL, T_SHR };

static const char *skipws(const char *p) { while (*p == ' ' || *p == '\t') p++; return p; }
static int isidc(int c) { return isalnum(c) || c == '_' || c == '.' || c == '$'; }
static int isids(int c) { return isalpha(c) || c == '_' || c == '.' || c == '$'; }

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

static void define_label(sym_t *s);
static int parse_expr(const char **pp, val_t *v);

static int reg_lookup(const char *n)
{
    sym_t *s;
    if (n[0] == 'r' && isdigit((unsigned char)n[1])) {
        char *e; long v = strtol(n + 1, &e, 10);
        if (!*e && v >= 0 && v <= 15 && (n[1] != '0' || !n[2])) return (int)v;
    }
    if (!strcmp(n, "sp")) return 15;
    s = sym_find(n);
    if (s && s->kind == SK_REG) return s->reg;
    return -1;
}

static int sym_value(sym_t *s, val_t *v)
{
    if (s->kind == SK_EQU) {
        v->sym = s->base; v->add = (int32_t)s->off;
        v->late = s->late || s->defp != pass;
        return 0;
    }
    if (s->kind == SK_REG) { errf("register '%s' used in expression", s->name); return -1; }
    v->sym = s; v->add = 0; v->late = 0;
    return 0;
}

static int parse_primary(const char **pp, val_t *v)
{
    const char *p = skipws(*pp);
    int r = 0;
    v->sym = NULL; v->add = 0; v->late = 0;
    if (*p == '(') {
        p++;
        r = parse_expr(&p, v);
        p = skipws(p);
        if (*p != ')') err("missing ')'"); else p++;
    } else if (*p == '-' || *p == '~' || *p == '!' || *p == '+') {
        int op = *p++;
        r = parse_primary(&p, v);
        if (!r && op != '+') {
            if (v->sym) { errf("invalid operation on relocatable value"); r = -1; }
            else v->add = op == '-' ? -v->add : op == '~' ? ~v->add : !v->add;
        }
    } else if (*p == '\'') {
        p++;
        v->add = esc_char(&p);
        if (*p == '\'') p++; else err("bad character constant");
    } else if (isdigit((unsigned char)*p) || (*p == '$' && isxdigit((unsigned char)p[1]))) {
        char *end; long n;
        if (*p == '$') n = strtol(p + 1, &end, 16);
        else if (p[0] == '0' && (p[1] == 'b' || p[1] == 'B') && (p[2] == '0' || p[2] == '1')) n = strtol(p + 2, &end, 2);
        else if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) n = strtol(p + 2, &end, 16);
        else n = strtol(p, &end, 10);
        if (*end && (*end == 'b' || *end == 'f') && !isidc((unsigned char)end[1]) && p[1] != 'x' && n >= 0 && n <= 9 && end == p + 1) {
            char nm[32];
            snprintf(nm, sizeof nm, ".Ln%d$%d", (int)n, numlab[n] + (*end == 'f' ? 1 : 0));
            r = sym_value(sym_get(nm), v);
            end++;
        } else v->add = (int32_t)n;
        p = end;
    } else if (isids((unsigned char)*p)) {
        const char *s = p;
        char nm[IDMAX]; size_t l;
        while (isidc((unsigned char)*p)) p++;
        l = p - s;
        if (l >= sizeof nm) { err("symbol name too long"); l = sizeof nm - 1; }
        memcpy(nm, s, l); nm[l] = 0;
        if (nm[0] == '.' && nm[1] == 0) {
            char t[24];
            sym_t *ds;
            snprintf(t, sizeof t, ".Ldot%d", dotn++);
            ds = sym_get(t);
            define_label(ds);
            r = sym_value(ds, v);
        } else r = sym_value(sym_get(nm), v);
    } else {
        err("syntax error in expression near '%.12s'", p);
        r = -1;
        if (*p) p++;
    }
    *pp = p;
    return r;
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
static int combine(int op, const val_t *a, const val_t *b, val_t *v)
{
    v->sym = NULL; v->late = a->late || b->late;
    if (op == '+') {
        if (a->sym && b->sym) { errf("cannot add two relocatable values"); return -1; }
        v->sym = a->sym ? a->sym : b->sym; v->add = a->add + b->add; return 0;
    }
    if (op == '-') {
        if (b->sym) {
            if (emit && a->sym && a->sym->kind == SK_LABEL && b->sym->kind == SK_LABEL && a->sym->sec == b->sym->sec) {
                v->add = (int32_t)(a->sym->off + a->add) - (int32_t)(b->sym->off + b->add); v->late = 1; return 0;
            }
            if (emit) errf("invalid subtraction of relocatable values");
            v->late = 1;
            return -1;
        }
        v->sym = a->sym; v->add = a->add - b->add; return 0;
    }
    if (a->sym || b->sym) { errf("invalid operation on relocatable value"); return -1; }
    switch (op) {
    case '*': v->add = a->add * b->add; break;
    case '/': if (!b->add) { errf("division by zero"); return -1; } v->add = a->add / b->add; break;
    case '%': if (!b->add) { errf("division by zero"); return -1; } v->add = a->add % b->add; break;
    case '&': v->add = a->add & b->add; break; case '|': v->add = a->add | b->add; break; case '^': v->add = a->add ^ b->add; break;
    case T_SHL: v->add = (int32_t)((uint32_t)a->add << (b->add & 31)); break;
    case T_SHR: v->add = (int32_t)((uint32_t)a->add >> (b->add & 31)); break;
    case T_EQ: v->add = a->add == b->add; break; case T_NE: v->add = a->add != b->add; break;
    case '<': v->add = a->add < b->add; break; case '>': v->add = a->add > b->add; break;
    case T_LE: v->add = a->add <= b->add; break; case T_GE: v->add = a->add >= b->add; break;
    case T_ANDAND: v->add = a->add && b->add; break; case T_OROR: v->add = a->add || b->add; break;
    }
    return 0;
}
static int parse_binary(const char **pp, int minp, val_t *l)
{
    int r = parse_primary(pp, l);
    for (;;) {
        const char *p = skipws(*pp);
        int len, op = binop_at(p, &len), r2;
        val_t b, res;
        if (!op || prec(op) < minp) break;
        *pp = p + len;
        r2 = parse_binary(pp, prec(op) + 1, &b);
        if (r || r2) { r = -1; l->late = 1; continue; }
        r = combine(op, l, &b, &res);
        if (r) l->late = 1; else *l = res;
    }
    return r;
}
static int parse_expr(const char **pp, val_t *v) { return parse_binary(pp, 1, v); }

/* a constant that is needed now (.if, .align, .space ...) */
static int const_now(const char **pp, int32_t *out)
{
    val_t v;
    if (parse_expr(pp, &v)) return -1;
    if (v.sym) { errf("constant expression required"); return -1; }
    *out = v.add;
    return 0;
}

/* ------------------------------------------------------------------ operands */
enum { OPK_NONE, OPK_REG, OPK_IMM, OPK_IND, OPK_IDX, OPK_POST, OPK_PRE, OPK_ABS, OPK_BARE, OPK_LIST };
typedef struct { int kind, reg, force16, mask, vok; val_t v; char name[12]; } opnd_t;

static int parse_reg_at(const char **pp)
{
    const char *p = skipws(*pp), *s;
    char nm[24]; size_t l; int r;
    if (!isids((unsigned char)*p)) return -1;
    s = p;
    while (isidc((unsigned char)*p)) p++;
    l = p - s;
    if (l >= sizeof nm) return -1;
    memcpy(nm, s, l); nm[l] = 0;
    r = reg_lookup(nm);
    if (r >= 0) *pp = p;
    return r;
}

static void parse_operand(const char **pp, opnd_t *o)
{
    const char *p = skipws(*pp);
    memset(o, 0, sizeof *o);
    o->reg = -1;
    if (!*p) { o->kind = OPK_NONE; return; }
    if (*p == '{') {
        p++;
        o->kind = OPK_LIST;
        for (;;) {
            int r = parse_reg_at(&p), r2, i;
            if (r < 0) { err("register expected in list"); break; }
            r2 = r;
            p = skipws(p);
            if (*p == '-') { p++; r2 = parse_reg_at(&p); if (r2 < 0) { err("register expected"); break; } }
            for (i = r; i <= r2; i++) o->mask |= 1 << i;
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
        o->vok = !parse_expr(&p, &o->v);
    } else if (*p == '-' && *skipws(p + 1) == '[') {
        int r;
        p = skipws(p + 1) + 1;
        r = parse_reg_at(&p);
        if (r < 0) err("register expected in -[...]");
        p = skipws(p);
        if (*p == ']') p++; else err("missing ']'");
        o->kind = OPK_PRE; o->reg = r;
    } else if (*p == '[') {
        const char *q;
        int r;
        p++;
        q = p;
        r = parse_reg_at(&q);
        if (r >= 0) {
            p = skipws(q);
            o->reg = r;
            if (*p == '+' || *p == '-') {
                if (*p == '+') p++;
                o->vok = !parse_expr(&p, &o->v);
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
            o->vok = !parse_expr(&p, &o->v);
            p = skipws(p);
            if (*p == ']') p++; else err("missing ']'");
        }
    } else {
        int r = parse_reg_at(&p);
        if (r >= 0) { o->kind = OPK_REG; o->reg = r; }
        else {
            const char *s = p;
            o->kind = OPK_BARE;
            o->vok = !parse_expr(&p, &o->v);
            if (isids((unsigned char)*s)) {      /* a plain name (the special registers of mfsr / mtsr) */
                const char *q = s;
                while (isidc((unsigned char)*q)) q++;
                if (q == p && q - s < (int)sizeof o->name) { memcpy(o->name, s, q - s); o->name[q - s] = 0; }
            }
        }
    }
    *pp = p;
}

/* ----------------------------------------------------------- code and layout */
/* the new place in the section */
static void adv(uint32_t n) { secs[cur].cur += n; }

static void add_reloc(uint32_t off, int type, const val_t *v)
{
    sym_t *s = v->sym;
    int sym; int32_t addend;
    if (s->kind == SK_LABEL && s->bind == BIND_LOCAL) { sym = sec_symbol(s->sec); addend = (int32_t)s->off + v->add; }
    else { sym = out_sym(s); addend = v->add; }
    w32(fr_, cur); w32(fr_, off); w32(fr_, type); w32(fr_, (uint32_t)sym); w32(fr_, (uint32_t)addend);
    nrel++;
}

enum { EK_NONE, EK_ABS16, EK_PCREL16 };

/* one instruction: the first word w, nw words, an extension word from v (ok: the expression could be evaluated) */
static void put_insn(uint16_t w, int nw, int ekind, const val_t *v, int vok, int absconst)
{
    uint32_t at = secs[cur].cur;
    adv(nw * 2);
    if (!emit) return;
    begin_data();
    put16(w);
    if (nw == 2) {
        if (!vok) { put16(0); return; }
        if (ekind == EK_ABS16) {
            if (v->sym) {
                if (absconst) errf("constant required");
                else add_reloc(at + 2, R_ABS16, v);
                put16(0);
            } else {
                if (v->add < -32768 || v->add > 65535) errf("value %ld does not fit in 16 bits", (long)v->add);
                put16(v->add & 0xFFFF);
            }
        } else {    /* EK_PCREL16 */
            if (!v->sym) { errf("pc-relative operand must be a label"); put16(0); }
            else if (v->sym->kind == SK_LABEL && v->sym->sec == cur) put16(((int32_t)v->sym->off + v->add - (int32_t)(at + 4)) & 0xFFFF);
            else { add_reloc(at + 2, R_PCREL16, v); put16(0); }
        }
    }
}

/* a conditional branch: the short form unless the layout passes found that it does not reach */
static void put_bcc(int cc, const val_t *v, int vok)
{
    uint32_t at = secs[cur].cur;
    unsigned b = brn++;
    int lng;
    if (b >= brcap * 8) {
        unsigned nc = brcap ? brcap * 2 : 64;
        brbits = realloc(brbits, nc);
        if (!brbits) { fputs("as: out of memory\n", stderr); exit(1); }
        memset(brbits + brcap, 0, nc - brcap);
        brcap = nc;
    }
    lng = (brbits[b >> 3] >> (b & 7)) & 1;
    if (!lng && !emit) {
        int ok = 0;
        if (vok && v->sym && (v->sym->kind == SK_LABEL || (v->sym->kind == SK_UNDEF && pass == 1)) ) {
            if (v->sym->kind == SK_LABEL && v->sym->sec == cur) {
                int32_t d = (int32_t)(v->sym->off + v->add) - (int32_t)(at + 2);
                if (!(d & 1) && d / 2 >= -256 && d / 2 <= 255) ok = 1;
            } else if (v->sym->kind == SK_UNDEF) { ok = 1; changed = 1; }      /* not yet known in the first pass: once more */
        }
        if (!ok) { brbits[b >> 3] |= 1 << (b & 7); lng = 1; changed = 1; }
    }
    adv(lng ? 4 : 2);
    if (!emit) return;
    begin_data();
    if (!lng) {
        if (!vok || !v->sym) { errf("branch target must be a label"); put16(0); return; }
        put16(I_ENC_BCC(cc, ((int32_t)v->sym->off + v->add - (int32_t)(at + 2)) / 2));
    } else {
        put16(I_ENC(OP_JMP, cc, 0, M_IMM16));
        if (vok && v->sym) { add_reloc(at + 2, R_ABS16, v); put16(0); }
        else if (vok) put16(v->add & 0xFFFF);
        else put16(0);
    }
}

static void define_label(sym_t *s)
{
    uint32_t off = secs[cur].cur;
    if (s->kind == SK_EQU || s->kind == SK_COMMON || s->kind == SK_REG || (s->kind == SK_LABEL && s->defp == pass)) { err("symbol '%s' redefined", s->name); return; }
    if (s->kind != SK_LABEL || s->off != off || s->sec != cur) changed = 1;
    s->kind = SK_LABEL; s->sec = cur; s->off = off; s->defp = pass;
}

/* --------------------------------------------------------------- instructions */
typedef enum {
    K_ALU, K_SHIFT, K_LDB, K_ST, K_MULDIV, K_UNARY, K_JMP, K_LEA, K_XCHG, K_CTL, K_TRAP,
    K_MFSR, K_MTSR, K_MAPW, K_MAPR, K_LDU, K_STU, K_PUSHM, K_POPM, K_PUSH, K_POP, K_CLR,
    K_SETCC, K_BCC, K_TSTR
} kind_t;
typedef struct { const char *name; uint8_t k, op, sub; } mn_t;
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
    int i;
    for (i = 0; i < 16; i++) if (!strcmp(n, ysd_cc_names[i])) return i;
    if (!strcmp(n, "hs")) return CC_CS;
    if (!strcmp(n, "lo")) return CC_CC;
    if (!strcmp(n, "z")) return CC_EQ;
    if (!strcmp(n, "nz")) return CC_NE;
    if (!strcmp(n, "c")) return CC_CS;
    if (!strcmp(n, "nc")) return CC_CC;
    if (!strcmp(n, "ra") || !strcmp(n, "mp")) return CC_AL;
    return -1;
}

static int try_const(const opnd_t *o, int32_t *out)
{
    if (!o->vok || o->v.sym || o->v.late) return -1;
    *out = o->v.add;
    return 0;
}

/* the operand as the source of an instruction: (x, b) and whether it has an extension word taken from the operand */
static int enc_src(const opnd_t *o, int shift, int *x, int *b, int *ek)
{
    *ek = EK_NONE; *b = 0;
    switch (o->kind) {
    case OPK_REG:  *x = M_REG; *b = o->reg; return 0;
    case OPK_IMM: {
        int32_t v;
        if (!o->force16 && try_const(o, &v) == 0) {
            int16_t s = (int16_t)(v & 0xFFFF);
            if (shift ? (v >= 0 && v <= 15) : (s >= -8 && s <= 7)) { *x = M_IMM4; *b = shift ? (v & 15) : (s & 15); return 0; }
        }
        *x = M_IMM16; *ek = EK_ABS16; return 0;
    }
    case OPK_IND:  *x = M_IND; *b = o->reg; return 0;
    case OPK_IDX:  *x = M_IDX; *b = o->reg; *ek = EK_ABS16; return 0;
    case OPK_POST: *x = M_POSTINC; *b = o->reg; return 0;
    case OPK_PRE:  *x = M_PREDEC; *b = o->reg; return 0;
    case OPK_ABS:  *x = M_ABS; *ek = EK_ABS16; return 0;
    }
    return -1;
}

static void need_reg(const opnd_t *o, const char *m)
{
    if (o->kind != OPK_REG) err("%s: register operand expected", m);
}

static void assemble_insn(const char *mn, const char *args)
{
    const mn_t *m = NULL, *t;
    int cc = -1;
    int kind, op = 0, sub = 0;
    opnd_t o1, o2;
    const char *p = args;
    int x, b, ek;
    size_t n;

    for (t = mntab; t->name; t++) if (t->name[0] == mn[0] && !strcmp(t->name, mn)) { m = t; break; }
    if (m) { kind = m->k; op = m->op; sub = m->sub; }
    else {
        n = strlen(mn);
        if (n > 1 && mn[0] == 'j' && (cc = cc_lookup(mn + 1)) >= 0) { kind = K_JMP; op = OP_JMP; }
        else if (n > 4 && !strncmp(mn, "call", 4) && (cc = cc_lookup(mn + 4)) >= 0) { kind = K_JMP; op = OP_CALL; }
        else if (n > 3 && !strncmp(mn, "set", 3) && (cc = cc_lookup(mn + 3)) >= 0) { kind = K_SETCC; }
        else if (n > 1 && mn[0] == 'b' && (cc = cc_lookup(mn + 1)) >= 0) { kind = K_BCC; }
        else { err("unknown instruction '%s'", mn); return; }
    }
    parse_operand(&p, &o1);
    p = skipws(p);
    if (*p == ',') { p++; parse_operand(&p, &o2); } else memset(&o2, 0, sizeof o2);
    p = skipws(p);
    if (*p) err("junk after operands: '%s'", p);

    switch (kind) {
    case K_ALU: case K_SHIFT: case K_LDB: {
        if (op == OP_MOV && o1.kind >= OPK_IND && o1.kind <= OPK_ABS && o2.kind == OPK_REG) {   /* mov [mem],reg == st reg,[mem] */
            enc_src(&o1, 0, &x, &b, &ek);
            put_insn(I_ENC(OP_ST, o2.reg, b, x), ek ? 2 : 1, ek, &o1.v, o1.vok, 0);
            break;
        }
        need_reg(&o1, mn);
        if (o2.kind == OPK_NONE || o2.kind == OPK_BARE || o2.kind == OPK_LIST) { err("%s: bad source operand", mn); return; }
        if (enc_src(&o2, kind == K_SHIFT, &x, &b, &ek)) { err("%s: bad source operand", mn); return; }
        if (kind == K_LDB && x == M_IMM4) { x = M_IMM16; ek = EK_ABS16; }
        put_insn(I_ENC(op, o1.reg, b, x), ek ? 2 : 1, ek, &o2.v, o2.vok, 0);
        break;
    }
    case K_TSTR:   /* tst rd[,src] */
        need_reg(&o1, mn);
        if (o2.kind == OPK_NONE) { put_insn(I_ENC(OP_TST, o1.reg, o1.reg, M_REG), 1, EK_NONE, NULL, 0, 0); break; }
        if (enc_src(&o2, 0, &x, &b, &ek)) { err("%s: bad source operand", mn); return; }
        put_insn(I_ENC(OP_TST, o1.reg, b, x), ek ? 2 : 1, ek, &o2.v, o2.vok, 0);
        break;
    case K_ST:
        need_reg(&o1, mn);
        if (o2.kind < OPK_IND || o2.kind > OPK_ABS || o2.kind == OPK_BARE) { err("%s: memory destination expected", mn); return; }
        enc_src(&o2, 0, &x, &b, &ek);
        put_insn(I_ENC(op, o1.reg, b, x), ek ? 2 : 1, ek, &o2.v, o2.vok, 0);
        break;
    case K_PUSH:
        need_reg(&o1, mn);
        put_insn(I_ENC(OP_ST, o1.reg, 15, M_PREDEC), 1, EK_NONE, NULL, 0, 0);
        break;
    case K_POP:
        need_reg(&o1, mn);
        put_insn(I_ENC(OP_MOV, o1.reg, 15, M_POSTINC), 1, EK_NONE, NULL, 0, 0);
        break;
    case K_CLR:
        need_reg(&o1, mn);
        put_insn(I_ENC(OP_MOV, o1.reg, 0, M_IMM4), 1, EK_NONE, NULL, 0, 0);
        break;
    case K_MULDIV:
        need_reg(&o1, mn); need_reg(&o2, mn);
        put_insn(I_ENC(OP_MULDIV, o1.reg < 0 ? 0 : o1.reg, o2.reg < 0 ? 0 : o2.reg, sub), 1, EK_NONE, NULL, 0, 0);
        break;
    case K_UNARY:
        need_reg(&o1, mn);
        put_insn(I_ENC(OP_UNARY, o1.reg < 0 ? 0 : o1.reg, sub, 0), 1, EK_NONE, NULL, 0, 0);
        break;
    case K_JMP: {
        int acc = cc >= 0 ? cc : CC_AL;
        if (sub == 1 || o1.kind == OPK_BARE) {      /* jmpr / callr / label */
            if (o1.kind != OPK_BARE) { err("%s: label expected", mn); return; }
            if (sub == 1) put_insn(I_ENC(op, acc, 0, M_PCREL), 2, EK_PCREL16, &o1.v, o1.vok, 0);
            else put_insn(I_ENC(op, acc, 0, M_IMM16), 2, EK_ABS16, &o1.v, o1.vok, 0);
            break;
        }
        if (o1.kind == OPK_IMM) { put_insn(I_ENC(op, acc, 0, M_IMM16), 2, EK_ABS16, &o1.v, o1.vok, 0); break; }
        if (o1.kind == OPK_NONE || o1.kind == OPK_LIST || enc_src(&o1, 0, &x, &b, &ek)) { err("%s: bad target", mn); return; }
        put_insn(I_ENC(op, acc, b, x), ek ? 2 : 1, ek, &o1.v, o1.vok, 0);
        break;
    }
    case K_BCC:
        if (o1.kind != OPK_BARE) { err("%s: label expected", mn); return; }
        put_bcc(cc, &o1.v, o1.vok);
        break;
    case K_SETCC:
        need_reg(&o1, mn);
        put_insn(I_ENC(OP_SCC, o1.reg, cc, 0), 1, EK_NONE, NULL, 0, 0);
        break;
    case K_LEA:
        need_reg(&o1, mn);
        if (o2.kind == OPK_BARE) { put_insn(I_ENC(OP_LEA, o1.reg, 0, M_PCREL), 2, EK_PCREL16, &o2.v, o2.vok, 0); break; }
        if (o2.kind == OPK_IND) { put_insn(I_ENC(OP_LEA, o1.reg, o2.reg, M_IND), 1, EK_NONE, NULL, 0, 0); break; }
        if (o2.kind == OPK_IDX) { put_insn(I_ENC(OP_LEA, o1.reg, o2.reg, M_IDX), 2, EK_ABS16, &o2.v, o2.vok, 0); break; }
        err("lea: [reg], [reg+disp] or label expected");
        break;
    case K_XCHG:
        need_reg(&o1, mn);
        if (o2.kind == OPK_REG) { put_insn(I_ENC(OP_XCHG, o1.reg, o2.reg, M_REG), 1, EK_NONE, NULL, 0, 0); break; }
        if (o2.kind >= OPK_IND && o2.kind <= OPK_ABS) {
            enc_src(&o2, 0, &x, &b, &ek);
            put_insn(I_ENC(OP_XCHG, o1.reg, b, x), ek ? 2 : 1, ek, &o2.v, o2.vok, 0);
            break;
        }
        err("xchg: register or memory operand expected");
        break;
    case K_CTL:
        put_insn(I_ENC(OP_SYS, sub, 0, SYS_CTL), 1, EK_NONE, NULL, 0, 0);
        break;
    case K_TRAP: {
        int32_t v;
        if (o1.kind != OPK_IMM || !o1.vok || o1.v.sym || (v = o1.v.add) < 0 || v > 15) { err("trap #n (0..15) expected"); return; }
        put_insn(I_ENC(OP_SYS, v, 0, SYS_TRAP), 1, EK_NONE, NULL, 0, 0);
        break;
    }
    case K_MFSR: case K_MTSR: {
        opnd_t *rr = kind == K_MFSR ? &o1 : &o2, *sr = kind == K_MFSR ? &o2 : &o1;
        int srn = -1, i;
        need_reg(rr, mn);
        if (sr->kind == OPK_BARE && sr->name[0]) {
            for (i = 0; i < 16; i++) if (!strcmp(sr->name, ysd_sr_names[i])) srn = i;
        }
        if (srn < 0) {
            if (sr->kind == OPK_NONE || !sr->vok || sr->v.sym || sr->v.add < 0 || sr->v.add > 15) { err("%s: special register expected", mn); return; }
            srn = sr->v.add;
        }
        put_insn(I_ENC(OP_SYS, rr->reg, srn, kind == K_MFSR ? SYS_MFSR : SYS_MTSR), 1, EK_NONE, NULL, 0, 0);
        break;
    }
    case K_MAPW: case K_MAPR:
        need_reg(&o1, mn); need_reg(&o2, mn);
        put_insn(I_ENC(OP_SYS, o1.reg, o2.reg, kind == K_MAPW ? SYS_MAPW : SYS_MAPR), 1, EK_NONE, NULL, 0, 0);
        break;
    case K_LDU: case K_STU:
        need_reg(&o1, mn);
        if (o2.kind != OPK_IND) { err("%s: [reg] expected", mn); return; }
        put_insn(I_ENC(OP_SYS, o1.reg, o2.reg, kind == K_LDU ? SYS_LDU : SYS_STU), 1, EK_NONE, NULL, 0, 0);
        break;
    case K_PUSHM: case K_POPM: {
        val_t mv;
        int opc = kind == K_PUSHM ? OP_PUSHM : OP_POPM;
        if (o1.kind == OPK_LIST) { mv.sym = NULL; mv.add = o1.mask & 0x7FFF; mv.late = 0; put_insn(I_ENC(opc, 0, 0, 0), 2, EK_ABS16, &mv, 1, 1); }
        else if (o1.kind == OPK_IMM) put_insn(I_ENC(opc, 0, 0, 0), 2, EK_ABS16, &o1.v, o1.vok, 1);
        else { err("%s: #mask or {reglist} expected", mn); return; }
        break;
    }
    }
}

/* ---------------------------------------------------------------- directives */
static char *trim(char *s)
{
    char *e;
    while (*s == ' ' || *s == '\t') s++;
    e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}
static char *strip_comment(char *s)
{
    int q = 0;
    char *p;
    for (p = s; *p; p++) {
        if (q) { if (*p == '\\' && p[1]) p++; else if (*p == q) q = 0; continue; }
        if (*p == '"' || *p == '\'') { q = *p; continue; }
        if (*p == ';') { *p = 0; break; }
        if (*p == '/' && p[1] == '/') { *p = 0; break; }
    }
    return s;
}

/* bytes of a string constant, straight to the code (the sizes are the same in every pass) */
static int string_item(const char **pp, int zero)
{
    const char *p = skipws(*pp);
    uint32_t n = 0;
    uint32_t start = secs[cur].cur;
    (void)start;
    if (*p != '"') { err("string expected"); return -1; }
    p++;
    if (emit) begin_data();
    while (*p && *p != '"') { int c = esc_char(&p); n++; if (emit) put_byte(c); }
    if (*p == '"') p++; else err("unterminated string");
    if (zero) { n++; if (emit) put_byte(0); }
    adv(n);
    if (emit && (secs[cur].flags & SF_BSS) && n) errf("initialised data in bss section '%s'", secs[cur].name);
    *pp = p;
    return 0;
}

static int condstk[MAXCOND], condtop;     /* each: 1 active, 0 inactive-searching, 2 done/inactive */
static int is_active(void) { int i; for (i = 0; i < condtop; i++) if (condstk[i] != 1) return 0; return 1; }

/* a source is a file, or the lines of a macro / a .rept (kept in the memory until the end of the pass) */
typedef struct { FILE *f; const char *name; int line; char **lines; int n, i, reps; } src_t;
static src_t srcs[MAXSRC]; static int nsrc;

/* the memory for macros and .rept bodies: freed at the end of each pass */
typedef struct blk { struct blk *next; } blk_t;
static blk_t *arena;
static void *aalloc(size_t n)
{
    blk_t *b = xm(sizeof(blk_t) + n);
    b->next = arena; arena = b;
    return b + 1;
}
static char *astrdup(const char *s) { return strcpy(aalloc(strlen(s) + 1), s); }
static void arena_free(void) { while (arena) { blk_t *n = arena->next; free(arena); arena = n; } }

static int push_file(const char *path, int inc)
{
    FILE *f = fopen(path, "r");
    int i;
    char full[120];
    const char *used = path;
    for (i = 0; !f && inc && i < nincdirs; i++) {
        snprintf(full, sizeof full, "%s/%s", incdirs[i], path);
        f = fopen(full, "r");
        if (f) used = strcpy(xm(strlen(full) + 1), full);       /* (the name stays for the messages) */
    }
    if (!f) { err("cannot open '%s'", path); return -1; }
    if (nsrc == MAXSRC) { err("includes nested too deeply"); fclose(f); return -1; }
    memset(&srcs[nsrc], 0, sizeof srcs[nsrc]);
    srcs[nsrc].f = f; srcs[nsrc].name = used;
    nsrc++;
    return 0;
}
static int push_lines(char **lines, int n, int reps)
{
    if (nsrc == MAXSRC) { err("macros nested too deeply"); return -1; }
    memset(&srcs[nsrc], 0, sizeof srcs[nsrc]);
    srcs[nsrc].lines = lines; srcs[nsrc].n = n; srcs[nsrc].reps = reps;
    srcs[nsrc].name = cur_file; srcs[nsrc].line = cur_line;
    nsrc++;
    return 0;
}
static void close_sources(void) { while (nsrc) { if (srcs[nsrc - 1].f) fclose(srcs[nsrc - 1].f); nsrc--; } }

/* the next line of the sources; 0 at the end */
static int next_line(char *buf)
{
    char tail[40];
    while (nsrc) {
        src_t *s = &srcs[nsrc - 1];
        if (s->f) {
            size_t l;
            if (!fgets(buf, LINEMAX + 2, s->f)) { fclose(s->f); nsrc--; continue; }
            s->line++;
            cur_file = s->name; cur_line = s->line;
            l = strlen(buf);
            if (l > LINEMAX && !strchr(buf, '\n')) {         /* longer than the buffer: a comment may be cut, the rest of a statement may not */
                int more = 1;
                if (!strchr(buf, ';') && !strstr(buf, "//")) err("line too long");
                while (more && fgets(tail, sizeof tail, s->f)) more = !strchr(tail, '\n');
            }
            return 1;
        }
        if (s->i >= s->n) {
            if (--s->reps > 0) { s->i = 0; continue; }
            nsrc--; continue;
        }
        cur_file = s->name; cur_line = s->line;
        { const char *src = s->lines[s->i++]; size_t k = 0; while (src[k] && k < LINEMAX) { buf[k] = src[k]; k++; } buf[k] = 0; }
        return 1;
    }
    return 0;
}

typedef struct { char *name; char **params; char **defs; int np; char **body; int nbody; } macro_t;
static macro_t *macros; static int nmacros, macro_uniq;
static macro_t *macro_find(const char *n)
{
    int i;
    for (i = 0; i < nmacros; i++) if (!strcmp(macros[i].name, n)) return &macros[i];
    return NULL;
}

/* the lines up to the matching .endm / .endr (nested blocks count) */
static void collect_block(const char *begin1, const char *begin2, const char *end1, const char *end2, char ***body, int *nbody)
{
    int depth = 1, n = 0, cap = 8;
    char **v = aalloc(sizeof(char *) * cap);
    char buf[LINEMAX + 2];
    while (next_line(buf)) {
        const char *t = skipws(buf);
        char w[32]; int k = 0;
        while (t[k] && !isspace((unsigned char)t[k]) && t[k] != ';' && k < 31) { w[k] = t[k]; k++; }
        w[k] = 0;
        if (!strcmp(w, begin1) || (begin2 && !strcmp(w, begin2))) depth++;
        else if (!strcmp(w, end1) || (end2 && !strcmp(w, end2))) { if (--depth == 0) break; }
        if (n == cap) { char **nv = aalloc(sizeof(char *) * cap * 2); memcpy(nv, v, sizeof(char *) * cap); v = nv; cap *= 2; }
        v[n++] = astrdup(buf);
    }
    if (depth) err("missing %s", end1);
    *body = v; *nbody = n;
}

/* split the arguments at the commas of the top level */
static int split_args(const char *s, char ***out)
{
    int n = 0, cap = 4;
    char **v = aalloc(sizeof(char *) * cap);
    const char *p = s;
    while (*p) {
        const char *st = p; int depth = 0, q = 0;
        char *a; size_t l;
        while (*p && (q || depth || *p != ',')) {
            if (q) { if (*p == '\\' && p[1]) p++; else if (*p == q) q = 0; }
            else if (*p == '"' || *p == '\'') q = *p;
            else if (*p == '(' || *p == '[' || *p == '{') depth++;
            else if (*p == ')' || *p == ']' || *p == '}') depth--;
            p++;
        }
        l = p - st;
        a = aalloc(l + 1);
        memcpy(a, st, l); a[l] = 0;
        if (n == cap) { char **nv = aalloc(sizeof(char *) * cap * 2); memcpy(nv, v, sizeof(char *) * cap); v = nv; cap *= 2; }
        v[n++] = trim(a);
        if (*p == ',') p++;
    }
    *out = v;
    return n;
}

static char *subst_macro(const char *line, macro_t *m, char **args, int na, int uid)
{
    char out[LINEMAX + 2]; size_t o = 0;
    const char *p;
#define PUTS(str) do { const char *q_ = (str); while (*q_ && o < LINEMAX) out[o++] = *q_++; } while (0)
    for (p = line; *p;) {
        if (*p == '\\' && p[1]) {
            const char *s;
            int i, found = 0;
            p++;
            if (*p == '@') { char t[16]; snprintf(t, sizeof t, "%d", uid); PUTS(t); p++; continue; }
            if (isdigit((unsigned char)*p)) {
                int k = *p - '1';
                if (k >= 0 && k < na) PUTS(args[k]);
                p++;
                continue;
            }
            s = p;
            while (isidc((unsigned char)*p)) p++;
            for (i = 0; i < m->np; i++) {
                if (strlen(m->params[i]) == (size_t)(p - s) && !strncmp(m->params[i], s, p - s)) {
                    PUTS(i < na ? args[i] : (m->defs[i] ? m->defs[i] : ""));
                    found = 1;
                    break;
                }
            }
            if (!found) { if (o < LINEMAX) out[o++] = '\\'; while (s < p && o < LINEMAX) out[o++] = *s++; }
            continue;
        }
        if (o < LINEMAX) out[o++] = *p;
        p++;
    }
    out[o] = 0;
#undef PUTS
    return astrdup(out);
}

static void set_section(const char *name, uint32_t flags)
{
    cur = sec_find(name, flags);
}

static void do_directive(char *dir, const char *args)
{
    const char *p = args;
    char nm[IDMAX]; size_t l = 0;
    sym_t *y;
    if (!strcmp(dir, ".text")) { set_section(".text", SF_EXEC); return; }
    if (!strcmp(dir, ".data")) { set_section(".data", SF_WRITE); return; }
    if (!strcmp(dir, ".bss"))  { set_section(".bss", SF_WRITE | SF_BSS); return; }
    if (!strcmp(dir, ".rodata")) { set_section(".rodata", 0); return; }
    if (!strcmp(dir, ".section")) {
        uint32_t fl = 0;
        const char *s;
        p = skipws(p);
        s = p;
        while (*p && *p != ',' && !isspace((unsigned char)*p)) p++;
        l = p - s;
        if (l >= sizeof nm) l = sizeof nm - 1;
        memcpy(nm, s, l); nm[l] = 0;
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
            
            const char *s;
            p = skipws(p);
            s = p;
            while (isidc((unsigned char)*p)) p++;
            if (p == s) { err("symbol name expected"); return; }
            l = p - s;
            if (l >= sizeof nm) l = sizeof nm - 1;
            memcpy(nm, s, l); nm[l] = 0;
            y = sym_get(nm);
            if (!(!strcmp(dir, ".extern") && y->bind)) y->bind = bind;
            p = skipws(p);
            if (*p == ',') { p++; continue; }
            break;
        }
        return;
    }
    if (!strcmp(dir, ".equ") || !strcmp(dir, ".set")) {
         val_t v; int r;
        const char *s;
        p = skipws(p);
        s = p;
        while (isidc((unsigned char)*p)) p++;
        l = p - s;
        if (l >= sizeof nm) l = sizeof nm - 1;
        memcpy(nm, s, l); nm[l] = 0;
        p = skipws(p);
        if (*p != ',') { err(".equ name,expr"); return; }
        p++;
        y = sym_get(nm);
        if (y->kind != SK_UNDEF && y->kind != SK_EQU) { err("symbol '%s' redefined", y->name); return; }
        r = parse_expr(&p, &v);
        if (r) { v.sym = NULL; v.add = 0; v.late = 1; }
        if (y->kind != SK_EQU || y->base != v.sym || (int32_t)y->off != v.add) changed = 1;
        y->kind = SK_EQU; y->base = v.sym; y->off = (uint32_t)v.add; y->late = v.late; y->defp = pass;
        return;
    }
    if (!strcmp(dir, ".reg")) {
         int r;
        const char *s;
        p = skipws(p);
        s = p;
        while (isidc((unsigned char)*p)) p++;
        l = p - s;
        if (l >= sizeof nm) l = sizeof nm - 1;
        memcpy(nm, s, l); nm[l] = 0;
        p = skipws(p);
        if (*p == ',') p++;
        r = parse_reg_at(&p);
        if (r < 0) { err(".reg alias,rN"); return; }
        y = sym_get(nm);
        y->kind = SK_REG; y->reg = r;
        return;
    }
    if (!strcmp(dir, ".word") || !strcmp(dir, ".short") || !strcmp(dir, ".byte")) {
        int w = !strcmp(dir, ".byte") ? 1 : 2;
        for (;;) {
            p = skipws(p);
            if (!*p) break;
            if (*p == '"' && w == 1) string_item(&p, 0);
            else {
                val_t v; int ok = !parse_expr(&p, &v);
                uint32_t at = secs[cur].cur;
                adv(w);
                if (emit) {
                    begin_data();
                    if (secs[cur].flags & SF_BSS) errf("initialised data in bss section '%s'", secs[cur].name);
                    if (!ok) { put_byte(0); if (w == 2) put_byte(0); }
                    else if (v.sym) {
                        add_reloc(at, w == 1 ? R_ABS8 : R_ABS16, &v);
                        put_byte(0); if (w == 2) put_byte(0);
                    } else if (w == 1) {
                        if (v.add < -128 || v.add > 255) errf("byte value %ld out of range", (long)v.add);
                        put_byte(v.add & 0xFF);
                    } else {
                        if (v.add < -32768 || v.add > 65535) errf("word value %ld out of range", (long)v.add);
                        put16(v.add & 0xFFFF);
                    }
                }
            }
            p = skipws(p);
            if (*p == ',') { p++; continue; }
            break;
        }
        return;
    }
    if (!strcmp(dir, ".ascii") || !strcmp(dir, ".asciz") || !strcmp(dir, ".string")) {
        for (;;) {
            if (string_item(&p, strcmp(dir, ".ascii"))) return;
            p = skipws(p);
            if (*p == ',') { p++; continue; }
            break;
        }
        return;
    }
    if (!strcmp(dir, ".space") || !strcmp(dir, ".skip") || !strcmp(dir, ".fill")) {
        int32_t n = 0, fill = 0;
        uint32_t i;
        if (const_now(&p, &n)) return;
        p = skipws(p);
        if (*p == ',') { p++; if (const_now(&p, &fill)) return; }
        if (n < 0) { err("negative .space"); return; }
        adv(n);
        if (emit) {
            begin_data();
            if ((secs[cur].flags & SF_BSS) && fill) errf("initialised data in bss section");
            for (i = 0; i < (uint32_t)n; i++) put_byte(fill);
        }
        return;
    }
    if (!strcmp(dir, ".align") || !strcmp(dir, ".even")) {
        int32_t v = 2;
        uint32_t pad, i;
        if (!strcmp(dir, ".align")) { if (const_now(&p, &v)) return; }
        if (v < 1 || (v & (v - 1))) { err(".align needs a power of two"); return; }
        if ((uint32_t)v > secs[cur].align) secs[cur].align = v;
        pad = (v - (secs[cur].cur % v)) % v;
        adv(pad);
        if (emit) { begin_data(); for (i = 0; i < pad; i++) put_byte(0); }
        return;
    }
    if (!strcmp(dir, ".org")) {
        int32_t n = 0;
        uint32_t i, k;
        if (const_now(&p, &n)) return;
        if ((uint32_t)n < secs[cur].cur) { err(".org moves backwards"); return; }
        k = n - secs[cur].cur;
        adv(k);
        if (emit) { begin_data(); for (i = 0; i < k; i++) put_byte(0); }
        return;
    }
    if (!strcmp(dir, ".comm") || !strcmp(dir, ".lcomm")) {
        
        int32_t sz = 0, al = 2;
        const char *s;
        p = skipws(p);
        s = p;
        while (isidc((unsigned char)*p)) p++;
        l = p - s;
        if (l >= sizeof nm) l = sizeof nm - 1;
        memcpy(nm, s, l); nm[l] = 0;
        p = skipws(p);
        if (*p == ',') p++;
        if (const_now(&p, &sz)) return;
        p = skipws(p);
        if (*p == ',') { p++; if (const_now(&p, &al)) return; }
        y = sym_get(nm);
        if (!strcmp(dir, ".lcomm")) {
            int save = cur;
            uint32_t pad;
            cur = sec_find(".bss", SF_WRITE | SF_BSS);
            if (al < 1) al = 1;
            if ((uint32_t)al > secs[cur].align) secs[cur].align = al;
            pad = (al - (secs[cur].cur % al)) % al;
            adv(pad);
            define_label(y);
            adv(sz);
            cur = save;
        } else {
            if (y->kind == SK_UNDEF || (y->kind == SK_COMMON && y->defp != pass)) {
                y->kind = SK_COMMON; y->off = sz; y->reg = al; y->bind = BIND_GLOBAL; y->defp = pass;
            } else if (y->kind == SK_COMMON) { if ((uint32_t)sz > y->off) y->off = sz; }
            else err("symbol '%s' redefined", y->name);
        }
        return;
    }
    if (!strcmp(dir, ".include")) {
        
        p = skipws(p);
        if (*p != '"') { err("string expected"); return; }
        p++;
        while (*p && *p != '"' && l < sizeof nm - 1) nm[l++] = *p++;
        nm[l] = 0;
        {
            char *keep = strcpy(xm(l + 1), nm);       /* (the name stays for the messages) */
            push_file(keep, 1);
        }
        return;
    }
    if (!strcmp(dir, ".macro")) {
        macro_t m;
        const char *s;
        char **pa; int np, i;
        p = skipws(p);
        s = p;
        while (isidc((unsigned char)*p)) p++;
        l = p - s; if (l >= sizeof nm) l = sizeof nm - 1;
        for (i = 0; i < (int)l; i++) nm[i] = tolower((unsigned char)s[i]);
        nm[l] = 0;
        memset(&m, 0, sizeof m);
        m.name = astrdup(nm);
        np = split_args(p, &pa);
        m.params = aalloc(sizeof(char *) * (np + 1)); m.defs = aalloc(sizeof(char *) * (np + 1)); m.np = np;
        for (i = 0; i < np; i++) {
            char *eq = strchr(pa[i], '=');
            m.defs[i] = NULL;
            if (eq) { *eq = 0; m.defs[i] = astrdup(trim(eq + 1)); }
            m.params[i] = astrdup(trim(pa[i]));
        }
        collect_block(".macro", NULL, ".endm", ".endmacro", &m.body, &m.nbody);
        if (nmacros == 0 || (nmacros & 7) == 0) {       /* (the table grows in the arena too) */
            macro_t *nt = aalloc(sizeof(macro_t) * (nmacros + 8));
            if (nmacros) memcpy(nt, macros, sizeof(macro_t) * nmacros);
            macros = nt;
        }
        macros[nmacros++] = m;
        return;
    }
    if (!strcmp(dir, ".rept")) {
        int32_t n;
        char **body; int nb;
        if (const_now(&p, &n)) n = 0;
        collect_block(".rept", NULL, ".endr", NULL, &body, &nb);
        if (n > 0 && nb > 0) push_lines(body, nb, n);
        return;
    }
    if (!strcmp(dir, ".incbin")) { err(".incbin is not supported by this assembler (use the cross assembler)"); return; }
    if (!strcmp(dir, ".error")) { err(".error"); return; }
    if (!strcmp(dir, ".end")) { close_sources(); return; }
    err("unknown directive '%s'", dir);
}

static void process_line(char *raw)
{
    char *line = trim(strip_comment(raw));
    char w[16]; int k = 0;
    const char *rest;
    char *p, *mn;
    char lc[24], nm[IDMAX];
    if (!*line) return;

    /* conditionals are handled first, even in inactive regions */
    while (line[k] && !isspace((unsigned char)line[k]) && k < 15) { w[k] = line[k]; k++; }
    w[k] = 0;
    rest = skipws(line + k);
    if (!strcmp(w, ".if") || !strcmp(w, ".ifdef") || !strcmp(w, ".ifndef")) {
        int val = 0;
        if (condtop >= MAXCOND) { err("conditionals nested too deeply"); return; }
        if (!is_active()) val = 2;
        else if (!strcmp(w, ".if")) { const char *q = rest; int32_t v = 0; const_now(&q, &v); val = v ? 1 : 0; }
        else {
            sym_t *y = sym_find(rest);
            int def = y && (y->kind != SK_UNDEF) && (y->kind != SK_EQU || y->defp == pass);
            val = (!strcmp(w, ".ifdef") ? def : !def) ? 1 : 0;
        }
        condstk[condtop++] = val;
        return;
    }
    if (!strcmp(w, ".else") || !strcmp(w, ".elseif") || !strcmp(w, ".elif")) {
        int *c, outer = 1, i;
        if (!condtop) { err(".else without .if"); return; }
        c = &condstk[condtop - 1];
        for (i = 0; i < condtop - 1; i++) if (condstk[i] != 1) outer = 0;
        if (!outer) { *c = 2; return; }
        if (*c == 1) *c = 2;
        else if (*c == 0) {
            if (!strcmp(w, ".else")) *c = 1;
            else { const char *q = rest; int32_t v = 0; const_now(&q, &v); *c = v ? 1 : 0; }
        }
        return;
    }
    if (!strcmp(w, ".endif")) { if (!condtop) err(".endif without .if"); else condtop--; return; }
    if (!is_active()) {
        /* the bodies of macros and .rept are skipped too */
        if (!strncmp(line, ".macro", 6) || !strncmp(line, ".rept", 5)) {
            char **b; int n;
            collect_block(".macro", ".rept", ".endm", ".endr", &b, &n);
        }
        return;
    }

    /* label(s) */
    for (;;) {
        char *q, *c;
        p = line;
        if (isdigit((unsigned char)*p)) {
            q = p; while (isdigit((unsigned char)*q)) q++;
            if (*skipws(q) == ':' && q == p + 1) {
                int n = *p - '0';
                numlab[n]++;
                snprintf(nm, sizeof nm, ".Ln%d$%d", n, numlab[n]);
                define_label(sym_get(nm));
                line = trim((char *)skipws(q) + 1);
                if (!*line) return;
                continue;
            }
            break;
        }
        if (!isids((unsigned char)*p)) break;
        q = p; while (isidc((unsigned char)*q)) q++;
        c = (char *)skipws(q);
        if (*c == ':' && c[1] != ':') {
            size_t l = q - p;
            if (l >= sizeof nm) l = sizeof nm - 1;
            memcpy(nm, p, l); nm[l] = 0;
            define_label(sym_get(nm));
            line = trim(c + 1);
            if (!*line) return;
            continue;
        }
        /* name = expr */
        if (*c == '=' && c[1] != '=') {
            size_t l = q - p; sym_t *y; val_t v; const char *e = c + 1;
            if (l >= sizeof nm) l = sizeof nm - 1;
            memcpy(nm, p, l); nm[l] = 0;
            y = sym_get(nm);
            if (y->kind != SK_UNDEF && y->kind != SK_EQU) { err("symbol '%s' redefined", y->name); return; }
            if (parse_expr(&e, &v)) { v.sym = NULL; v.add = 0; v.late = 1; }
            if (y->kind != SK_EQU || y->base != v.sym || (int32_t)y->off != v.add) changed = 1;
            y->kind = SK_EQU; y->base = v.sym; y->off = (uint32_t)v.add; y->late = v.late; y->defp = pass;
            return;
        }
        break;
    }

    /* mnemonic / directive */
    p = line;
    mn = p;
    while (*p && !isspace((unsigned char)*p)) p++;
    {
        size_t l = p - mn;
        const char *args = skipws(p);
        size_t i;
        if (l >= sizeof lc) { err("unknown instruction"); return; }
        for (i = 0; i < l; i++) lc[i] = tolower((unsigned char)mn[i]);
        lc[l] = 0;
        {
            macro_t *mc = macro_find(lc);
            if (mc) {
                char **a; int na = split_args(args, &a), j;
                int uid = macro_uniq++;
                char **cp = aalloc(sizeof(char *) * (mc->nbody + 1));
                for (j = 0; j < mc->nbody; j++) cp[j] = subst_macro(mc->body[j], mc, a, na, uid);
                push_lines(cp, mc->nbody, 1);
                return;
            }
        }
        if (lc[0] == '.') do_directive(lc, args);
        else assemble_insn(lc, args);
    }
}

/* ---------------------------------------------------------------------- passes */
static const char **inputs; static int nin;

static void run_pass(void)
{
    int i, k;
    char line[LINEMAX + 2];
    memset(numlab, 0, sizeof numlab);
    dotn = 0; brn = 0; condtop = 0; macros = NULL; nmacros = 0; macro_uniq = 0;
    for (i = 0; i < nsecs; i++) secs[i].cur = 0;
    cur = 0;
    for (k = nin - 1; k >= 0; k--) push_file(inputs[k], 0);
    while (next_line(line)) process_line(line);
    close_sources();
    arena_free();
    if (condtop) err("missing .endif");
}

static void copy_stream(FILE *out, FILE *in, int sec)
{
    int c; unsigned n;
    rewind(in);
    while ((c = fgetc(in)) != EOF) {
        int s = c;
        n = fgetc(in);
        while (n--) { int b = fgetc(in); if (s == sec) fputc(b, out); }
    }
}

static void collect_syms(void)
{
    int i;
    for (i = 0; i < HASH; i++) {
        sym_t *s;
        for (s = htab[i]; s; s = s->next) {
            if (s->kind == SK_REG) continue;
            if (s->name[0] == '.' && s->name[1] == 'L' && !s->bind) continue;
            if (s->bind == BIND_LOCAL && !opt_g) continue;
            if (s->kind == SK_UNDEF) continue;
            if (s->kind == SK_EQU) { if (s->bind) out_sym(s); continue; }
            out_sym(s);
        }
    }
}

static int write_object(const char *path, const char *dpath, const char *rpath)
{
    FILE *f = fopen(path, "wb"), *fd = fopen(dpath, "rb"), *fr = fopen(rpath, "rb");
    uint32_t strsz = 1, *soff, *yoff;
    int i;
    if (!f || !fd || !fr) { { char m[100]; a9_snprintf(m, sizeof m, "as: cannot write %s\n", path); fputs(m, stderr); } return 1; }
    soff = xm(4 * (nsecs + 1)); yoff = xm(4 * (nosym + 1));
    for (i = 0; i < nsecs; i++) { soff[i] = strsz; strsz += strlen(secs[i].name) + 1; }
    for (i = 0; i < nosym; i++) { yoff[i] = strsz; strsz += strlen(osym[i].name) + 1; }
    fwrite("YOF1", 1, 4, f);
    w32(f, nsecs); w32(f, nosym); w32(f, nrel); w32(f, strsz);
    for (i = 0; i < nsecs; i++) {
        w32(f, soff[i]); w32(f, secs[i].flags); w32(f, secs[i].align); w32(f, secs[i].cur);
        if (!(secs[i].flags & SF_BSS)) copy_stream(f, fd, i);
    }
    for (i = 0; i < nosym; i++) {
        w32(f, yoff[i]); w32(f, (uint32_t)osym[i].sect); w32(f, osym[i].value); w32(f, osym[i].bind); w32(f, osym[i].size);
    }
    {
        int c;
        while ((c = fgetc(fr)) != EOF) fputc(c, f);
    }
    fputc(0, f);
    for (i = 0; i < nsecs; i++) fwrite(secs[i].name, 1, strlen(secs[i].name) + 1, f);
    for (i = 0; i < nosym; i++) fwrite(osym[i].name, 1, strlen(osym[i].name) + 1, f);
    fclose(f); fclose(fd); fclose(fr);
    return 0;
}

int main(int argc, char **argv)
{
    a9_args(&argc, &argv);
    const char *outp = "a.o";
    char dpath[120], rpath[120];
    int i, rc = 0;
    inputs = xm(sizeof(char *) * (argc + 1));
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) outp = argv[++i];
        else if (!strcmp(argv[i], "-g")) opt_g = 1;
        else if (!strncmp(argv[i], "-I", 2)) {
            const char *d = argv[i][2] ? argv[i] + 2 : (i + 1 < argc ? argv[++i] : "");
            if (nincdirs < MAXINC) incdirs[nincdirs++] = d;
        } else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) {
            fputs("usage: as [-g] [-I dir] [-o out.o] file.s ...\n", stdout);
            return 0;
        } else inputs[nin++] = argv[i];
    }
    if (!nin) { fputs("usage: as [-o out.o] file.s\n", stderr); return 1; }
    sec_find(".text", SF_EXEC);
    sec_find(".data", SF_WRITE);
    sec_find(".bss", SF_WRITE | SF_BSS);

    /* the layout passes: until neither a label nor a branch moves */
    for (pass = 1; pass <= 40; pass++) {
        changed = 0;
        run_pass();
        if (nerrors) return 1;
        if (!changed) break;
    }
    if (pass > 40) { fputs("as: branch relaxation did not converge\n", stderr); return 1; }

    /* the last pass: the code */
    /* (8.3 names: the extension of the output is replaced) */
    {
        const char *sl = strrchr(outp, '/'), *dot = strrchr(sl ? sl : outp, '.');
        int base = dot ? (int)(dot - outp) : (int)strlen(outp);
        a9_snprintf(dpath, sizeof dpath, "%.*s.tmd", base, outp);
        a9_snprintf(rpath, sizeof rpath, "%.*s.tmr", base, outp);
    }
    fd_ = fopen(dpath, "wb");
    fr_ = fopen(rpath, "wb");
    if (!fd_ || !fr_) { { char m[100]; a9_snprintf(m, sizeof m, "as: cannot write %s\n", dpath); fputs(m, stderr); } return 1; }
    pass++;
    emit = 1;
    run_pass();
    flush_chunk();
    fclose(fd_); fclose(fr_);
    if (!nerrors) {
        collect_syms();
        rc = write_object(outp, dpath, rpath);
    } else rc = 1;
    remove(dpath); remove(rpath);
    return rc;
}
