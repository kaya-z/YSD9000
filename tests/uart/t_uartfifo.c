/* ============================================================
 * YSD9000_poc  tests/uart/t_uartfifo.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 * ============================================================ */
/* YSD8001 16-stage FIFO test (ref/ysd8001_uart_design_v1_4_1.md section 15), polling, bare metal.
 * Input fed by the testbench: "ABCDEFGHIJKLMNOPQRST" (20 characters, one per 4170 clocks).  The verdict goes to the
 * simulator debug port (stderr), the UART TX stream (stdout) is checked from outside: with the TX FIFO, 40 back-to-back
 * writes give 17 characters (one in the serializer + 16 queued), the rest is dropped.  Needs -R delay 0, default FIFOs. */
#include "ysd9000.h"

static int fails;
static void dbg(const char *s) { while (*s) SIM_PUTC = (unsigned char)*s++; }
static void dbgn(int n) { char b[8]; int i = 0; if (n == 0) b[i++] = '0'; while (n > 0) { b[i++] = (char)('0' + n % 10); n /= 10; } while (i) SIM_PUTC = (unsigned char)b[--i]; }
#define CHECK(c) do { if (!(c)) { fails++; dbg("FAIL line "); dbgn(__LINE__); dbg("\n"); } } while (0)

static void wait_clk(long n)
{
    while (n > 0) { unsigned t0 = __cyclo(); while ((unsigned)(__cyclo() - t0) < 40000u) ; n -= 40000L; }
}

int main(void)
{
    int i;
    unsigned char c, last;
    /* ---- TX: the FIFO accepts writes without waiting for TX_READY; TX_READY = "not full" */
    CHECK(UART_STAT & 1);
    for (i = 0; i < 40; i++) UART_TX = (unsigned char)('a' + (i % 26));
    CHECK(!(UART_STAT & 1));                                    /* full: TX_READY = 0 */
    /* ---- RX: 20 characters arrive while we are busy; the FIFO keeps the first 16, the rest is dropped */
    wait_clk(160000L);                                          /* ~38 character times: all 20 have arrived */
    CHECK(UART_STAT & 2);                                       /* RX_READY = the FIFO is not empty */
    CHECK(UART_RX == 'A' && UART_RX == 'A');                    /* reading RX has no side effect */
    CHECK(IRQ_STAT & 1);                                        /* the RX interrupt is a LEVEL while the FIFO is not empty */
    IRQ_STAT = 1;                                               /* W2C of the INTC latch (step S6 of the OS ISR)... */
    CHECK(IRQ_STAT & 1);                                        /* ... is set again at once because the FIFO still holds data */
    for (i = 0; i < 16; i++) {
        CHECK(UART_STAT & 2);
        c = UART_RX;
        CHECK(c == (unsigned char)('A' + i));                   /* the order of arrival */
        UART_STAT = 2;                                          /* W2C of RX_READY = POP the head */
    }
    CHECK(!(UART_STAT & 2));                                    /* empty */
    UART_STAT = 2;                                              /* W2C on an empty FIFO: nothing happens */
    CHECK(!(UART_STAT & 2));
    last = UART_RX;
    CHECK(last == 'P');                                         /* empty: the last value stored (a dropped byte does not count) */
    IRQ_STAT = 1;
    CHECK(!(IRQ_STAT & 1));                                     /* nothing left: the INTC bit stays clear */
    /* ---- TX again: everything has drained by now, TX_READY is back */
    wait_clk(100000L);
    CHECK(UART_STAT & 1);
    UART_TX = 'Z';
    wait_clk(10000L);
    if (fails) { dbg("t_uartfifo: FAILURES "); dbgn(fails); dbg("\n"); SIM_EXIT = 1; }
    else dbg("t_uartfifo: PASS\n");
    SIM_EXIT = (unsigned char)(fails != 0);
    return 0;
}
