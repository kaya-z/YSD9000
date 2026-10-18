/* ============================================================
 * YSD9000_poc  tests/periph/p8f00.c
 * Version : 0.1.0
 * Date    : 2026-10-18
 * History :
 *   0.1.0  2026-10-18  Initial release.
 * ============================================================ */
/* YSD8F00 RESET (FFF06): writing A5 resets the system -- the CPU (PC, PSW, MMU off), the cycle counter and the peripherals -- when the UART
 * has sent what it holds; RAM stays.  Another value does nothing.  The test runs twice: the first time it changes things that the reset
 * must undo and asks for the reset, the second time (a marker in RAM says so) it looks at the reset values. */
#include "pcheck.h"

#define MARK ((volatile unsigned int *)0xB000)           /* boot RAM (logical 8000-BFFF with the MMU off) survives the reset; the bare-metal crt0 clears only its own bss */
#define MAGIC 0xA55A

static volatile int tick;
void isr_irq0(void) __attribute__((interrupt));
void isr_irq0(void) { tick++; TMR_TCR = 0x23; }

int main(void)
{
    if (*MARK != MAGIC) {
        /* ---- first run: the values that the reset must undo */
        *MARK = MAGIC;
        CHECK(__cyclo() < 60000u);                                   /* (the counter runs from the power-on) */
        SIM_RESET = 0x5A;                                            /* any other value than A5: nothing happens */
        wait_clk(100000L);
        CHECK(*MARK == MAGIC);
        UART_BAUD = 1000;                                            /* a baud rate that is not the reset value */
        IRQ_MASK = 0x00;
        TMR_PERIOD_HI = 0x0001; TMR_PERIOD_LO = 0x0000;              /* a long timer period */
        TMR_TCR = 0x00;                                              /* the timer is disabled */
        U8(0xB004) = 0x77;                                           /* RAM keeps this */
        dbg("p8f00: reset ...\n");
        wait_clk(40000L);                                            /* the characters go out (the reset waits for the UART anyway) */
        SIM_RESET = 0xA5;
        for (;;) ;                                                   /* (the reset comes when the UART is idle) */
    }
    /* ---- second run: after the reset */
    *MARK = 0;
    CHECK(U8(0xB004) == 0x77);                                       /* RAM was not reset */
    CHECK(__cyclo() < 60000u);                                       /* the cycle counter started again */
    CHECK(UART_BAUD == 416 || UART_BAUD == 59 || UART_BAUD == 34);   /* the reset value of the build under test (4 MHz: 416; the Verilator SoC: 59) */
    CHECK(IRQ_MASK == 0x04);
    CHECK(TMR_TCR == 0x03);                                          /* TIMER_EN, IRQ_EN again */
    CHECK(TMR_PERIOD_HI == 0x0000 && TMR_PERIOD_LO != 0x0000);
    CHECK((UART_STAT & 1) != 0);
    finish("p8f00");
    return 0;
}
