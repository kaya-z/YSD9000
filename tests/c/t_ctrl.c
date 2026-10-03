/* ============================================================
 * YSD9000_poc  tests/c/t_ctrl.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include "check.h"

int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }
int ack(int m, int n) { return m == 0 ? n + 1 : n == 0 ? ack(m - 1, 1) : ack(m - 1, ack(m, n - 1)); }
int fact(int n) { if (n <= 1) return 1; return n * fact(n - 1); }
int hanoi_moves;
void hanoi(int n, int a, int b, int c) { if (n == 0) return; hanoi(n - 1, a, c, b); hanoi_moves++; hanoi(n - 1, c, b, a); }
int calls;
int side(int v) { calls++; return v; }
int classify(int x)
{
    switch (x) {
    case 0: return 100;
    case 1: case 2: return 200;
    case 5: x += 10;                /* fallthrough */
    case 6: return x;
    default: return -1;
    }
}
int count_digits(int n) { int c = 0; do { c++; n /= 10; } while (n); return c; }

int main(void)
{
    int i, j, s, k;
    CHECK(fib(15) == 610); CHECK(ack(2, 3) == 9); CHECK(fact(7) == 5040);
    hanoi(6, 1, 2, 3); CHECK(hanoi_moves == 63);
    CHECK(classify(0) == 100); CHECK(classify(1) == 200); CHECK(classify(2) == 200); CHECK(classify(5) == 15);
    CHECK(classify(6) == 6); CHECK(classify(7) == -1); CHECK(classify(-3) == -1);
    s = 0; for (i = 0; i < 10; i++) { if (i == 3) continue; if (i == 8) break; s += i; } CHECK(s == 25);
    s = 0; i = 10; while (i > 0) { s += i; i -= 3; } CHECK(s == 22);
    CHECK(count_digits(0) == 1); CHECK(count_digits(12345) == 5);
    s = 0; for (i = 0; i < 5; i++) for (j = 0; j < 5; j++) { if (j > i) break; s++; } CHECK(s == 15);
    k = 0; for (;;) { if (++k >= 7) break; } CHECK(k == 7);
    calls = 0; if (side(0) && side(1)) { } CHECK(calls == 1);
    calls = 0; if (side(1) || side(1)) { } CHECK(calls == 1);
    calls = 0; if (side(1) && side(0) || side(1)) { } CHECK(calls == 3);
    i = 0; k = 0;
again:
    if (i < 5) { i++; k += i; goto again; }
    CHECK(k == 15);
    s = 0; for (i = 0; i < 100; i++) { switch (i % 4) { case 0: s += 1; break; case 1: s += 10; break; default: s += 100; break; } }
    CHECK(s == 25 + 250 + 5000);
    for (i = 0, j = 10; i < j; i++, j--) ;
    CHECK(i == 5 && j == 5);
    i = 5; s = i > 3 ? i < 10 ? 1 : 2 : 3; CHECK(s == 1);
    s = 0; { int t; for (t = 0; t < 3; t++) { int u = t * 2; s += u; } } CHECK(s == 6);
    DONE();
}
