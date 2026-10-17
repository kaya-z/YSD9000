/* ============================================================
 * YSD9000_poc  tests/periph/pcheck.h
 * Version : 0.1.0
 * Date    : 2026-10-17
 * History :
 *   0.1.0  2026-10-17  Initial release.
 * ============================================================ */
/* Peripheral conformance tests (docs/PERIPHERALS.md section "Conformance"): the same programs run on ysd-sim and on the RTL (Verilator SoC).
 * The verdict goes through the debug port (YSD8F00 FF02: stderr in the simulator, the UART in the SoC) and the exit code. */
#ifndef PCHECK_H
#define PCHECK_H
#include "ysd9000.h"
static int fails;
static void dbgc(char c) { while (!(UART_STAT & 1)) ; SIM_PUTC = (unsigned char)c; }   /* (the SoC sends it through the UART FIFO, which drops when full) */
static void dbg(const char *s) { while (*s) dbgc(*s++); }
static void dbgn(unsigned n) { char b[8]; int i = 0; if (n == 0) b[i++] = '0'; while (n > 0) { b[i++] = (char)('0' + n % 10); n /= 10; } while (i) dbgc(b[--i]); }
#define CHECK(c) do { if (!(c)) { fails++; dbg("FAIL line "); dbgn(__LINE__); dbg(": " #c "\n"); } } while (0)
static void wait_clk(long n)
{
    while (n > 0) { unsigned t0 = __cyclo(); while ((unsigned)(__cyclo() - t0) < 20000u) ; n -= 20000L; }
}
static void finish(const char *name)
{
    dbg(name);
    if (fails) { dbg(": FAILURES "); dbgn((unsigned)fails); dbg("\n"); }
    else dbg(": PASS\n");
    wait_clk(200000L);                  /* (let the debug characters out of the UART) */
    SIM_EXIT = (unsigned char)(fails != 0);
    for (;;) ;
}
#define U16(a) (*(volatile unsigned int *)(a))
#define U8(a)  (*(volatile unsigned char *)(a))
#endif
