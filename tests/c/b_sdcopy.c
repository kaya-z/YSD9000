/* ============================================================
 * YSD9000_poc  tests/c/b_sdcopy.c
 * Version : 0.1.0
 * Date    : 2026-12-02
 * History :
 *   0.1.0  2026-12-02  Initial release.
 * ============================================================ */
/* The cost of copying a sector out of the YSD8003A buffer: clocks (the YSD8002 cycle counter) for 8 sectors read by bytes, and by words when SD_ID bit2 says there is a word
 * port.  Run: ysd-sim -sd 8003a -mem fpga/timing/tn9k.tim -S build/sd/pat8.img build/b_sdcopy.hex   (the RTL: build/fpga/soc_ps0 with the same program). */
#include <stdio.h>
#include "ysd9000.h"

static unsigned char buf[512];
static unsigned long now(void) { unsigned lo = TMR_CYCLE_LO; unsigned hi = TMR_CYCLE_HI; return ((unsigned long)hi << 16) | lo; }
static void rd(unsigned lba)
{
    unsigned char s;
    SD_LBA_LO = lba; SD_LBA_HI = 0; SD_CMD = 0; SD_CMD = 2;
    do { s = SD_STAT; } while (!(s & (SD_ERROR | SD_READY)));
}
int main(void)
{
    unsigned long t0, t1, t2, t3;
    unsigned i, k, *w;
    t0 = now();
    for (k = 0; k < 8; k++) { rd(k); }
    t1 = now();
    for (k = 0; k < 8; k++) { rd(k); SD_BUF_PTR = 0; for (i = 0; i < 512; i++) buf[i] = SD_DATA; }
    t2 = now();
    printf("b_sdcopy: 8 sectors: the transfers alone %lu clocks, with the byte loop %lu clocks (%lu a sector)\n", t1 - t0, t2 - t1, (t2 - t1) / 8);
    if (SD_ID & 4) {
        t2 = now();
        for (k = 0; k < 8; k++) { rd(k); SD_BUF_PTR = 0; w = (unsigned *)buf; for (i = 0; i < 256; i++) *w++ = SD_DATAW; }
        t3 = now();
        printf("b_sdcopy: with the word port %lu clocks (%lu a sector)\n", t3 - t2, (t3 - t2) / 8);
    }
    return 0;
}
