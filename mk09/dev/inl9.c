/* ============================================================
 * YSD9000_poc  mk09/dev/inl9.c
 * Version : 0.1.0
 * Date    : 2026-10-26
 * History :
 *   0.1.0  2026-10-26  Initial release.
 * ============================================================ */
/* inl : the inliner of the C compiler of MK09 (see cdef.h).   inl [-o out.ir] file.ir
 *
 * Between cc1 and cg: the text of the intermediate language goes in, the text goes out. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "a9lib.h"

static FILE *inf, *tf;
static char buf[2000];
static int nerr;

static void err(const char *fmt, ...)
{
    va_list ap;
    char m[160];
    fputs("inl: ", stderr);
    va_start(ap, fmt); a9_vsn(m, sizeof m, fmt, ap); va_end(ap);
    fputs(m, stderr);
    fputc('\n', stderr);
    if (++nerr >= 10) exit(1);
}
static void *xm(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) { fputs("inl: out of memory\n", stderr); exit(1); }
    return p;
}

#include "irtree.h"

/* A pass before the code generation (the text of the IR goes in, the text of the IR comes out): a call of a small function of this file is replaced by
 * its body.  The function must be a leaf with no local variables, a few statements X (and a last R), and parameters of the size of a word that are
 * only read.  A call in an expression is replaced when the body is one R; a call whose value is not used (a statement X) is replaced by all the
 * statements.  An argument is put where its parameter is read: it must be possible (no side effects that would be moved or lost, no store of the body
 * that could change what the argument reads). */
#define MAXCAND 16
#define MAXBODY 4
static struct { char name[22]; long pos; uint8_t np; } cand[MAXCAND];
static int ncand;

static void pf(const char *fmt, ...)
{
    va_list ap;
    char m[100];
    va_start(ap, fmt); a9_vsn(m, sizeof m, fmt, ap); va_end(ap);
    fputs(m, tf);
}
static void put_tree(nd_t *n)
{
    nd_t *a;
    switch (n->op) {
    case 'K': pf("K%c %ld", n->t, n->v); break;
    case 'G': pf("G %s %ld", n->s, n->v); break;
    case 'L': case 'P': pf("%c %ld", n->op, n->v); break;
    case 'M': case 'n': case '~': case '!': pf("%c%c ", n->op, n->t); put_tree(n->k[0]); break;
    case 'A': pf("A%c ", n->t); put_tree(n->k[0]); fputc(' ', tf); put_tree(n->k[1]); break;
    case 'a': pf("a%c%c%c ", n->o, n->t, n->t2); put_tree(n->k[0]); fputc(' ', tf); put_tree(n->k[1]); break;
    case 'i': case 'j': pf("%c%c ", n->op, n->t); put_tree(n->k[0]); pf(" %ld", n->v); break;
    case 'Y': case 'Z': pf("%c ", n->op); put_tree(n->k[0]); fputc(' ', tf); put_tree(n->k[1]); break;
    case '?': pf("?%c ", n->t); put_tree(n->k[0]); fputc(' ', tf); put_tree(n->k[1]); fputc(' ', tf); put_tree(n->k[2]); break;
    case ',': pf(",%c ", n->t); put_tree(n->k[0]); fputc(' ', tf); put_tree(n->k[1]); break;
    case 'X': pf("X%c%c ", n->t, n->t2); put_tree(n->k[0]); break;
    case 'C':
        pf("C%c %ld ", n->t, n->v); put_tree(n->k[0]);
        for (a = n->k[1]; a; a = a->nx) { fputc(' ', tf); put_tree(a); }
        break;
    case 'Q': pf("Q %ld ", n->v); put_tree(n->k[0]); fputc(' ', tf); put_tree(n->k[1]); break;
    case 'W': pf("W %ld ", n->v); put_tree(n->k[0]); break;
    default: pf("%c%c ", n->op, n->t); put_tree(n->k[0]); fputc(' ', tf); put_tree(n->k[1]); break;
    }
}

