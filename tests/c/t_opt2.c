/* ============================================================
 * YSD9000_poc  tests/c/t_opt2.c
 * Version : 0.1.0
 * Date    : 2026-10-18
 * History :
 *   0.1.0  2026-10-18  Initial release (the -O2 passes: multiplication by constants, CSE, loop invariants, [Rb+sym], [Rb]+, memory operands).
 * ============================================================ */
#include "check.h"
#include <string.h>

/* ---- multiplication by constants: x * k against shift and add with a variable multiplier ---- */
static unsigned ref_mul(unsigned x, unsigned k) { unsigned r = 0, b; for (b = 0; b < 16; b++) if ((k >> b) & 1) r += x << b; return r; }
static int mp0(int x) { return x * 0; }
static int mp1(int x) { return x * 1; }
static int mp2(int x) { return x * 2; }
static int mp3(int x) { return x * 3; }
static int mp5(int x) { return x * 5; }
static int mp6(int x) { return x * 6; }
static int mp7(int x) { return x * 7; }
static int mp9(int x) { return x * 9; }
static int mp10(int x) { return x * 10; }
static int mp11(int x) { return x * 11; }
static int mp12(int x) { return x * 12; }
static int mp13(int x) { return x * 13; }
static int mp14(int x) { return x * 14; }
static int mp15(int x) { return x * 15; }
static int mp17(int x) { return x * 17; }
static int mp25(int x) { return x * 25; }
static int mp31(int x) { return x * 31; }
static int mp63(int x) { return x * 63; }
static int mp100(int x) { return x * 100; }
static int mp127(int x) { return x * 127; }
static int mp255(int x) { return x * 255; }
static int mp257(int x) { return x * 257; }
static int mp1000(int x) { return x * 1000; }
static int mp4097(int x) { return x * 4097; }
static int mp12345(int x) { return x * 12345; }
static int mp32767(int x) { return x * 32767; }
static int mn1(int x) { return x * -1; }
static int mn2(int x) { return x * -2; }
static int mn3(int x) { return x * -3; }
static int mn5(int x) { return x * -5; }
static int mn7(int x) { return x * -7; }
static int mn10(int x) { return x * -10; }
static int mn100(int x) { return x * -100; }
static int mn255(int x) { return x * -255; }
static int mn1000(int x) { return x * -1000; }
static int mn12345(int x) { return x * -12345; }
static int xs[] = { 0, 1, -1, 2, 3, -7, 100, 255, -256, 12345, 32767, -32768 };
static void test_mul(void)
{
    int k, n = sizeof xs / sizeof xs[0];
    for (k = 0; k < n; k++) {
        int x = xs[k];
CHECK((unsigned)mp0(x) == (ref_mul((unsigned)x, 0) & 0xFFFF)); CHECK((unsigned)mp1(x) == (ref_mul((unsigned)x, 1) & 0xFFFF)); CHECK((unsigned)mp2(x) == (ref_mul((unsigned)x, 2) & 0xFFFF)); CHECK((unsigned)mp3(x) == (ref_mul((unsigned)x, 3) & 0xFFFF)); CHECK((unsigned)mp5(x) == (ref_mul((unsigned)x, 5) & 0xFFFF)); CHECK((unsigned)mp6(x) == (ref_mul((unsigned)x, 6) & 0xFFFF)); CHECK((unsigned)mp7(x) == (ref_mul((unsigned)x, 7) & 0xFFFF)); CHECK((unsigned)mp9(x) == (ref_mul((unsigned)x, 9) & 0xFFFF)); CHECK((unsigned)mp10(x) == (ref_mul((unsigned)x, 10) & 0xFFFF)); CHECK((unsigned)mp11(x) == (ref_mul((unsigned)x, 11) & 0xFFFF)); CHECK((unsigned)mp12(x) == (ref_mul((unsigned)x, 12) & 0xFFFF)); CHECK((unsigned)mp13(x) == (ref_mul((unsigned)x, 13) & 0xFFFF)); CHECK((unsigned)mp14(x) == (ref_mul((unsigned)x, 14) & 0xFFFF)); CHECK((unsigned)mp15(x) == (ref_mul((unsigned)x, 15) & 0xFFFF)); CHECK((unsigned)mp17(x) == (ref_mul((unsigned)x, 17) & 0xFFFF)); CHECK((unsigned)mp25(x) == (ref_mul((unsigned)x, 25) & 0xFFFF)); CHECK((unsigned)mp31(x) == (ref_mul((unsigned)x, 31) & 0xFFFF)); CHECK((unsigned)mp63(x) == (ref_mul((unsigned)x, 63) & 0xFFFF)); CHECK((unsigned)mp100(x) == (ref_mul((unsigned)x, 100) & 0xFFFF)); CHECK((unsigned)mp127(x) == (ref_mul((unsigned)x, 127) & 0xFFFF)); CHECK((unsigned)mp255(x) == (ref_mul((unsigned)x, 255) & 0xFFFF)); CHECK((unsigned)mp257(x) == (ref_mul((unsigned)x, 257) & 0xFFFF)); CHECK((unsigned)mp1000(x) == (ref_mul((unsigned)x, 1000) & 0xFFFF)); CHECK((unsigned)mp4097(x) == (ref_mul((unsigned)x, 4097) & 0xFFFF)); CHECK((unsigned)mp12345(x) == (ref_mul((unsigned)x, 12345) & 0xFFFF)); CHECK((unsigned)mp32767(x) == (ref_mul((unsigned)x, 32767) & 0xFFFF));
        CHECK((unsigned)mn1(x) == (ref_mul((unsigned)x, 65535) & 0xFFFF)); CHECK((unsigned)mn2(x) == (ref_mul((unsigned)x, 65534) & 0xFFFF)); CHECK((unsigned)mn3(x) == (ref_mul((unsigned)x, 65533) & 0xFFFF)); CHECK((unsigned)mn5(x) == (ref_mul((unsigned)x, 65531) & 0xFFFF)); CHECK((unsigned)mn7(x) == (ref_mul((unsigned)x, 65529) & 0xFFFF)); CHECK((unsigned)mn10(x) == (ref_mul((unsigned)x, 65526) & 0xFFFF)); CHECK((unsigned)mn100(x) == (ref_mul((unsigned)x, 65436) & 0xFFFF)); CHECK((unsigned)mn255(x) == (ref_mul((unsigned)x, 65281) & 0xFFFF)); CHECK((unsigned)mn1000(x) == (ref_mul((unsigned)x, 64536) & 0xFFFF)); CHECK((unsigned)mn12345(x) == (ref_mul((unsigned)x, 53191) & 0xFFFF));
    }
}

