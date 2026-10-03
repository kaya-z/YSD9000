/* ============================================================
 * YSD9000_poc  tests/c/t_regs.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include "check.h"
/* register pressure: many simultaneously live values, spills, calls in the middle */
int id(int x) { return x; }
int big(int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, int m, int n, int o, int p)
{
    int t1 = a + b, t2 = c + d, t3 = e + f, t4 = g + h, t5 = i + j, t6 = k + l, t7 = m + n, t8 = o + p;
    int u1 = t1 * t2, u2 = t3 * t4, u3 = t5 * t6, u4 = t7 * t8;
    return u1 + u2 + u3 + u4 + id(a) + id(p) + t1 + t2 + t3 + t4 + t5 + t6 + t7 + t8;
}
int main(void)
{
    int v0 = id(1), v1 = id(2), v2 = id(3), v3 = id(4), v4 = id(5), v5 = id(6), v6 = id(7), v7 = id(8), v8 = id(9), v9 = id(10);
    int v10 = id(11), v11 = id(12), v12 = id(13), v13 = id(14), v14 = id(15), v15 = id(16);
    int s = v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
    int p = v0 * v1 + v2 * v3 + v4 * v5 + v6 * v7 + v8 * v9 + v10 * v11 + v12 * v13 + v14 * v15;
    int r;
    CHECK(s == 136); CHECK(p == 2 + 12 + 30 + 56 + 90 + 132 + 182 + 240);
    r = big(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16);
    CHECK(r == (3 * 7) + (11 * 15) + (19 * 23) + (27 * 31) + 1 + 16 + 3 + 7 + 11 + 15 + 19 + 23 + 27 + 31);
    CHECK(((((v0 + v1) * (v2 + v3)) - ((v4 + v5) * (v6 + v7))) + (((v8 + v9) * (v10 + v11)) - ((v12 + v13) * (v14 + v15)))) == (3 * 7 - 11 * 15) + (19 * 23 - 27 * 31));
    {
        int arr[20], i, sum = 0;
        for (i = 0; i < 20; i++) arr[i] = i * 3 + id(1);
        for (i = 0; i < 20; i++) sum += arr[i] * (i + v0) + id(arr[19 - i]);
        CHECK(sum == 8780);
    }
    DONE();
}
