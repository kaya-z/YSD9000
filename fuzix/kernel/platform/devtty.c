/* ============================================================
 * YSD9000_poc  fuzix/kernel/platform/devtty.c
 * Version : 0.1.0
 * Date    : 2026-10-09
 * History :
 *   0.1.0  2026-10-09  Initial release (FUZIX port).
 * ============================================================ */
/* Console on the YSD8001 UART (16-stage RX/TX FIFOs).  Receive is interrupt driven (IRQ1, INTC bit 0, level while the
   FIFO is not empty); transmit has no interrupt: a writer that finds the TX FIFO full sleeps and the 100 Hz tick wakes
   it when there is room again. */
#include <kernel.h>
#include <kdata.h>
#include <printf.h>
#include <stdbool.h>
#include <devtty.h>
#include <device.h>
#include <tty.h>
#include "ysd.h"

#define UART_TX		(*(volatile uint8_t *)0xFC80)
#define UART_RX		(*(volatile uint8_t *)0xFC82)
#define UART_STAT	(*(volatile uint8_t *)0xFC84)
#define INTC_STAT	(*(volatile uint8_t *)0xFCB2)
#define TIMER_TCR	(*(volatile uint8_t *)0xFC90)
#define ST_TXRDY	1
#define ST_RXRDY	2

static uint8_t tbuf1[TTYSIZ];
static uint8_t sleeping;

tcflag_t termios_mask[NUM_DEV_TTY + 1] = {
	0,
	_CSYS
};

struct s_queue ttyinq[NUM_DEV_TTY + 1] = {	/* ttyinq[0] is never used */
	{NULL, NULL, NULL, 0, 0, 0},
	{tbuf1, tbuf1, tbuf1, TTYSIZ, 0, TTYSIZ / 2},
};

/* Output for the system console (kprintf etc) */
void kputchar(uint_fast8_t c)
{
	if (c == '\n') {
		while (!(UART_STAT & ST_TXRDY));
		UART_TX = '\r';
	}
	while (!(UART_STAT & ST_TXRDY));
	UART_TX = c;
}

ttyready_t tty_writeready(uint8_t minor)
{
	return (UART_STAT & ST_TXRDY) ? TTY_READY_NOW : TTY_READY_LATER;
}

void tty_putc(uint8_t minor, unsigned char c)
{
	UART_TX = c;
}

void tty_setup(uint_fast8_t minor, uint_fast8_t flags)
{
}

int tty_carrier(uint8_t minor)
{
	return 1;
}

void tty_sleeping(uint8_t minor)
{
	sleeping = 1;
}

void tty_data_consumed(uint8_t minor)
{
}

/* IRQ1: the UART receive FIFO is not empty */
void ysd_irq1(void)
{
	INTC_STAT = 1;				/* clear the latch first (the level re-asserts it if bytes remain) */
	while (UART_STAT & ST_RXRDY) {
		uint8_t c = UART_RX;
		UART_STAT = ST_RXRDY;		/* W2C: pop */
		tty_inproc(1, c);
	}
}

void ysd_timer_ack(void)
{
	TIMER_TCR = 0x23;			/* acknowledge and re-arm */
}

/* called from the 100 Hz tick: a sleeping writer gets going when the TX FIFO has room */
void ysd_tty_tick(void)
{
	if (sleeping && (UART_STAT & ST_TXRDY)) {
		sleeping = 0;
		tty_outproc(1);
	}
}
