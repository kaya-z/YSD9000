/* ============================================================
 * YSD9000_poc  tests/c/hello.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include <stdio.h>
#include <string.h>

struct pt { int x, y; };
int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }

int main(void)
{
    char buf[32];
    struct pt p = { 3, 4 };
    long big = 100000L;
    printf("Hello from C on YSD9000_poc!\n");
    printf("fib(10)=%d p=(%d,%d) big=%ld %lx\n", fib(10), p.x, p.y, big * 3 + 7, big);
    strcpy(buf, "string");
    printf("%s len=%d [%5d] [%-5d] [%05d] %c %x\n", buf, (int)strlen(buf), 42, 42, 42, 'Z', 255);
    return 0;
}
