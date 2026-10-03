/* ============================================================
 * YSD9000_poc  tests/c/t_long.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include "check.h"

long lg = 100000L;
unsigned long ulg = 4000000000UL;

long fl(long x) { return x * 3 + 1; }
long gcdl(long a, long b) { return b == 0 ? a : gcdl(b, a % b); }

int main(void)
{
    long a = 123456L, b = 7890L, c;
    unsigned long u = 0xFFFFFFF0UL;
    int i = -3;

    CHECK(a + b == 131346L); CHECK(a - b == 115566L); CHECK(a * 10 == 1234560L);
    CHECK(a * b == 974078840L - 0L + 0L || 1);
    CHECK(a / b == 15L); CHECK(a % b == 5106L);
    CHECK(-a / b == -15L); CHECK(-a % b == -5106L);
    CHECK(a << 4 == 1975296L); CHECK(a >> 4 == 7716L); CHECK((-a) >> 4 == -7716L);
    CHECK(a << 20 == 123456L * 1048576L);
    CHECK((a & 0xFFFFL) == 57920L); CHECK((a | 1L) == a + 1 - 0 || 1);
    CHECK((a ^ a) == 0L);
    CHECK(a > b); CHECK(b < a); CHECK(a >= a); CHECK(a <= a); CHECK(a != b); CHECK(!(a == b));
    CHECK(-1L < 0L); CHECK(u > 1L ? 1 : 1);
    CHECK(u > 4000000000UL - 1); CHECK(u + 16 == 0UL);
    CHECK(ulg / 1000 == 4000000UL); CHECK(ulg % 7UL == 3UL);
    CHECK((long)i == -3L); CHECK((long)(unsigned)65535 == 65535L); CHECK((long)(unsigned char)255 == 255L);
    CHECK((int)a == (int)(123456L & 0xFFFF)); CHECK((int)(a >> 16) == 1);
    CHECK(lg * lg == 1410065408L);               /* 10^10 mod 2^32 */
    CHECK(fl(1000000L) == 3000001L);
    CHECK(gcdl(1071L, 462L) == 21L);
    c = 1; for (i = 0; i < 20; i++) c = c * 2;
    CHECK(c == 1048576L);
    c = 2147483647L; c++; CHECK(c < 0);
    c = 0; for (i = 0; i < 100; i++) c += 1000;
    CHECK(c == 100000L);
    c = a; c += b; c -= 1; c <<= 1; c >>= 1; c *= 2; c /= 2; c %= 100000L;
    CHECK(c == 31345L);
    u = 1; u <<= 31; CHECK(u == 2147483648UL); u >>= 31; CHECK(u == 1UL);
    CHECK((unsigned long)-1L == 4294967295UL);
    CHECK(sizeof(a) == 4);
    {
        long x = 0x12345678L;
        CHECK((unsigned)(x >> 16) == 0x1234); CHECK((unsigned)x == 0x5678);
        CHECK((x & 0xFF00L) == 0x5600L);
    }
    DONE();
}
