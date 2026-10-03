/* ============================================================
 * YSD9000_poc  tests/c/t_asm.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include "check.h"

static inline unsigned int swab16(unsigned int x)
{
    unsigned int r;
    __asm__ volatile ("mov %0, %1\n\tswab %0" : "=r"(r) : "r"(x));
    return r;
}
static inline int add_asm(int a, int b)
{
    int r = a;
    __asm__ ("add %0, %1" : "+r"(r) : "r"(b));
    return r;
}
int gcount;

int main(void)
{
    int x;
    CHECK(swab16(0x1234) == 0x3412);
    CHECK(add_asm(40, 2) == 42);
    gcount = 5;
    __asm__ volatile ("mov r0, #7\n\tmov [_gcount], r0" ::: "r0");
    CHECK(gcount == 7);
    __asm__ volatile ("mfsr %0, cpuid" : "=r"(x));
    CHECK(x == 0x9001);
    asm("nop");
    DONE();
}
