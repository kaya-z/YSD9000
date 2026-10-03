/* ============================================================
 * YSD9000_poc  lib/stdio.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* minimal stdio: printf family (d i u x X o c s p %, flags - 0 + space #, width, precision, h l) */
#include <stdio.h>
#include <string.h>

typedef struct { char *buf; size_t pos, cap; int count; int console; } sink_t;

static void put(sink_t *s, int c)
{
    s->count++;
    if (s->console) { putchar(c); return; }
    if (s->pos + 1 < s->cap) s->buf[s->pos] = c;
    s->pos++;
}

static void pad(sink_t *s, int n, int c) { while (n-- > 0) put(s, c); }

static int conv_ulong(char *end, unsigned long v, unsigned int base, int upper)
{
    int n = 0;
    const char *digs = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    if (v == 0) { *--end = '0'; return 1; }
    while (v) { *--end = digs[(unsigned int)(v % base)]; v /= base; n++; }
    return n;
}
static int conv_uint(char *end, unsigned int v, unsigned int base, int upper)
{
    int n = 0;
    const char *digs = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    if (v == 0) { *--end = '0'; return 1; }
    while (v) { *--end = digs[v % base]; v /= base; n++; }
    return n;
}

static void do_printf(sink_t *s, const char *fmt, va_list ap)
{
    char tmp[34];
    for (; *fmt; fmt++) {
        int left = 0, zero = 0, plus = 0, space = 0, alt = 0, width = 0, prec = -1, lng = 0;
        int base, upper, neg, len, c, signd;
        unsigned long uv;
        const char *str;
        char *end;
        if (*fmt != '%') { put(s, *fmt); continue; }
        fmt++;
        for (;; fmt++) {
            if (*fmt == '-') left = 1;
            else if (*fmt == '0') zero = 1;
            else if (*fmt == '+') plus = 1;
            else if (*fmt == ' ') space = 1;
            else if (*fmt == '#') alt = 1;
            else break;
        }
        if (*fmt == '*') { width = va_arg(ap, int); if (width < 0) { left = 1; width = -width; } fmt++; }
        else while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        if (*fmt == '.') {
            fmt++; prec = 0;
            if (*fmt == '*') { prec = va_arg(ap, int); fmt++; }
            else while (*fmt >= '0' && *fmt <= '9') prec = prec * 10 + (*fmt++ - '0');
        }
        while (*fmt == 'l' || *fmt == 'h') { if (*fmt == 'l') lng = 1; fmt++; }
        c = *fmt;
        if (!c) break;
        switch (c) {
        case '%': put(s, '%'); continue;
        case 'c': {
            c = va_arg(ap, int);
            if (!left) pad(s, width - 1, ' ');
            put(s, c);
            if (left) pad(s, width - 1, ' ');
            continue;
        }
        case 's': {
            str = va_arg(ap, const char *);
            if (!str) str = "(null)";
            len = 0;
            while (str[len] && (prec < 0 || len < prec)) len++;
            {
                int slen = len;
                if (!left) pad(s, width - slen, ' ');
                while (len--) put(s, *str++);
                if (left) pad(s, width - slen, ' ');
            }
            continue;
        }
        case 'd': case 'i': base = 10; signd = 1; upper = 0; break;
        case 'u': base = 10; signd = 0; upper = 0; break;
        case 'x': base = 16; signd = 0; upper = 0; break;
        case 'X': base = 16; signd = 0; upper = 1; break;
        case 'o': base = 8; signd = 0; upper = 0; break;
        case 'p': base = 16; signd = 0; upper = 0; lng = 0; alt = 1; break;
        default: put(s, '%'); put(s, c); continue;
        }
        neg = 0;
        if (lng) {
            if (signd) { long sv = va_arg(ap, long); if (sv < 0) { neg = 1; uv = -(unsigned long)sv; } else uv = sv; }
            else uv = va_arg(ap, unsigned long);
        } else {
            if (signd) { int sv = va_arg(ap, int); if (sv < 0) { neg = 1; uv = (unsigned int)(-sv); } else uv = (unsigned int)sv; }
            else uv = va_arg(ap, unsigned int);
        }
        end = tmp + sizeof tmp;
        if (lng && (uv >> 16)) len = conv_ulong(end, uv, base, upper);
        else len = conv_uint(end, (unsigned int)uv, base, upper);
        {
            const char *prefix = "";
            int plen = 0, zeros = 0, total;
            if (neg) { prefix = "-"; plen = 1; }
            else if (signd && plus) { prefix = "+"; plen = 1; }
            else if (signd && space) { prefix = " "; plen = 1; }
            else if (alt && base == 16 && uv != 0) { prefix = upper ? "0X" : "0x"; plen = 2; }
            if (prec >= 0 && prec > len) zeros = prec - len;
            total = plen + zeros + len;
            if (zero && !left && prec < 0 && width > total) zeros += width - total;
            if (!left) pad(s, width - (plen + zeros + len), ' ');
            while (plen--) put(s, *prefix++);
            pad(s, zeros, '0');
            str = end - len;
            while (len--) put(s, *str++);
            if (left) pad(s, width - total, ' ');
        }
    }
}

int vprintf(const char *fmt, va_list ap)
{
    sink_t s;
    s.console = 1; s.count = 0; s.buf = 0; s.pos = s.cap = 0;
    do_printf(&s, fmt, ap);
    return s.count;
}
int vsnprintf(char *buf, size_t n, const char *fmt, va_list ap)
{
    sink_t s;
    s.console = 0; s.count = 0; s.buf = buf; s.pos = 0; s.cap = n;
    do_printf(&s, fmt, ap);
    if (n) buf[s.pos < n ? s.pos : n - 1] = 0;
    return s.count;
}
int vsprintf(char *buf, const char *fmt, va_list ap) { return vsnprintf(buf, 32767u, fmt, ap); }
int printf(const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vprintf(fmt, ap);
    va_end(ap);
    return r;
}
int sprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vsnprintf(buf, 32767u, fmt, ap);
    va_end(ap);
    return r;
}
int snprintf(char *buf, size_t n, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return r;
}
int puts(const char *s)
{
    while (*s) putchar(*s++);
    putchar('\n');
    return 0;
}
char *gets(char *s)
{
    char *p = s;
    int c;
    while ((c = getchar()) != '\n' && c != EOF && c != '\r') *p++ = c;
    *p = 0;
    return s;
}
