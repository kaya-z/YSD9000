/* ============================================================
 * YSD9000_poc  tests/c/t_static.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include "check.h"
#include <string.h>

int a = 5, b[4] = { 1, 2, 3, 4 }, c[2][3] = { { 1, 2, 3 }, { 4, 5, 6 } };
char name[] = "static", *msg = "pointer string";
char zeros[100];
int uninit;
long lval = -5L;
unsigned char bytes[] = { 1, 2, 255 };
const char *names[] = { "zero", "one", "two" };
int *pa = &a, *pb = b + 2;
char *pm = name + 2;
struct s { int x; char *p; } stab[] = { { 1, "one" }, { 2, "two" }, { 3, 0 } };
int (*fns[2])(void);
static int sfun(void) { return 77; }
int (*sf)(void) = sfun;
enum { N = 3, M = N * 2 };
int sized[M + 1];
static int counter(void) { static int n; return ++n; }
static int counter2(void) { static int n = 10; return n++; }
int bss_arr[500];

int main(void)
{
    int i, s;
    CHECK(a == 5); CHECK(b[3] == 4); CHECK(c[1][2] == 6); CHECK(c[0][0] == 1);
    CHECK(strcmp(name, "static") == 0); CHECK(sizeof(name) == 7); CHECK(strcmp(msg, "pointer string") == 0);
    for (i = 0; i < 100; i++) CHECK(zeros[i] == 0);
    CHECK(uninit == 0); CHECK(lval == -5L); CHECK(bytes[2] == 255 && sizeof(bytes) == 3);
    CHECK(strcmp(names[1], "one") == 0); CHECK(names[2][0] == 't');
    CHECK(*pa == 5); CHECK(*pb == 3); *pa = 6; CHECK(a == 6); CHECK(*pm == 'a');
    CHECK(stab[1].x == 2 && strcmp(stab[2 - 1].p, "two") == 0 && stab[2].p == 0);
    CHECK(sf() == 77);
    CHECK(sizeof(sized) == 14); CHECK(N == 3 && M == 6);
    CHECK(counter() == 1); CHECK(counter() == 2); CHECK(counter() == 3);
    CHECK(counter2() == 10); CHECK(counter2() == 11);
    s = 0; for (i = 0; i < 500; i++) { bss_arr[i] = i; s += bss_arr[i] & 1; } CHECK(s == 250);
    {
        static const char tab[] = "0123456789ABCDEF";
        CHECK(tab[11] == 'B');
    }
    fns[0] = sfun; CHECK(fns[0]() == 77);
    DONE();
}