/* may the function be inlined: no calls, no locals, a parameter is only read (by M of its address) */
static int scan_body(nd_t *n, int *uses, int *store, int *nodes)
{
    int i;
    if (!n) return 1;
    (*nodes)++;
    if (n->op == 'C' || n->op == 'L' || n->op == 'P') return 0;
    if (n->op == 'M' && n->k[0]->op == 'P') {
        long o = n->k[0]->v;
        if (wide(n->t) || o < 0 || o > 14 || (o & 1)) return 0;
        uses[o / 2]++;
        return 1;
    }
    if (n->op == 'A' || n->op == 'a' || n->op == 'i' || n->op == 'j' || n->op == 'Q' || n->op == 'W') *store = 1;
    for (i = 0; i < 3; i++) if (!scan_body(n->k[i], uses, store, nodes)) return 0;
    return 1;
}
static void collect(void)
{
    long pos, fpos = 0;
    int infn = 0, ok = 0, np = 0, nl = 0, nodes = 0, lastr = 0, store = 0, uses[8];
    char name[22];
    rewind(inf);
    for (;;) {
        char op;
        pos = ftell(inf);
        if (!fgets(buf, sizeof buf, inf)) break;
        op = buf[0];
        if (op == 'F') {
            char *nm;
            int fl_;
            ip = buf + 1;
            nm = token(); fl_ = atoi(token());
            infn = 1; ok = strlen(nm) < sizeof name && !(fl_ >> 1); np = nl = nodes = lastr = store = 0; fpos = pos;
            memset(uses, 0, sizeof uses);
            if (ok) strcpy(name, nm);
        } else if (!infn) {
            continue;
        } else if (op == 'V') {
            char k, ty;
            long off;
            ip = buf + 1;
            k = token()[0]; off = atol(token()); ty = token()[0];
            if (k == 'L') ok = 0;
            else if (k == 'P') { if (off != 2 * np || np >= 8 || !strchr("cbiu", ty)) ok = 0; np++; }
        } else if (op == 'E') {
            if (ok && nl > 0 && nodes <= 24 && ncand < MAXCAND) {
                strcpy(cand[ncand].name, name); cand[ncand].pos = fpos; cand[ncand].np = np; ncand++;
            }
            infn = 0;
        } else if (op == 'X' || op == 'R') {
            if (!ok) continue;
            if (lastr || ++nl > MAXBODY) { ok = 0; continue; }
            ip = buf + 1;
            if (op == 'R') {
                lastr = 1;
                while_blank();
                if (!*ip || *ip == '\n') { nl--; continue; }
            }
            nnodes = 0; strpool_n = 0;
            if (!scan_body(parse(), uses, &store, &nodes)) ok = 0;
        } else {
            ok = 0;
        }
    }
}

static int find_cand(const char *nm)
{
    int i;
    for (i = 0; i < ncand; i++) if (!strcmp(cand[i].name, nm)) return i;
    return -1;
}
static int pure(nd_t *n)
{
    int i;
    if (!n) return 1;
    if (n->op == 'C' || n->op == 'A' || n->op == 'a' || n->op == 'i' || n->op == 'j' || n->op == 'Q' || n->op == 'W') return 0;
    for (i = 0; i < 3; i++) if (!pure(n->k[i])) return 0;
    return 1;
}
static int has_addr(nd_t *n)                          /* an L or P that is not just loaded from */
{
    int i;
    if (!n) return 0;
    if (n->op == 'M' && (n->k[0]->op == 'L' || n->k[0]->op == 'P')) return 0;
    if (n->op == 'L' || n->op == 'P') return 1;
    for (i = 0; i < 3; i++) if (has_addr(n->k[i])) return 1;
    return 0;
}
static int simple(nd_t *n)                            /* a constant or an address */
{
    return n->op == 'K' || n->op == 'G' || n->op == 'L' || n->op == 'P';
}
static int loadvar(nd_t *n) { return n->op == 'M' && (n->k[0]->op == 'L' || n->k[0]->op == 'P') && !wide(n->t); }
static nd_t *conv_arg(nd_t *a, int t)                 /* the load of a char parameter makes the value a char */
{
    nd_t *x;
    if (t != 'c' && t != 'b') return a;
    x = newnd();
    if (a->op == 'K') { *x = *a; x->nx = NULL; x->t = 'i'; x->v = t == 'c' ? (long)(signed char)a->v : (long)(unsigned char)a->v; return x; }
    x->op = 'X'; x->t = t; x->t2 = 'i'; x->k[0] = a;
    return x;
}
static nd_t *subst(nd_t *n, nd_t **args)
{
    int i;
    if (!n) return n;
    if (n->op == 'M' && n->k[0]->op == 'P') return conv_arg(args[n->k[0]->v / 2], n->t);
    for (i = 0; i < 3; i++) n->k[i] = subst(n->k[i], args);
    return n;
}
static void count_uses(nd_t *n, int *uses, int *store)
{
    int i;
    if (!n) return;
    if (n->op == 'M' && n->k[0]->op == 'P') { uses[n->k[0]->v / 2]++; return; }
    if (n->op == 'A' || n->op == 'a' || n->op == 'i' || n->op == 'j' || n->op == 'Q' || n->op == 'W') *store = 1;
    for (i = 0; i < 3; i++) count_uses(n->k[i], uses, store);
}

