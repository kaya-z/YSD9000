/* ============================================================
 * YSD9000_poc  mk09/dev/cc.c
 * Version : 0.1.0
 * Date    : 2026-10-26
 * History :
 *   0.1.0  2026-10-26  Initial release.
 * ============================================================ */
/* cc : the driver of the C compiler of MK09 (see cdef.h).
 *
 *   cc [-c] [-S] [-v] [-o out] [-Dname[=value]] [-Idir] [-s stack] file.c|file.pas|file.s|file.o|file.a ...
 *
 * file.c goes through cpp (file.i), cc1 (file.ir), inl (file.iro), cg (file.s) and as (file.o); file.pas (Pascal) through pas1 (file.ir) and the same passes from inl on; the intermediate files are removed.  Without -c the objects are
 * linked with /lib/crt0app.o, /lib/libmk.a and the run time (ld -f mx) into out (a.mx without -o).  -S stops at file.s, -c at file.o.
 * Each pass is a program of its own (in /bin) that gets its arguments in a file (@file). */
#include "types.h"
#include "mklib.h"                                    /* (before stdio.h: fflush is renamed there) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "a9lib.h"

static int verbose;

/* the name of a file with another extension */
static void with_ext(char *dst, size_t n, const char *path, const char *ext)
{
    const char *sl = strrchr(path, '/'), *dot = strrchr(sl ? sl : path, '.');
    int len = dot ? (int)(dot - path) : (int)strlen(path);
    a9_snprintf(dst, n, "%.*s%s", len, path, ext);
}
static const char *extof(const char *path)
{
    const char *sl = strrchr(path, '/'), *dot = strrchr(sl ? sl : path, '.');
    return dot ? dot : "";
}

/* run /bin/prog.mx with the arguments in a file */
static int pass(const char *prog, const char *argfile, char **args, int n)
{
    FILE *f = fopen(argfile, "w");
    char blk[100];
    int i, len, r;
    if (!f) { printf("cc: cannot write %s\n", argfile); return 1; }
    for (i = 0; i < n; i++) { fputs(args[i], f); fputc('\n', f); }
    fclose(f);
    a9_snprintf(blk, sizeof blk, "/bin/%s.mx", prog);
    len = (int)strlen(blk) + 1;
    blk[len] = '@';
    strcpy(blk + len + 1, argfile);
    len += (int)strlen(argfile) + 2;
    blk[len++] = 0;
    if (verbose) printf("%s %s\n", prog, argfile);
    r = spawn(blk, len, 0xFFFF, 0xFFFF);
    remove(argfile);
    if (r != 0) {
        if (r < 0) printf("cc: cannot run %s (%s)\n", prog, strerr_(r));
        else printf("cc: %s failed\n", prog);
        return 1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    char *objs[40], *opts[20], *libs[10];
    int nobj = 0, nopt = 0, nlib = 0, i, stop = 0, stack = 800;
    const char *out = NULL;
    char tmp[100], tmp2[100], tmp3[100], tmp4[100];
    a9_args(&argc, &argv);
    opts[nopt++] = "-Dmain=mk_main";                     /* (libmk starts a program with mk_main) */
    for (i = 1; i < argc; i++) {
        char *a = argv[i];
        if (!strcmp(a, "-c")) stop = 1;
        else if (!strcmp(a, "-S")) stop = 2;
        else if (!strcmp(a, "-v")) verbose = 1;
        else if (!strcmp(a, "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(a, "-s") && i + 1 < argc) stack = atoi(argv[++i]);
        else if (a[0] == '-' && (a[1] == 'D' || a[1] == 'I' || a[1] == 'U')) { if (nopt < 20) opts[nopt++] = a; }
        else if (a[0] == '-' && a[1]) { printf("cc: unknown option %s\n", a); return 1; }
        else if (!strcmp(extof(a), ".c") || !strcmp(extof(a), ".s") || !strcmp(extof(a), ".pas")) {
            char *o = malloc(strlen(a) + 4);
            const char *x = extof(a);
            char *args[26];
            int n = 0, k;
            if (nobj >= 40) { puts("cc: too many files"); return 1; }
            with_ext(o, strlen(a) + 4, a, ".o");
            if (!strcmp(x, ".c") || !strcmp(x, ".pas")) {
                with_ext(tmp, sizeof tmp, a, ".i"); with_ext(tmp2, sizeof tmp2, a, ".ir"); with_ext(tmp3, sizeof tmp3, a, ".s"); with_ext(tmp4, sizeof tmp4, a, ".iro");
                if (!strcmp(x, ".pas")) {                 /* Pascal: pas1 makes the intermediate language */
                    args[n++] = "-o"; args[n++] = tmp2; args[n++] = a;
                    if (pass("pas1", "/cc_pas1.arg", args, n)) { remove(tmp2); return 1; }
                } else {
                args[n++] = "-o"; args[n++] = tmp;
                for (k = 0; k < nopt; k++) args[n++] = opts[k];
                args[n++] = a;
                if (pass("cpp", "/cc_cpp.arg", args, n)) return 1;
                n = 0; args[n++] = "-o"; args[n++] = tmp2; args[n++] = tmp;
                if (pass("cc1", "/cc_cc1.arg", args, n)) { remove(tmp); return 1; }
                remove(tmp);
                }
                n = 0; args[n++] = "-o"; args[n++] = tmp4; args[n++] = tmp2;
                if (pass("inl", "/cc_inl.arg", args, n)) { remove(tmp2); return 1; }
                remove(tmp2);
                n = 0; args[n++] = "-o"; args[n++] = tmp3; args[n++] = tmp4;
                if (pass("cg", "/cc_cg.arg", args, n)) { remove(tmp4); return 1; }
                remove(tmp4);
                if (stop == 2) continue;
                n = 0; args[n++] = "-o"; args[n++] = o; args[n++] = tmp3;
                if (pass("as", "/cc_as.arg", args, n)) return 1;
                remove(tmp3);
            } else {
                n = 0; args[n++] = "-o"; args[n++] = o; args[n++] = a;
                if (pass("as", "/cc_as.arg", args, n)) return 1;
            }
            objs[nobj++] = o;
        } else if (!strcmp(extof(a), ".o")) { if (nobj < 40) objs[nobj++] = a; }
        else if (!strcmp(extof(a), ".a")) { if (nlib < 10) libs[nlib++] = a; }
        else { printf("cc: do not know what to do with %s\n", a); return 1; }
    }
    if (!nobj && !nlib) { puts("usage: cc [-c] [-S] [-v] [-o out] [-Dn[=v]] [-Idir] [-s stack] file.c ..."); return stop == 2 ? 0 : 1; }
    if (stop) return 0;
    {
        char *args[70], sb[12];
        int n = 0, k;
        if (!out) out = "a";
        a9_snprintf(sb, sizeof sb, "%d", stack);
        args[n++] = "-T"; args[n++] = "/lib/mod.ld"; args[n++] = "-f"; args[n++] = "mx"; args[n++] = "-s"; args[n++] = sb; args[n++] = "-o"; args[n++] = (char *)out;
        args[n++] = "/lib/crt0app.o";
        for (k = 0; k < nobj; k++) args[n++] = objs[k];
        for (k = 0; k < nlib; k++) args[n++] = libs[k];
        args[n++] = "/lib/libmk.a"; args[n++] = "/lib/rt.o"; args[n++] = "/lib/rts.o";
        if (pass("ld", "/cc_ld.arg", args, n)) return 1;
        for (k = 0; k < nobj; k++) if (!strcmp(extof(objs[k]), ".o")) { /* (the objects made here are kept: they are small and make is faster) */ }
    }
    return 0;
}