/* ---- common subexpressions and loads against stores through pointers ---- */
int g1, g2, g3;
int garr[8];
struct S { int a, b; char c; } gs;
volatile int vv;
static int alias1(int *p) { g1 = 5; *p = 7; return g1; }
static int alias2(int *p, int *q) { int a = *p; *q = 9; return a + *p; }
static int alias3(struct S *s) { int x = s->a; s->b = 3; return x + s->a; }
static int alias4(int i, int j) { int a = garr[i]; garr[j] = 77; return a + garr[i]; }
static void bump(void) { g1 += 100; }
static int clobber(void) { int a = g1; bump(); return a + g1; }
static int same_expr(int a, int b) { int x = a * 3 + b, y = a * 3 + b; return x + y; }
static int redef(int a, int b) { int x = a + b; a = a + 1; int y = a + b; return x * 10 + y; }
static int byte_word(char *p) { int a = p[0]; p[0] = 5; int b = p[0]; return a * 100 + b; }
static int vol_twice(void) { int a = vv; int b = vv; return a + b; }
static void test_cse(void)
{
    int t;
    CHECK(alias1(&g1) == 7); CHECK(alias1(&g2) == 5);
    t = 4; CHECK(alias2(&t, &t) == 4 + 9); CHECK(alias2(&t, &g1) == 9 + 9);
    gs.a = 10; CHECK(alias3(&gs) == 20);
    garr[2] = 1; CHECK(alias4(2, 2) == 1 + 77); garr[2] = 1; CHECK(alias4(2, 3) == 1 + 1);
    g1 = 1; CHECK(clobber() == 1 + 101);
    CHECK(same_expr(4, 5) == 34); CHECK(redef(2, 3) == 5 * 10 + 6);
    { char b[2]; b[0] = 9; CHECK(byte_word(b) == 905); }
    vv = 21; CHECK(vol_twice() == 42);
}

