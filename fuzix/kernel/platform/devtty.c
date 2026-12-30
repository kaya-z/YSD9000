/* SPDX-License-Identifier: GPL-2.0-only */
/* ============================================================
 * YSD9000_poc  fuzix/kernel/platform/devtty.c
 * Version : 0.1.1
 * Date    : 2026-10-17
 * History :
 *   0.1.0  2026-10-09  Initial release (FUZIX port).
 *   0.1.1  2026-10-17  Receive ring (a paste at 115200 baud overflowed the FIFO on the board).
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

/* IRQ1: the UART receive FIFO is not empty.  Handling a character (tty_inproc and its echo) takes longer than a character
   takes to arrive at 115200 baud on this machine, so a paste would overflow the 16 character FIFO.  The characters are
   therefore moved into a ring at once, and the FIFO is looked at again after every character that is processed, while the
   transmitter is waited for (tty_putc, kputchar) and between the pieces of the long copies of the kernel (ysd_rx_service). */
#define RXQ		128			/* power of two */
static uint8_t rxq[RXQ];
static uint8_t rx_h, rx_t;

static void rx_fill(void)
{
	while ((UART_STAT & ST_RXRDY) && ((rx_h + 1) & (RXQ - 1)) != rx_t) {
		rxq[rx_h] = UART_RX;
		UART_STAT = ST_RXRDY;		/* W2C: pop */
		rx_h = (rx_h + 1) & (RXQ - 1);
	}
}

/* Output for the system console (kprintf etc) */
void kputchar(uint_fast8_t c)
{
	if (c == '\n') {
		while (!(UART_STAT & ST_TXRDY)) rx_fill();
		UART_TX = '\r';
	}
	while (!(UART_STAT & ST_TXRDY)) rx_fill();
	UART_TX = c;
}

ttyready_t tty_writeready(uint8_t minor)
{
	return (UART_STAT & ST_TXRDY) ? TTY_READY_NOW : TTY_READY_LATER;
}

/* Called with the transmitter ready, except for the echo of tty_inproc in the receiver interrupt (the kernel does not wait there) and a
   burst of output: wait for room, and keep emptying the receive FIFO meanwhile, or the characters that arrive are lost (and an echo
   that finds the FIFO full would be dropped). */
void tty_putc(uint8_t minor, unsigned char c)
{
	while (!(UART_STAT & ST_TXRDY)) rx_fill();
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

/* for the long loops of the kernel (copying the memory of a process): empty the receive FIFO into the ring */
void ysd_rx_service(void)
{
	rx_fill();
}

void ysd_irq1(void)
{
	INTC_STAT = 1;				/* clear the latch first (the level re-asserts it if bytes remain) */
	rx_fill();
	while (rx_h != rx_t) {
		uint8_t c = rxq[rx_t];
		rx_t = (rx_t + 1) & (RXQ - 1);
		tty_inproc(1, c);
		rx_fill();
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
