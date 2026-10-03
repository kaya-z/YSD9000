/* ============================================================
 * YSD9000_poc  tests/c/t1.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
int add(int a, int b) { return a + b; }
int fib(int n) { return n < 2 ? n : fib(n-1) + fib(n-2); }
int sum(int *p, int n) { int s = 0; int i; for (i = 0; i < n; i++) s += p[i]; return s; }
char buf[16];
long lmul(long a, long b) { return a * b + 1L; }
