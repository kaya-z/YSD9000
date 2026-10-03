/* ============================================================
 * YSD9000_poc  lib/include/ysd9000.h
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* YSD9000_poc hardware access from C */
#ifndef _YSD9000_H
#define _YSD9000_H
#define UART_TX    (*(volatile unsigned char *)0xFC80)
#define UART_RX    (*(volatile unsigned char *)0xFC82)
#define UART_STAT  (*(volatile unsigned char *)0xFC84)
#define UART_BAUD  (*(volatile unsigned int *)0xFC86)
#define TMR_TCR    (*(volatile unsigned char *)0xFC90)
#define TMR_PERIOD_HI (*(volatile unsigned int *)0xFC92)
#define TMR_PERIOD_LO (*(volatile unsigned int *)0xFC94)
#define TMR_CYCLE_LO  (*(volatile unsigned int *)0xFC96)
#define TMR_CYCLE_HI  (*(volatile unsigned int *)0xFC98)
#define TMR_SW_RUNS   (*(volatile unsigned int *)0xFC9A)
#define TMR_SCORE_LO  (*(volatile unsigned int *)0xFC9C)
#define TMR_SCORE_HI  (*(volatile unsigned int *)0xFC9E)
#define IRQ_STAT   (*(volatile unsigned char *)0xFCB2)
#define IRQ_MASK   (*(volatile unsigned char *)0xFCB4)
#define SIM_EXIT   (*(volatile unsigned char *)0xFF00)
#define SIM_PUTC   (*(volatile unsigned char *)0xFF02)
/* TCR bits */
#define TCR_TIMER_EN 0x01
#define TCR_IRQ_EN   0x02
#define TCR_SW_START 0x04
#define TCR_SW_STOP  0x08
#define TCR_SW_BUSY  0x10
#define TCR_IRQ_ACK  0x20
/* CPU special registers via inline asm */
static inline unsigned int __cyclo(void)
{
    unsigned int v;
    __asm__ volatile ("mfsr %0, cyclo" : "=r"(v));
    return v;
}
#endif
