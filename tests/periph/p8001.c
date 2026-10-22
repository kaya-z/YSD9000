/* ============================================================
 * YSD9000_poc  tests/periph/p8001.c
 * Version : 0.1.0
 * Date    : 2026-10-17
 * History :
 *   0.1.0  2026-10-17  Initial release.
 *   0.1.0  2026-10-22  The TX FIFO is filled until TX_READY reads 0: "full" no longer depends on the speed of the CPU (the fixed 40 writes did).
 * ============================================================ */
/* YSD8001 UART against ref/ysd8001_uart_design_v1_4_1.md (register map, reset state, FIFOs section 15, interrupt levels with the YSD8004).
 * Input from the testbench: 20 characters "ABCDEFGHIJKLMNOPQRST", the first one later than the start of this program. */
#include "pcheck.h"

int main(void)
{
    int i;
    unsigned char c;
    unsigned v;
    /* ---- reset state (3.6): STAT = 0x0001 (also as a 16 bit read: the upper byte is 0), RX = 0, TX reads 0, reserved bytes read 0 */
    CHECK(U16(0xFC84) == 0x0001);
    CHECK(U8(0xFC82) == 0x00);
    CHECK(U16(0xFC82) == 0x0000);
    CHECK(U8(0xFC80) == 0x00);
    CHECK(U8(0xFC81) == 0 && U8(0xFC83) == 0 && U8(0xFC85) == 0);
    /* ---- UART_BAUD (3.4): 16 bit, read/write; one bit time = BAUD+1 clocks */
    v = UART_BAUD;
    CHECK(v >= 7 && v < 5000);
    UART_BAUD = v;                                              /* writing the same value back changes nothing */
    CHECK(UART_BAUD == v);
    /* ---- the interrupt side at reset (5.8, YSD8004): TX_READY is 1 but IRQ_MASK bit2 = 1 (reset 0x04), so bit2 is not latched */
    CHECK(IRQ_MASK == 0x04);
    CHECK((IRQ_STAT & 4) == 0);
    /* ---- TX (4.1, 15.4.3): writes go into a 16 stage FIFO, TX_READY = "not full", a write to a full FIFO is dropped */
    CHECK(UART_STAT & 1);
    UART_STAT = 1;                                              /* a write to TX_READY (bit 0) is ignored */
    CHECK(UART_STAT & 1);
    for (i = 0; i < 100 && ((v = UART_STAT) & 1); i++) UART_TX = (unsigned char)('a' + (i % 26));
    CHECK(i >= 16 && i < 100);                                  /* about 16 writes fill it */
    CHECK(!(v & 1));                                            /* full (the value that ended the loop) */
    CHECK((v & 0xFC) == 0);                                     /* the reserved bits read 0 */
    IRQ_MASK = 0;                                               /* TX interrupt (TDRE, level) allowed: it follows TX_READY */
    /* ---- RX (4.2, 15.4.2): 20 characters arrive while the CPU is busy; the first 16 are kept, the rest is dropped */
    wait_clk(200000L);
    CHECK(UART_STAT & 2);
    CHECK(UART_STAT & 1);                                       /* the TX FIFO has drained by now */
    CHECK(IRQ_STAT & 1);                                        /* RX interrupt: a level while the FIFO is not empty */
    CHECK(IRQ_STAT & 4);                                        /* TX interrupt: latched while TX_READY = 1 and not masked */
    IRQ_MASK = 4;
    IRQ_STAT = 4;                                               /* masked: the level is not latched again */
    CHECK((IRQ_STAT & 4) == 0);
    CHECK(U8(0xFC82) == 'A' && U8(0xFC82) == 'A');              /* reading RX has no side effect */
    CHECK(U16(0xFC82) == 'A');                                  /* 16 bit read: the upper byte is 0 */
    IRQ_STAT = 1;
    CHECK(IRQ_STAT & 1);                                        /* ... and the level is back at once ("OR after clear") */
    UART_STAT = 0;                                              /* writing 0 pops nothing */
    CHECK(U8(0xFC82) == 'A');
    for (i = 0; i < 16; i++) {
        CHECK(UART_STAT & 2);
        c = UART_RX;
        CHECK(c == (unsigned char)('A' + i));
        UART_STAT = 2;                                          /* W2C of RX_READY = pop */
    }
    CHECK(!(UART_STAT & 2));
    UART_STAT = 2;                                              /* pop of an empty FIFO: nothing */
    CHECK(!(UART_STAT & 2));
    CHECK(UART_RX == 'P');                                      /* empty: the last value that was stored (the dropped ones do not count) */
    IRQ_STAT = 1;
    CHECK(!(IRQ_STAT & 1));
    /* ---- the interrupt line itself: IRQ1 follows IRQ_STAT != 0 (the CPU takes it when IE = 1: the handler masks and clears) */
    finish("p8001");
    return 0;
}
