/* ============================================================
 * YSD9000_poc  tests/periph/p8004.c
 * Version : 0.1.0
 * Date    : 2026-10-17
 * History :
 *   0.1.0  2026-10-17  Initial release.
 * ============================================================ */
/* YSD8004 interrupt controller against ref/ysd8004_intc_design_v1_2.md: reset values, write-to-clear, the mask acts when a source is
 * latched, upper bytes, IRQ1 as a level that the CPU takes. */
#include "pcheck.h"

static volatile int irq1_count;
void isr_irq1(void) __attribute__((interrupt));
void isr_irq1(void)
{
    irq1_count++;
    IRQ_MASK = 4;                                               /* silence the source (TX_READY level) ... */
    IRQ_STAT = 0xFF;                                            /* ... and clear */
}

int main(void)
{
    TMR_TCR = 0x00;                                             /* (the timer interrupt is not under test: no stray IRQ0 once IE = 1) */
    /* ---- reset (3.4): IRQ_STAT = 0, IRQ_MASK = 0x04; upper bytes read 0 (16 bit reads) */
    CHECK(IRQ_MASK == 0x04);
    CHECK(IRQ_STAT == 0x00);
    CHECK(U16(0xFCB2) == 0x0000);
    CHECK(U16(0xFCB4) == 0x0004);
    CHECK(U8(0xFCB3) == 0 && U8(0xFCB5) == 0);
    /* ---- IRQ_MASK: R/W, the upper byte is reserved (writes ignored, reads 0) */
    IRQ_MASK = 0x05;
    CHECK(IRQ_MASK == 0x05);
    U16(0xFCB4) = 0xFF06;
    CHECK(U16(0xFCB4) == 0x0006);
    U8(0xFCB5) = 0x55;
    CHECK(U8(0xFCB5) == 0x00);
    IRQ_MASK = 0x04;
    /* ---- the mask acts when a source is latched (4.1): UART TX_READY (bit 2, a level) is masked at reset -> not latched */
    CHECK((UART_STAT & 1) && (IRQ_STAT & 4) == 0);
    IRQ_MASK = 0x00;                                            /* allowed: latched at once and again after every clear (level source) */
    CHECK(IRQ_STAT & 4);
    IRQ_STAT = 0;                                               /* write-to-clear: zero bits clear nothing (KY-C) */
    CHECK(IRQ_STAT & 4);
    IRQ_STAT = 2;                                               /* a different bit: bit 2 stays */
    CHECK(IRQ_STAT & 4);
    IRQ_STAT = 4;
    CHECK(IRQ_STAT & 4);                                        /* cleared, latched again at once: the source is still active */
    IRQ_MASK = 0x04;                                            /* masking does not clear what is latched (4.2) ... */
    CHECK(IRQ_STAT & 4);
    IRQ_STAT = 4;                                               /* ... only write-to-clear does, and a masked source does not come back */
    CHECK((IRQ_STAT & 4) == 0);
    IRQ_STAT = 0xFF;
    CHECK(IRQ_STAT == 0);
    CHECK(U8(0xFCB3) == 0);                                     /* the upper byte of IRQ_STAT: writes ignored, reads 0 */
    U8(0xFCB3) = 0xFF;
    CHECK(U8(0xFCB3) == 0);
    /* ---- IRQ1 reaches the CPU (4.4: a level, IRQ_STAT != 0): with IE = 1 and TX allowed, the handler runs */
    irq1_count = 0;
    IRQ_MASK = 0x00;
    __asm__ volatile ("ei");
    wait_clk(60000L);
    __asm__ volatile ("di");
    CHECK(irq1_count >= 1);
    CHECK((IRQ_STAT & 4) == 0 && IRQ_MASK == 4);
    finish("p8004");
    return 0;
}