/* ---- loops: invariant code, and invariant-looking loads that the loop changes ---- */
int lg, lh;
int *lp;
static int inv1(int n, int k, int m) { int s = 0, i; for (i = 0; i < n; i++) { s += i * 7 + k * 3 + lg; garr[i & 7] = s + (k << 2) + m * 5; } return s; }
static int inv2(int n) { int s = 0, i; for (i = 0; i < n; i++) { s += lg; lg++; } return s; }
static int inv3(int n) { int s = 0, i; for (i = 0; i < n; i++) { s += lg; *lp = i; } return s; }
static int inv4(int n, int d) { int s = 0, i; for (i = 0; i < n; i++) s += 100 / d; return s; }
static int inv5(int n) { int s = 0, i; for (i = 0; i < n; i++) { s += lh; lh = 3; } return s; }
static int inv6(int n, int k) { int s = 0, i = 0; while (i < n) { int t = k * 9 + 1; if (i & 1) s += t; i++; } return s; }
static void test_loops(void)
{
    int i, s, k, m, n;
    lg = 2; s = 0;
    for (n = 0; n < 6; n++) {
        for (i = 0, k = 3, m = 4; i < n; i++) { }
        s = inv1(n, 3, 4);
        { int e = 0, j; for (j = 0; j < n; j++) { e += j * 7 + 9 + 2; garr[j & 7] = e + 12 + 20; } CHECK(s == e); CHECK(n == 0 || garr[(n - 1) & 7] == e + 32); }
    }
    lg = 5; CHECK(inv2(4) == 5 + 6 + 7 + 8); CHECK(lg == 9);
    lg = 0; lp = &lg; CHECK(inv3(4) == 0 + 0 + 1 + 2);
    CHECK(inv4(0, 0) == 0); CHECK(inv4(3, 5) == 60);
    lh = 1; CHECK(inv5(3) == 1 + 3 + 3);
    CHECK(inv6(5, 2) == 19 * 2); CHECK(inv6(0, 2) == 0);
}

/* ---- [Rb+sym]: arrays of words, bytes, structures ---- */
int wa[16]; char ba[32]; struct S sa[4]; int w2[3][4];
static int idx_test(int n)
{
    int i, s = 0;
    for (i = 0; i < n; i++) { wa[i] = i * 3; ba[i] = (char)(i + 1); sa[i & 3].a = i; sa[i & 3].c = (char)(i * 2); }
    for (i = 0; i < n; i++) s += wa[i] + ba[i] + sa[i & 3].a + sa[i & 3].c;
    return s;
}
static void test_index(void)
{
    int i, j, e = 0;
    for (i = 0; i < 12; i++) e += i * 3 + (i + 1) + (i & 3 ? 0 : 0);
    CHECK(idx_test(1) == 0 + 1 + 0 + 0);
    CHECK(idx_test(4) == (0 + 3 + 6 + 9) + (1 + 2 + 3 + 4) + (0 + 1 + 2 + 3) + (0 + 2 + 4 + 6));
    for (i = 0; i < 3; i++) for (j = 0; j < 4; j++) w2[i][j] = i * 10 + j;
    CHECK(w2[2][3] == 23); CHECK(w2[1][2] == 12);
    j = 3; i = 2; CHECK(w2[i][j] + w2[j - 2][i] == 23 + 12);
}

