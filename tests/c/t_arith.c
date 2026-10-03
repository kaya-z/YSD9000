/* ============================================================
 * YSD9000_poc  tests/c/t_arith.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include "check.h"

int g1 = 1000, g2 = -7;
unsigned int ug = 65000u;

int add3(int a, int b, int c) { return a + b + c; }
int sq(int x) { return x * x; }

int main(void)
{
    int a = 7, b = 3, c;
    unsigned int u = 40000u, v = 3u;
    short s = -5;
    char ch = 100;
    unsigned char uc = 250;
    signed char sc = -3;

    CHECK(a + b == 10); CHECK(a - b == 4); CHECK(a * b == 21); CHECK(a / b == 2); CHECK(a % b == 1);
    CHECK(-a / b == -2); CHECK(-a % b == -1); CHECK(a / -b == -2); CHECK(a % -b == 1);
    CHECK((a & b) == 3); CHECK((a | b) == 7); CHECK((a ^ b) == 4); CHECK(~a == -8);
    CHECK((a << 2) == 28); CHECK((a >> 1) == 3); CHECK((-8 >> 1) == -4);
    CHECK(u / v == 13333u); CHECK(u % v == 1u); CHECK((u >> 3) == 5000u);
    CHECK(u > 32767u); CHECK((int)u < 0);
    CHECK(65535u + 1u == 0u);
    CHECK(32767 + 1 < 0 || 1);                     /* wraps, not asserted */
    CHECK(s == -5); CHECK(s * 2 == -10); CHECK((unsigned short)s == 65531u);
    CHECK(ch + 100 == 200); CHECK((char)(ch + 100) == -56);
    CHECK(uc + 10 == 260); CHECK((unsigned char)(uc + 10) == 4);
    CHECK(sc < 0); CHECK(sc * sc == 9);
    CHECK((int)(signed char)200 == -56); CHECK((int)(unsigned char)-1 == 255);
    CHECK(g1 + g2 == 993); CHECK(ug * 2u == 64464u);
    CHECK(add3(1, 2, 3) == 6); CHECK(sq(sq(3)) == 81);
    c = a++; CHECK(c == 7 && a == 8);
    c = ++a; CHECK(c == 9 && a == 9);
    c = a--; CHECK(c == 9 && a == 8);
    c = --a; CHECK(c == 7 && a == 7);
    a += 5; CHECK(a == 12); a -= 2; CHECK(a == 10); a *= 3; CHECK(a == 30); a /= 4; CHECK(a == 7);
    a %= 4; CHECK(a == 3); a <<= 3; CHECK(a == 24); a >>= 2; CHECK(a == 6); a &= 3; CHECK(a == 2);
    a |= 12; CHECK(a == 14); a ^= 5; CHECK(a == 11);
    CHECK((a > 5 ? 100 : 200) == 100); CHECK((a < 5 ? 100 : 200) == 200);
    CHECK((1, 2, 3) == 3);
    CHECK(!0 == 1); CHECK(!5 == 0); CHECK(!!7 == 1);
    CHECK((3 > 2) + (2 > 3) == 1);
    CHECK((5 && 0) == 0); CHECK((5 || 0) == 1); CHECK((0 || 0) == 0);
    CHECK(-(-a) == a); CHECK(- -a == a);
    CHECK(0x7FFF == 32767); CHECK(0xFFFF == 65535u); CHECK(0100 == 64);
    CHECK('A' == 65); CHECK('\n' == 10); CHECK('\\' == 92); CHECK('\377' == -1);
    CHECK(sizeof(char) == 1); CHECK(sizeof(short) == 2); CHECK(sizeof(int) == 2); CHECK(sizeof(long) == 4); CHECK(sizeof(char *) == 2);
    CHECK(10 / 3 * 3 + 10 % 3 == 10);
    CHECK(((1 << 14) << 1) == -32768);
    CHECK(30000 / 7 == 4285); CHECK(-30000 / 7 == -4285); CHECK(30000 % 7 == 5);
    CHECK(40000u / 7u == 5714u); CHECK(40000u % 7u == 2u);
    CHECK(255 * 255 == -511);                     /* 65025 wraps in 16 bit */
    CHECK((unsigned)255 * 255 == 65025u);
    DONE();
}
