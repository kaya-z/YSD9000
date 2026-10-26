/* ============================================================
 * YSD9000_poc  tests/c/t_inline.c
 * Version : 0.1.0
 * Date    : 2026-10-26
 * History :
 *   0.1.0  2026-10-26  Initial release.
 * ============================================================ */
/* small functions that the compiler of MK09 puts into the callers (cg: the arguments, char parameters, stores, side effects of arguments) */
#include "check.h"

int g1, g2;
int arr[4];

static int add(int a, int b) { return a + b; }
static int twice(int a) { return a + a; }
static int sq(int a) { return a * a; }
static int cg(char c) { return c; }
static unsigned cb(unsigned char c) { return c; }
static int lt(int a, int b) { return a < b; }
static void setg(int v) { g1 = v; g2 = v + 1; }
static void put(int *p, int v) { *p = v; }
static void swapish(int *p, int *q) { *p = *q; *q = *p + 1; }
static int rd(void) { return g1; }
static int ret_const(void) { return 7; }
static void nothing(int a) { (void)a; }
static int inc_g(int a) { g1 += a; return g1; }
static int first(int a, int b) { return a; }

int counter;
static int next(void) { return ++counter; }

int main(void)
{
    int x = 5, y = 7, z, i;
    CHECK(add(x, y) == 12);
    CHECK(add(add(1, 2), add(3, 4)) == 10);
    CHECK(twice(x + 1) == 12);
    CHECK(twice(next()) == 2 * counter);
    CHECK(sq(x) == 25);
    CHECK(sq(next()) == counter * counter);
    CHECK(cg(200) == -56);
    CHECK(cg(x) == 5);
    CHECK(cb(-1) == 255);
    CHECK(cb(x + 256) == 5);
    CHECK(lt(x, y) == 1 && lt(y, x) == 0);
    setg(10);
    CHECK(g1 == 10 && g2 == 11);
    setg(x);
    CHECK(g1 == 5 && g2 == 6);
    setg(g1 + 3);                       /* the argument reads what the body stores */
    CHECK(g1 == 8 && g2 == 9);
    setg(g2);
    CHECK(g1 == 9 && g2 == 10);
    put(&z, 33);
    CHECK(z == 33);
    put(&arr[2], x);
    CHECK(arr[2] == 5);
    put(&x, x + 1);
    CHECK(x == 6);
    x = 1; y = 2;
    swapish(&x, &y);
    CHECK(x == 2 && y == 3);
    swapish(&x, &x);
    CHECK(x == 3);
    g1 = 4;
    CHECK(rd() == 4);
    CHECK(ret_const() + 1 == 8);
    nothing(next());
    CHECK(counter == 3 || counter > 3);
    g1 = 1;
    CHECK(inc_g(2) == 3 && g1 == 3);
    CHECK(inc_g(inc_g(1)) == 8);
    i = counter;
    z = first(1, next());               /* an argument with side effects that is not used */
    CHECK(counter == i + 1 && z == 1);
    z = first(i, 0) + first(i + 1, 0);
    CHECK(z == 2 * i + 1);
    for (i = 0; i < 4; i++) put(&arr[i], add(i, 10));
    CHECK(arr[0] == 10 && arr[3] == 13);
    DONE();
}
