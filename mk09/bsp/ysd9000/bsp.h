/* SPDX-License-Identifier: MIT */
/*
 * bsp.h - board support: the YSD9000_poc machine (ysd-sim, and the Tang Nano 9K implementation)
 *
 * The I/O page (physical FFC80..) is the last page of a task's address space that is allowed to use it:
 *   FC80 UART (YSD8001): +0 TX, +2 RX, +4 STAT (bit 0 TX_READY, bit 1 RX_READY; writing 2 pops the RX FIFO)
 *   FC90 timer (YSD8002): +0 TCR, +2..+5 PERIOD     FCA0 storage (YSD8003, read only)     FF00 exit port
 */
#ifndef BSP_H
#define BSP_H

#include "types.h"

#define IO8(a)          (*(volatile u8 *)(a))

#define UART_TX         IO8(0xFC80)
#define UART_RX         IO8(0xFC82)
#define UART_STAT       IO8(0xFC84)
#define UART_TXRDY      0x01
#define UART_RXRDY      0x02

#define INTC_STAT       IO8(0xFCB2)             /* YSD8004: bit0 UART receive (level), bit1 storage; write 1 to clear */
#define INTC_MASK       IO8(0xFCB4)             /* 1 = masked (reset 0x04) */

#define TMR_TCR         IO8(0xFC90)
#define TMR_PERIOD_HI   IO8(0xFC92)             /* bits 23:16 */
#define TMR_PERIOD_TOP  IO8(0xFC93)             /* bits 31:24 */
#define TMR_PERIOD_LO   IO8(0xFC94)             /* bits 7:0   */
#define TMR_PERIOD_MID  IO8(0xFC95)             /* bits 15:8  */

#define SD_CMD          IO8(0xFCA0)
#define SD_ERRCODE      IO8(0xFCA1)             /* YSD8003A */
#define SD_STAT         IO8(0xFCA2)
#define SD_IRQCTRL      IO8(0xFCAC)             /* bit0 IRQ_EN: a pulse to the INTC (bit 1) when a command ends (done or error) */
#define SD_LBA(n)       IO8(0xFCA4 + (n))       /* n = 0..3 (low byte first) */
#define SD_BUFPTR_LO    IO8(0xFCA8)
#define SD_BUFPTR_HI    IO8(0xFCA9)
#define SD_DATA         IO8(0xFCAA)
#define SD_DATAW        (*(volatile u16 *)0xFCB6)   /* YSD8003A, SD_ID bit2: two buffer bytes in one 16 bit access, BUF_PTR += 2 */
#define SD_ID           IO8(0xFCAD)             /* YSD8003A: bit0 = block write, bit1 = card write protected (YSD8003: 0) */
#define SD_ERROR        0x02
#define SD_READY        0x04

#define EXIT_PORT       IO8(0xFF00)
#define RESET_PORT      IO8(0xFF06)             /* A5: reset the system */

/* kernel services of the board */
void bsp_timer_start(void);      /* start the 50 Hz tick */
u8   bsp_timer_fired(void);      /* 1 if the tick fired (and acknowledge it) */
void bsp_power_off(void);
void bsp_reboot(void);              /* YSD8F00 RESET: never returns */
void bsp_putc(char c);           /* polled console output (kernel panic) */

/* for the servers */
void bsp_now_fat(u16 *date, u16 *time);   /* the clock in the FAT format */
void bsp_set_fat(u16 date, u16 time);   /* set the clock (FAT format) */

#endif
