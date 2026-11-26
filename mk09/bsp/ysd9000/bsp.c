/* SPDX-License-Identifier: MIT */
/* bsp.c - YSD9000_poc: timer, power control, console output for the kernel */
#include "bsp.h"

/* the timer's reset value is 100 Hz; the tick of MK09 is 50 Hz */
void bsp_timer_start(void)
{
    u32 p = (u32)TMR_PERIOD_LO | ((u32)TMR_PERIOD_MID << 8) | ((u32)TMR_PERIOD_HI << 16) | ((u32)TMR_PERIOD_TOP << 24);
    p <<= 1;
    TMR_PERIOD_LO = (u8)p;
    TMR_PERIOD_MID = (u8)(p >> 8);
    TMR_PERIOD_HI = (u8)(p >> 16);
    TMR_PERIOD_TOP = (u8)(p >> 24);
    TMR_TCR = 0x23;                 /* enable, interrupt enable, acknowledge and arm */
    INTC_MASK = 0x04;               /* IRQ1 carries the UART receiver (bit 0) and the end of a storage command (bit 1, the disk server); the TX level (bit 2) stays masked */
}

/* IRQ0: the timer.  Acknowledge it (and arm it again) */
u8 bsp_timer_fired(void)
{
    TMR_TCR = 0x23;
    return 1;
}

void bsp_power_off(void)
{
    static const char msg[] = "\r\nMK09: system halted\r\n";
    const char *p;
    for (p = msg; *p; p++)
        bsp_putc(*p);                   /* (the console is polled here: the TTY server is stopped) */
    EXIT_PORT = 0;
    for (;;)
        ;
}

void bsp_reboot(void)
{
    RESET_PORT = 0xA5;              /* the system resets itself when the UART has sent what it holds */
    for (;;)
        ;
}

void bsp_putc(char c)
{
    while (!(UART_STAT & UART_TXRDY))
        ;
    UART_TX = (u8)c;
}
