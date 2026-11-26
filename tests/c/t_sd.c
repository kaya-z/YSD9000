/* ============================================================
 * YSD9000_poc  tests/c/t_sd.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* YSD8003 storage controller test (polling).  Without an SD card (no -S): initialisation ends in ERROR.
 * With the 8-sector pattern disk (ysd-mkdisk -p 8, byte i of sector n = (7n+i)&255): reads, BUF_PTR, BUSY latch,
 * wait-state on the pended first EXEC, errors, INTC bit1 pulse, WRITE_SETUP behaves as a read (design doc D-1). */
#include "check.h"
#include "ysd9000.h"

static int sd_exec_wait(unsigned lo, unsigned hi, int cmd)
{
    unsigned char s;
    SD_LBA_LO = lo; SD_LBA_HI = hi;
    SD_CMD = (unsigned char)cmd;
    SD_CMD = 2;
    do { s = SD_STAT; } while (!(s & (SD_ERROR | SD_READY)));
    return s;
}
static int check_sector(unsigned n)
{
    unsigned i; int bad = 0;
    for (i = 0; i < 512; i++) if (SD_DATA != (unsigned char)(7 * n + i)) bad++;
    return bad;
}

int main(void)
{
    unsigned t0, dt;
    int s, i;
    if ((SD_DISK_LO | SD_DISK_HI) == 0) {                       /* ---- no card */
        t0 = __cyclo();
        SD_LBA_LO = 0; SD_LBA_HI = 0; SD_CMD = 0; SD_CMD = 2;
        s = SD_STAT;                                            /* pended EXEC: wait-state until the init error */
        dt = __cyclo() - t0;
        CHECK(s == SD_ERROR);
        CHECK(dt > 3000 && dt < 6000);                          /* estimate: init failure at 4100 clocks */
        s = sd_exec_wait(0, 0, 0);                              /* direct EXEC after the failed init: still ERROR */
        CHECK(s == SD_ERROR);
        DONE();
    }
    CHECK(SD_DISK_LO == 8 && SD_DISK_HI == 0);
    /* the very first EXEC lands while the card is still initialising: pended, STAT read stalls (case D) and
     * returns READY directly (design doc D-10: the BUSY latch is gone) */
    t0 = __cyclo();
    SD_LBA_LO = 2; SD_LBA_HI = 0; SD_CMD = 0; SD_CMD = 2;
    s = SD_STAT;
    dt = __cyclo() - t0;
    CHECK(s == SD_READY);
    CHECK(dt > 14000 && dt < 16000);                            /* 7096 (init, with CMD58) + 8404 (block read) estimate */
    CHECK(SD_BUF_PTR == 0);
    CHECK(check_sector(2) == 0);
    CHECK(SD_BUF_PTR == 0);                                     /* 512 reads wrap to 0 */
    /* direct EXEC: no wait-state (U-13); first read BUSY, then 0 while in flight, then READY */
    SD_LBA_LO = 5; SD_CMD = 0; SD_CMD = 2;
    CHECK(SD_STAT == 1);
    s = 0; i = 0;
    while (!((s = SD_STAT) & (SD_ERROR | SD_READY))) { CHECK(s == 0); i++; }
    CHECK(s == SD_READY);
    CHECK(i > 100);
    CHECK(check_sector(5) == 0);
    /* BUF_PTR is writable; DATA auto-increments */
    SD_BUF_PTR = 100;
    CHECK(SD_DATA == (unsigned char)(7 * 5 + 100));
    CHECK(SD_BUF_PTR == 101);
    /* every sector reads back */
    for (i = 0; i < 8; i++) { CHECK(sd_exec_wait((unsigned)i, 0, 0) == SD_READY); CHECK(check_sector((unsigned)i) == 0); }
    /* beyond the end of the card and a huge LBA: ERROR; the next valid read works */
    CHECK(sd_exec_wait(8, 0, 0) == SD_ERROR);
    CHECK(sd_exec_wait(0, 1, 0) == SD_ERROR);
    CHECK(sd_exec_wait(3, 0, 0) == SD_READY);
    CHECK(check_sector(3) == 0);
    /* completion pulse reaches INTC IRQ_STAT bit1 when IRQ_EN=1 (and only then) */
    IRQ_STAT = 0xFF;
    CHECK((IRQ_STAT & 2) == 0);
    sd_exec_wait(1, 0, 0);
    CHECK((IRQ_STAT & 2) == 0);
    SD_IRQ_CTRL = 1;
    SD_LBA_LO = 6; SD_CMD = 0; SD_CMD = 2;
    for (i = 0; i < 20000 && !(IRQ_STAT & 2); i++) ;
    CHECK(IRQ_STAT & 2);
    IRQ_STAT = 2;
    CHECK((IRQ_STAT & 2) == 0);
    s = 0; while (!((s = SD_STAT) & (SD_ERROR | SD_READY))) ;
    CHECK(check_sector(6) == 0);
    SD_IRQ_CTRL = 0;
    /* WRITE_SETUP + EXEC performs a READ in the RTL (design doc D-1): the buffer is overwritten with the sector */
    SD_BUF_PTR = 0; SD_DATA = 0xEE;
    CHECK(sd_exec_wait(4, 0, 1) == SD_READY);
    CHECK(check_sector(4) == 0);
    DONE();
}
