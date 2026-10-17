/* ============================================================
 * YSD9000_poc  tests/periph/p8002.c
 * Version : 0.1.0
 * Date    : 2026-10-17
 * History :
 *   0.1.0  2026-10-17  Initial release.
 * ============================================================ */
/* YSD8002 timer against ref/ysd8800_ysd8002_v0_4.sv (register map, TCR state and strobe bits, enable = AND, level interrupt that needs
 * the ACK, CYCLE / SCORE with the latched upper halves, SW_RUNS). */
#include "pcheck.h"

static volatile int irq0_count;
static volatile int ack_mode;                                   /* 0: ACK and re-arm (0x23), 1: ACK with the timer disabled (0x20) */
void isr_irq0(void) __attribute__((interrupt));
void isr_irq0(void)
{
    irq0_count++;
    TMR_TCR = ack_mode ? 0x20 : 0x23;
}

int main(void)
{
    unsigned lo, hi, hi2, s;
    /* ---- reset (3.x): TCR reads TIMER_EN | IRQ_EN = 0x03; the upper byte of TCR is 0; PERIOD is the 100 Hz value */
    CHECK(U8(0xFC90) == 0x03);
    CHECK(U8(0xFC91) == 0x00);
    CHECK(((unsigned long)TMR_PERIOD_HI << 16 | TMR_PERIOD_LO) >= 1000UL);
    TMR_TCR = 0x00;                                             /* quiet while the registers are tested */
    /* ---- TCR: bits 0 and 1 are state, bits 2, 3, 5 are strobes (read 0), bit 4 reads SW_BUSY */
    TMR_TCR = 0x03;
    CHECK(U8(0xFC90) == 0x03);
    TMR_TCR = 0x01;
    CHECK(U8(0xFC90) == 0x01);
    TMR_TCR = 0x02;
    CHECK(U8(0xFC90) == 0x02);
    TMR_TCR = 0x00;
    CHECK(U8(0xFC90) == 0x00);
    /* ---- PERIOD: +2 = bits 23:16, +3 = 31:24, +4 = 7:0, +5 = 15:8; reads back; the 16 bit views are the halves */
    U8(0xFC92) = 0x33; U8(0xFC93) = 0x44; U8(0xFC94) = 0x11; U8(0xFC95) = 0x22;
    CHECK(TMR_PERIOD_LO == 0x2211 && TMR_PERIOD_HI == 0x4433);
    CHECK(U8(0xFC92) == 0x33 && U8(0xFC93) == 0x44 && U8(0xFC94) == 0x11 && U8(0xFC95) == 0x22);
    TMR_PERIOD_HI = 0x0000; TMR_PERIOD_LO = 0x0100;
    CHECK(TMR_PERIOD_LO == 0x0100 && TMR_PERIOD_HI == 0);
    /* ---- SW_RUNS: R/W 16 bit */
    TMR_SW_RUNS = 0xA55A;
    CHECK(TMR_SW_RUNS == 0xA55A);
    TMR_SW_RUNS = 0;
    /* ---- CYCLE: free running; reading CYCLE_LO latches CYCLE_HI (so the pair is consistent) */
    lo = TMR_CYCLE_LO;
    hi = TMR_CYCLE_HI;
    wait_clk(25000L);
    hi2 = TMR_CYCLE_HI;                                         /* no new read of CYCLE_LO: the latch has not moved */
    CHECK(hi2 == hi);
    CHECK(TMR_CYCLE_LO != lo);
    /* ---- the read-only registers ignore writes */
    TMR_SCORE_LO = 0x1234;
    TMR_SCORE_HI = 0x5678;
    CHECK(TMR_SCORE_LO == 0 && TMR_SCORE_HI == 0);              /* SCORE (reset 0) is read only */
    /* ---- stopwatch: SW_START (bit 2) sets SW_BUSY, SW_STOP (bit 3) stores SCORE = elapsed clocks; SW_STOP without SW_START does nothing */
    TMR_TCR = 0x08;                                             /* stop without start */
    CHECK(TMR_SCORE_LO == 0 && TMR_SCORE_HI == 0);
    TMR_TCR = 0x04;
    CHECK(U8(0xFC90) == 0x10);
    wait_clk(20000L);
    TMR_TCR = 0x08;
    CHECK(U8(0xFC90) == 0x00);
    s = TMR_SCORE_LO;
    CHECK(s >= 20000u || TMR_SCORE_HI != 0);                    /* at least the time we waited (the latched upper half follows the LO read) */
    CHECK(TMR_SCORE_HI == 0);
    /* ---- the interrupt: fires when TIMER_EN AND IRQ_EN, a level that stays until the ACK (bit 5), and the ACK re-arms */
    TMR_PERIOD_HI = 0; TMR_PERIOD_LO = 4000;                    /* a short period (in clocks) */
    irq0_count = 0;
    ack_mode = 0;
    TMR_TCR = 0x21;                                             /* TIMER_EN only: ACK/re-arm, no IRQ_EN -> never fires */
    __asm__ volatile ("ei");
    wait_clk(60000L);
    CHECK(irq0_count == 0);
    TMR_TCR = 0x22;                                             /* IRQ_EN only */
    wait_clk(60000L);
    CHECK(irq0_count == 0);
    TMR_TCR = 0x23;                                             /* both: the handler acks and re-arms, so it keeps coming */
    wait_clk(60000L);
    CHECK(irq0_count >= 3);
    ack_mode = 1;                                               /* the next ACK disables: exactly one more interrupt, then quiet */
    wait_clk(40000L);
    TMR_TCR = 0x00;
    __asm__ volatile ("di");
    irq0_count = 0;
    TMR_TCR = 0x23;
    ack_mode = 1;
    __asm__ volatile ("ei");
    wait_clk(60000L);
    CHECK(irq0_count == 1);                                     /* the ACK without IRQ_EN: no further interrupt */
    __asm__ volatile ("di");
    TMR_TCR = 0x00;
    finish("p8002");
    return 0;
}