/* ---- [Rb]+ : *p++ in all shapes ---- */
static void copyb(char *d, const char *s) { while ((*d++ = *s++)) ; }
static void copyw(int *d, const int *s, int n) { while (n--) *d++ = *s++; }
static int sumw(const int *p, int n) { int s = 0; while (n--) s += *p++; return s; }
static int twice_inc(int *p) { int a = *p++; int b = *p++; return a * 10 + b; }
static int p_after(int *p) { int a = *p++; return a + (int)(p - garr); }
static int store_ptr(int **q, int *p) { *q++ = p++; return (int)(p - garr); }
static int use_between(int *p) { int a = *p; p++; int b = *p; return a * 10 + b; }
static int many_live(const char *s, int a, int b, int c, int d, int e, int f, int g, int h, int i, int j, int k, int l, int m)
{
    int n = 0;
    while (*s++) n++;
    return n + a + b + c + d + e + f + g + h + i + j + k + l + m;
}
static void test_postinc(void)
{
    char b[16]; int w[6], v[6] = { 1, 2, 3, 4, 5, 6 }, k; int *ptrs[3];
    copyb(b, "hello"); CHECK(strcmp(b, "hello") == 0);
    copyw(w, v, 6); CHECK(w[0] == 1 && w[5] == 6); CHECK(sumw(w, 6) == 21);
    garr[0] = 3; garr[1] = 4; CHECK(twice_inc(garr) == 34);
    garr[0] = 8; CHECK(p_after(garr) == 8 + 1);
    CHECK(store_ptr(ptrs, &garr[2]) == 3); CHECK(ptrs[0] == &garr[2]);
    garr[0] = 6; garr[1] = 7; CHECK(use_between(garr) == 67);
    CHECK(many_live("abc", 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13) == 3 + 91);
    for (k = 0; k < 6; k++) w[k] = k;
    { int *p = w; int s = 0; while (p < w + 6) s += *p++ * 2; CHECK(s == 30); }
    { char *p = b; int c = 0; while (*p) { if (*p++ == 'l') c++; } CHECK(c == 2); }
}

/* ---- memory operands of ADD/SUB/AND/OR/XOR and compares ---- */
int ma, mb;
static int mem1(int x) { return x + ma; }
static int mem2(int x) { return x - ma; }
static int mem3(int x) { return ma - x; }
static int mem4(int x) { return (x & ma) | (x ^ mb); }
static int mem5(int x) { if (x < ma) return 1; if (ma < x) return 2; return 3; }
static int mem6(int *p, int x) { return x + p[1] - p[2]; }
static int mem7(int *p) { p = (int *)((char *)p + *p); return *p; }
static int mem8(int x) { int t[2]; t[0] = 5; t[1] = x; return t[0] + t[1] - t[0]; }
static void test_memop(void)
{
    int a[3], b[8];
    ma = 7; mb = 12;
    CHECK(mem1(3) == 10); CHECK(mem2(10) == 3); CHECK(mem3(3) == 4); CHECK(mem4(6) == ((6 & 7) | (6 ^ 12)));
    CHECK(mem5(3) == 1); CHECK(mem5(9) == 2); CHECK(mem5(7) == 3);
    a[0] = 0; a[1] = 20; a[2] = 5; CHECK(mem6(a, 100) == 115);
    b[0] = 4; b[2] = 0x1234; CHECK(mem7(b) == 0x1234);
    CHECK(mem8(9) == 9);
}

int main(void)
{
    test_mul();
    test_cse();
    test_loops();
    test_index();
    test_postinc();
    test_memop();
    DONE();
}