/* the body of the candidate c, with the arguments put in; the trees in bt, X or R in bk; 0 if it cannot be done */
static int plan(nd_t *call, int c, nd_t **bt, char *bk)
{
    nd_t *args[8], *a;
    int na = 0, nb = 0, i, uses[8], store = 0, addr = 0;
    long save;
    char op;
    if (nnodes > 128 || cand[c].np != call->v) return 0;
    for (a = call->k[1]; a; a = a->nx) { if (na >= 8 || wide(a->t)) return 0; args[na++] = a; }
    if (na != cand[c].np) return 0;
    save = ftell(inf);
    fseek(inf, cand[c].pos, SEEK_SET);
    memset(uses, 0, sizeof uses);
    fgets(buf, sizeof buf, inf);
    while (fgets(buf, sizeof buf, inf)) {
        op = buf[0];
        if (op == 'E') break;
        if (op == 'V') continue;
        ip = buf + 1;
        if (op == 'R') { while_blank(); if (!*ip || *ip == '\n') continue; }
        bk[nb] = op;
        bt[nb] = parse();
        count_uses(bt[nb], uses, &store);
        nb++;
    }
    fseek(inf, save, SEEK_SET);
    for (i = 0; i < na; i++) if (has_addr(args[i])) addr = 1;
    for (i = 0; i < na; i++) {
        a = args[i];
        if (uses[i] == 0) { if (!pure(a)) return 0; continue; }
        if (store) {
            if (!(simple(a) || (loadvar(a) && !addr))) return 0;
        } else if (uses[i] == 1) {
            if (!pure(a) && na > 1) return 0;
        } else if (!(simple(a) || loadvar(a))) return 0;
    }
    for (i = 0; i < nb; i++) bt[i] = subst(bt[i], args);
    return nb;
}

static nd_t *xf(nd_t *n)                              /* the calls in an expression */
{
    int i, c;
    nd_t **pp;
    if (!n) return n;
    if (n->op == 'C') {
        for (pp = &n->k[1]; *pp; pp = &(*pp)->nx) {
            nd_t *a = *pp, *nx = a->nx, *r = xf(a);
            if (r != a) { r->nx = nx; *pp = r; }
        }
        if (n->k[0]->op == 'G' && !n->k[0]->v && (c = find_cand(n->k[0]->s)) >= 0) {
            nd_t *bt[MAXBODY]; char bk[MAXBODY];
            if (plan(n, c, bt, bk) == 1 && bk[0] == 'R') return bt[0];
        }
        return n;
    }
    for (i = 0; i < 3; i++) n->k[i] = xf(n->k[i]);
    return n;
}

static void inline_pass(void)
{
    char lab[48];
    rewind(inf);
    while (fgets(buf, sizeof buf, inf)) {
        char op = buf[0];
        nd_t *t;
        if (strlen(buf) == sizeof buf - 1 && !strchr(buf, '\n')) { fputs(buf, tf); continue; }
        if (op != 'X' && op != 'R' && op != 'T' && op != 'U') { fputs(buf, tf); continue; }
        nnodes = 0; strpool_n = 0;
        ip = buf + 1;
        if (op == 'R') { while_blank(); if (!*ip || *ip == '\n') { fputs("R\n", tf); continue; } }
        t = parse();
        lab[0] = 0;
        if (op == 'T' || op == 'U') { char *l = token(); strncpy(lab, l, sizeof lab - 1); lab[sizeof lab - 1] = 0; }
        if (op == 'X' && t->op == 'C' && t->k[0]->op == 'G' && !t->k[0]->v) {
            int c = find_cand(t->k[0]->s);
            if (c >= 0) {
                nd_t **pp;
                nd_t *bt[MAXBODY]; char bk[MAXBODY];
                int nb, i;
                for (pp = &t->k[1]; *pp; pp = &(*pp)->nx) {
                    nd_t *a = *pp, *nx = a->nx, *r = xf(a);
                    if (r != a) { r->nx = nx; *pp = r; }
                }
                nb = plan(t, c, bt, bk);
                if (nb > 0) {
                    for (i = 0; i < nb; i++) {
                        if (bk[i] == 'R' && pure(bt[i])) continue;
                        fputs("X ", tf); put_tree(bt[i]); fputc('\n', tf);
                    }
                    continue;
                }
            }
        }
        t = xf(t);
        pf("%c ", op);
        put_tree(t);
        if (lab[0]) pf(" %s", lab);
        fputc('\n', tf);
    }
}


int main(int argc, char **argv)
{
    a9_args(&argc, &argv);
    const char *input = NULL, *outp = NULL;
    int i;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc) outp = argv[++i];
        else if (argv[i][0] == '-' && argv[i][1]) { fputs("usage: inl [-o out.ir] file.ir\n", stderr); return 1; }
        else input = argv[i];
    }
    if (!input) { fputs("usage: inl [-o out.ir] file.ir\n", stderr); return 1; }
    inf = fopen(input, "r");
    if (!inf) { fputs("inl: cannot read the input\n", stderr); return 1; }
    tf = outp ? fopen(outp, "w") : stdout;
    if (!tf) { fputs("inl: cannot write the output\n", stderr); return 1; }
    collect();
    inline_pass();
    if (outp) fclose(tf);
    return nerr ? 1 : 0;
}
