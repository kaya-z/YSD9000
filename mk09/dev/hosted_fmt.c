/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 YUKARI Semiconductor Devices */
/*
 * hosted_fmt.c - printf and the others (vsnprintf, snprintf, sprintf, vfprintf, fprintf): %s %c %d %i %u %x %X %o and the l forms, width, precision.
 * One member of libhosted.a: the C library functions that the toolchain programs (src/as, src/ld, src/tools/ar.c, src/common) use and that
 * MK09 does not have.  The members are linked only when a program needs them.  Linked after libmk.a and before libc.a (string, malloc, strtol).
 */
#include "types.h"
#include "mklib.h"
#include "stdio.h"        /* (after mklib.h: fflush is renamed here) */

/* ---- printf: %s %c %d %i %u %x %X %o %ld %lu %lx %lX %%, width, precision (.N or .*), '-' and '0' ---- */
typedef struct { char *p; size_t n, len; FILE *f; } out_t;
static void emit(out_t *o, char c)
{
    if (o->f) fputc(c, o->f);
    else if (o->len + 1 < o->n) o->p[o->len] = c;
    o->len++;
}

static int vformat(out_t *o, const char *fmt, va_list ap)
{
    char t[12];
    while (*fmt) {
        int left = 0, zero = 0, width = 0, prec = -1, lng = 0, n, i;
        char c;
        const char *s;
        unsigned long v;
        int neg = 0, base;
        if (*fmt != '%') { emit(o, *fmt++); continue; }
        fmt++;
        for (;; fmt++) { if (*fmt == '-') left = 1; else if (*fmt == '0') zero = 1; else break; }
        if (*fmt == '*') { width = va_arg(ap, int); fmt++; if (width < 0) { left = 1; width = -width; } }
        else while (*fmt >= '0' && *fmt <= '9') width = width * 10 + *fmt++ - '0';
        if (*fmt == '.') {
            fmt++; prec = 0;
            if (*fmt == '*') { prec = va_arg(ap, int); fmt++; }
            else while (*fmt >= '0' && *fmt <= '9') prec = prec * 10 + *fmt++ - '0';
        }
        while (*fmt == 'l') { lng = 1; fmt++; }
        c = *fmt++;
        if (c == '%') { emit(o, '%'); continue; }
        if (c == 'c') { emit(o, (char)va_arg(ap, int)); continue; }
        if (c == 's') {
            s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            n = 0; while (s[n] && (prec < 0 || n < prec)) n++;
            for (i = n; i < width && !left; i++) emit(o, ' ');
            for (i = 0; i < n; i++) emit(o, s[i]);
            for (i = n; i < width && left; i++) emit(o, ' ');
            continue;
        }
        base = (c == 'x' || c == 'X' || c == 'p') ? 16 : c == 'o' ? 8 : 10;
        if (c == 'd' || c == 'i') {
            long sv = lng ? va_arg(ap, long) : (long)va_arg(ap, int);
            if (sv < 0) { neg = 1; v = (unsigned long)(-sv); } else v = (unsigned long)sv;
        } else v = lng ? va_arg(ap, unsigned long) : (unsigned long)va_arg(ap, unsigned int);
        n = 0;
        do { int d = (int)(v % base); t[n++] = (char)(d < 10 ? '0' + d : (c == 'X' ? 'A' : 'a') + d - 10); v /= base; } while (v);
        i = n + neg;
        if (neg && zero && !left) emit(o, '-');
        for (; i < width && !left; i++) emit(o, zero ? '0' : ' ');
        if (neg && !(zero && !left)) emit(o, '-');
        while (n) emit(o, t[--n]);
        for (; i < width && left; i++) emit(o, ' ');
        if (0) emit(o, 0);
    }
    return (int)o->len;
}

int vsnprintf(char *buf, size_t n, const char *fmt, va_list ap)
{
    out_t o;
    int r;
    o.p = buf; o.n = n; o.len = 0; o.f = 0;
    r = vformat(&o, fmt, ap);
    if (n) buf[o.len < n ? o.len : n - 1] = 0;
    return r;
}
int vsprintf(char *buf, const char *fmt, va_list ap) { return vsnprintf(buf, 32000, fmt, ap); }
int snprintf(char *buf, size_t n, const char *fmt, ...) { va_list ap; int r; va_start(ap, fmt); r = vsnprintf(buf, n, fmt, ap); va_end(ap); return r; }
int sprintf(char *buf, const char *fmt, ...) { va_list ap; int r; va_start(ap, fmt); r = vsnprintf(buf, 32000, fmt, ap); va_end(ap); return r; }
int vfprintf(FILE *f, const char *fmt, va_list ap)
{
    out_t o;
    int r;
    o.p = 0; o.n = 0; o.len = 0; o.f = f;
    r = vformat(&o, fmt, ap);
    if (f->fd <= 2) fflush(f);
    return r;
}
int fprintf(FILE *f, const char *fmt, ...) { va_list ap; int r; va_start(ap, fmt); r = vfprintf(f, fmt, ap); va_end(ap); return r; }

