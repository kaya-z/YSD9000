/* ============================================================
 * YSD9000_poc  lib/plat_bare.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-04  __lesscore (no-op).
 * ============================================================ */
/* console and exit for bare-metal programs: YSD8001 UART polled, simulator exit port */
#include <stdlib.h>
#include "ysd9000.h"

int putchar(int c)
{
    while (!(UART_STAT & 1)) ;
    UART_TX = c;
    return c;
}
int getchar(void)
{
    int c;
    while (!(UART_STAT & 2)) ;
    c = UART_RX;
    UART_STAT = 2;                  /* write-1-to-clear RX_READY */
    return c;
}
void exit(int code)
{
    SIM_EXIT = code;
    for (;;) ;
}
void abort(void) { exit(134); }

/* heap for bare-metal programs: the region between .bss and the stack guard */
extern char __bss_end;
extern char __heap_limit;
static char *heap_brk;
int __lesscore(char *end, unsigned int n) { return 0; }      /* the bare-metal heap is a fixed region: nothing to give back */
char *__morecore(unsigned int *n)
{
    unsigned int avail;
    char *r;
    if (!heap_brk) heap_brk = (char *)(((unsigned int)&__bss_end + 1) & ~1);
    avail = (unsigned int)&__heap_limit - (unsigned int)heap_brk;
    if (avail < 16) { *n = 0; return 0; }
    if (*n > avail) *n = avail;
    r = heap_brk;
    heap_brk += *n;
    return r;
}
