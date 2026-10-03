/* ============================================================
 * YSD9000_poc  tests/c/t_vararg.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include "check.h"
#include <stdarg.h>

int sum_n(int n, ...)
{
    va_list ap; int s = 0;
    va_start(ap, n);
    while (n--) s += va_arg(ap, int);
    va_end(ap);
    return s;
}
long suml(int n, ...)
{
    va_list ap; long s = 0;
    va_start(ap, n);
    while (n--) s += va_arg(ap, long);
    va_end(ap);
    return s;
}
int mixed(const char *fmt, ...)
{
    va_list ap; int r = 0;
    va_start(ap, fmt);
    for (; *fmt; fmt++) {
        if (*fmt == 'i') r += va_arg(ap, int);
        else if (*fmt == 'c') r += va_arg(ap, int) - 'a';
        else if (*fmt == 'l') r += (int)va_arg(ap, long);
        else if (*fmt == 's') r += *va_arg(ap, char *) - '0';
    }
    va_end(ap);
    return r;
}
int apply(int (*f)(int, int), int a, int b) { return f(a, b); }
int add(int a, int b) { return a + b; }
int sub(int a, int b) { return a - b; }
int many(int a, int b, int c, int d, int e, int f, int g, int h) { return a + 2 * b + 3 * c + 4 * d + 5 * e + 6 * f + 7 * g + 8 * h; }

int main(void)
{
    CHECK(sum_n(0) == 0); CHECK(sum_n(1, 5) == 5); CHECK(sum_n(4, 1, 2, 3, 4) == 10);
    CHECK(suml(3, 100000L, 200000L, 300000L) == 600000L);
    CHECK(mixed("icls", 10, 'c', 100000L, "5") == 10 + 2 + (int)100000L + 5);
    CHECK(apply(add, 3, 4) == 7); CHECK(apply(sub, 3, 4) == -1);
    CHECK(many(1, 2, 3, 4, 5, 6, 7, 8) == 1 + 4 + 9 + 16 + 25 + 36 + 49 + 64);
    DONE();
}
