/* ============================================================
 * YSD9000_poc  tests/mixed/m_main.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* mixed-language test: C main calls an assembler routine, a routine compiled from Forth, and is called back by asm */
#include <stdio.h>

extern int asm_triple(int x);          /* tests/mixed/m_asm.s */
extern int forth_double(int x);        /* ASM: block inside tests/mixed/m_forth.fs */
extern int asm_calls_c(int x);

int c_square(int x) { return x * x; }

int main(void)
{
    int r1 = asm_triple(14);            /* 42 */
    int r2 = forth_double(21);          /* 42 */
    int r3 = asm_calls_c(7);            /* c_square(7) + 1 = 50 */
    printf("asm=%d forth=%d callback=%d\n", r1, r2, r3);
    return (r1 == 42 && r2 == 42 && r3 == 50) ? 0 : 1;
}
