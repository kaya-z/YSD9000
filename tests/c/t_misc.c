/* ============================================================
 * YSD9000_poc  tests/c/t_misc.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include "check.h"
#include <stddef.h>

typedef unsigned int uint;
typedef struct list { int v; struct list *n; } list_t;
#define SQ(x) ((x) * (x))
#define MAXV(a, b) ((a) > (b) ? (a) : (b))
#define STR(x) #x
#define CAT(a, b) a##b
#define LEN 5
#if LEN > 3 && defined(LEN)
#define BIG 1
#else
#define BIG 0
#endif
volatile int vv;
int arr5[LEN];
static int sdata = 3;
int recur(int n) { return n == 0 ? 0 : 1 + recur(n - 1); }
void noop(void) { }
int returns_void_call(void) { noop(); return 9; }
int shadow(int x) { int r = x; { int x = 100; r += x; } return r + x; }
unsigned long fnv(const char *s) { unsigned long h = 2166136261UL; while (*s) { h ^= (unsigned char)*s++; h *= 16777619UL; } return h; }

int main(void)
{
    uint u = 10;
    list_t a = { 1, 0 }, b = { 2, &a };
    int CAT(x, y) = 4, i;
    char str[] = STR(hello);
    CHECK(SQ(5) == 25); CHECK(SQ(1 + 2) == 9); CHECK(MAXV(3, 9) == 9); CHECK(BIG == 1);
    CHECK(xy == 4); CHECK(str[0] == 'h' && str[4] == 'o' && sizeof(str) == 6);
    CHECK(sizeof(arr5) == 2 * LEN); CHECK(sizeof(list_t) == 4); CHECK(sizeof(uint) == 2); CHECK(sizeof(int[7]) == 14);
    vv = 5; vv += 2; CHECK(vv == 7);
    CHECK(recur(100) == 100); CHECK(returns_void_call() == 9); CHECK(shadow(5) == 110);
    CHECK(b.n->v == 1); CHECK(sdata == 3);
    CHECK(fnv("a") == 0xE40C292CUL); CHECK(fnv("hello") == 0x4F9F2CABUL);
    {
        int x = 3;
        int y = x++ + ++x;                 /* unspecified order: only check the final value */
        CHECK(x == 5); (void)y;
    }
    for (i = 0; i < 3; i++) { register int r = i; CHECK(r == i); }
    CHECK(__LINE__ > 0); CHECK(u / 3 == 3);
    DONE();
}
