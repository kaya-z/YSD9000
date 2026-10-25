/* ============================================================
 * YSD9000_poc  mk09/dev/a9lib.h
 * Version : 0.1.0
 * Date    : 2026-10-26
 * History :
 *   0.1.0  2026-10-26  Initial release.
 * ============================================================ */
/* The few library functions that the programs for MK09 (as, ld, ar of mk09/dev) use, as own copies: the programs then need from the libraries only
 * malloc, ctype, strtoul and the file functions of libhosted.a (no printf, no string.h of libmk: the memory is the limit of these programs).
 * Included after stdio.h, stdlib.h and stdarg.h; the functions that a program does not use are not compiled in. */
#ifndef A9LIB_H
#define A9LIB_H
#include <stdarg.h>
#include <stddef.h>

static size_t a9_len(const char *s) { const char *p = s; while (*p) p++; return p - s; }
static int a9_cmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }
static int a9_ncmp(const char *a, const char *b, size_t n) { while (n && *a && *a == *b) { a++; b++; n--; } return n ? (unsigned char)*a - (unsigned char)*b : 0; }
static char *a9_cpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++) != 0) ; return r; }
static char *a9_chr(const char *s, int c) { for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; } }
static char *a9_rchr(const char *s, int c) { const char *r = 0; for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; } }
static char *a9_str(const char *h, const char *n)
{
    size_t l = a9_len(n);
    for (; *h; h++) if (!a9_ncmp(h, n, l)) return (char *)h;
    return 0;
}
static void a9_mcpy(void *d, const void *s, size_t n) { char *dd = d; const char *ss = s; while (n--) *dd++ = *ss++; }
static void a9_mset(void *d, int c, size_t n) { char *dd = d; while (n--) *dd++ = c; }
#define strlen a9_len
#define strcmp a9_cmp
#define strncmp a9_ncmp
#define strcpy a9_cpy
#define strchr a9_chr
#define strrchr a9_rchr
#define strstr a9_str
#define memcpy a9_mcpy
#define memset a9_mset
/* snprintf with %s %c %d %u %x %X and the l forms, width, '-' and '0', and %.*s */
static int a9_vsn(char *buf, size_t n, const char *fmt, va_list ap)
{
    size_t o = 0;
#define PUT(ch) do { if (o + 1 < n) buf[o] = (ch); o++; } while (0)
    while (*fmt) {
        int prec = -1, lng = 0, left = 0, zero = 0, width = 0, k, len, i;
        char c, t[12];
        if (*fmt != '%') { PUT(*fmt); fmt++; continue; }
        fmt++;
        for (;; fmt++) { if (*fmt == '-') left = 1; else if (*fmt == '0') zero = 1; else break; }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + *fmt++ - '0';
        if (*fmt == '.') { fmt++; if (*fmt == '*') { prec = va_arg(ap, int); fmt++; } else { prec = 0; while (*fmt >= '0' && *fmt <= '9') prec = prec * 10 + *fmt++ - '0'; } }
        if (*fmt == 'l') { lng = 1; fmt++; }
        c = *fmt++;
        if (c == 's') {
            const char *s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            len = 0; while (s[len] && (prec < 0 || len < prec)) len++;
            for (i = len; i < width && !left; i++) PUT(' ');
            for (i = 0; i < len; i++) PUT(s[i]);
            for (i = len; i < width && left; i++) PUT(' ');
        } else if (c == 'c') { PUT((char)va_arg(ap, int)); }
        else if (c == 'd' || c == 'u' || c == 'x' || c == 'X') {
            unsigned long u;
            int neg = 0, base = (c == 'x' || c == 'X') ? 16 : 10;
            if (c == 'd') {
                long v = lng ? va_arg(ap, long) : (long)va_arg(ap, int);
                if (v < 0) { neg = 1; u = -v; } else u = v;
            } else u = lng ? va_arg(ap, unsigned long) : (unsigned long)va_arg(ap, unsigned int);
            k = 0;
            do { int d = (int)(u % base); t[k++] = d < 10 ? '0' + d : (c == 'X' ? 'A' : 'a') + d - 10; u /= base; } while (u);
            len = k + neg;
            if (neg && zero && !left) PUT('-');
            for (i = len; i < width && !left; i++) PUT(zero ? '0' : ' ');
            if (neg && !(zero && !left)) PUT('-');
            while (k) { PUT(t[--k]); }
            for (i = len; i < width && left; i++) PUT(' ');
        } else if (c == '%') PUT('%');
        else if (c) { PUT('%'); PUT(c); }
    }
    if (n) buf[o < n ? o : n - 1] = 0;
    return (int)o;
#undef PUT
}
static int a9_snprintf(char *buf, size_t n, const char *fmt, ...)
{
    va_list ap; int r;
    va_start(ap, fmt); r = a9_vsn(buf, n, fmt, ap); va_end(ap);
    return r;
}
#define snprintf a9_snprintf
/* "@file" among the arguments: the words of the file take its place (a command line of the shell is limited to 100 characters and the block of
 * arguments of a program to 120: the compiler driver passes long lists in a file) */
static void a9_args(int *pargc, char ***pargv)
{
    int argc = *pargc, i, n = 0, cap;
    char **argv = *pargv, **nv;
    for (i = 1; i < argc; i++) if (argv[i][0] == '@' && argv[i][1]) break;
    if (i == argc) return;
    cap = argc + 64;
    nv = malloc(sizeof(char *) * cap);
    if (!nv) return;
    for (i = 0; i < argc; i++) {
        if (i > 0 && argv[i][0] == '@' && argv[i][1]) {
            FILE *f = fopen(argv[i] + 1, "r");
            char w[200];
            int len = 0, c;
            if (!f) { nv[n++] = argv[i]; continue; }
            for (;;) {
                c = fgetc(f);
                if (c == EOF || c == ' ' || c == '\n' || c == '\t' || c == '\r') {
                    if (len) {
                        w[len] = 0;
                        if (n + 2 >= cap) { cap *= 2; nv = realloc(nv, sizeof(char *) * cap); }
                        nv[n] = malloc(len + 1);
                        if (!nv[n]) return;
                        strcpy(nv[n++], w);
                        len = 0;
                    }
                    if (c == EOF) break;
                } else if (len < 199) w[len++] = c;
            }
            fclose(f);
        } else {
            if (n + 2 >= cap) { cap *= 2; nv = realloc(nv, sizeof(char *) * cap); }
            nv[n++] = argv[i];
        }
    }
    nv[n] = NULL;
    *pargc = n; *pargv = nv;
}
#endif
