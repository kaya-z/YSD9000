/* ============================================================
 * YSD9000_poc  lib/rt.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* 32-bit division helpers (shift-subtract; 16-bit fast path) */
typedef unsigned long ulong_t;

static ulong_t udivmod(ulong_t n, ulong_t d, ulong_t *rem)
{
    ulong_t q = 0, r = 0, bit;
    if ((unsigned int)(n >> 16) == 0 && (unsigned int)(d >> 16) == 0) {
        if ((unsigned int)d == 0) { *rem = n; return 0xFFFFFFFFUL; }
        *rem = (unsigned int)n % (unsigned int)d;
        return (unsigned int)n / (unsigned int)d;
    }
    if (d == 0) { *rem = n; return 0xFFFFFFFFUL; }
    bit = 0x80000000UL;
    while (bit) {
        r = (r << 1) | ((n & bit) ? 1 : 0);
        if (r >= d) { r -= d; q |= bit; }
        bit >>= 1;
    }
    *rem = r;
    return q;
}

ulong_t __udivsi3(ulong_t n, ulong_t d) { ulong_t r; return udivmod(n, d, &r); }
ulong_t __umodsi3(ulong_t n, ulong_t d) { ulong_t r; udivmod(n, d, &r); return r; }
long __divsi3(long n, long d)
{
    ulong_t r;
    int neg = 0;
    if (n < 0) { n = -n; neg = !neg; }
    if (d < 0) { d = -d; neg = !neg; }
    ulong_t q = udivmod((ulong_t)n, (ulong_t)d, &r);
    return neg ? -(long)q : (long)q;
}
long __modsi3(long n, long d)
{
    ulong_t r;
    int neg = 0;
    if (n < 0) { n = -n; neg = 1; }
    if (d < 0) d = -d;
    udivmod((ulong_t)n, (ulong_t)d, &r);
    return neg ? -(long)r : (long)r;
}
