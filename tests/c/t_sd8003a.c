/* ============================================================
 * YSD9000_poc  tests/c/t_sd8003a.c
 * Version : 0.1.0
 * Date    : 2026-10-17
 * History :
 *   0.1.0  2026-10-17  Initial release.
 * ============================================================ */
/* YSD8003A storage controller test (ysd-sim -sd 8003a -S pat8.img): block write.  The 8-sector pattern disk is
 * byte i of sector n = (7n+i)&255.  Run twice: normally, and with -sdro (then only the write protect part runs).  Run with
 * -sd 8003 (no argument needed to tell): SD_ID reads 0 and the test only checks that. */
#include "check.h"
#include "ysd9000.h"

static int wait_done(void)
{
    unsigned char s;
    do { s = SD_STAT; } while (!(s & (SD_ERROR | SD_READY)));
    return s;
}
static int xfer(unsigned lba, int cmd)                       /* [WRITE_SETUP|READ_SETUP], EXEC, wait */
{
    SD_LBA_LO = lba; SD_LBA_HI = 0;
    SD_CMD = (unsigned char)cmd;
    SD_CMD = 2;
    return wait_done();
}
static void fill(unsigned char seed)                         /* buffer byte i = seed + 3i */
{
    unsigned i;
    SD_BUF_PTR = 0;
    for (i = 0; i < 512; i++) SD_DATA = (unsigned char)(seed + 3 * i);
}
static int check_buf(unsigned char seed)
{
    unsigned i; int bad = 0;
    SD_BUF_PTR = 0;
    for (i = 0; i < 512; i++) if (SD_DATA != (unsigned char)(seed + 3 * i)) bad++;
    return bad;
}
static int check_sector(unsigned n)
{
    unsigned i; int bad = 0;
    SD_BUF_PTR = 0;
    for (i = 0; i < 512; i++) if (SD_DATA != (unsigned char)(7 * n + i)) bad++;
    return bad;
}

int main(void)
{
    unsigned t0, dt, i;
    int s;
    if ((SD_DISK_LO | SD_DISK_HI) == 0) DONE();                /* no card (the plain run of every test): nothing to do */
    CHECK(xfer(0, 0) == SD_READY);                             /* (the first EXEC waits for the card's initialisation) */
    if (!(SD_ID & 1)) {                                        /* a YSD8003: no write, no SD_ERRCODE */
        CHECK(SD_ID == 0);
        CHECK(xfer(1, 0) == SD_READY);
        CHECK(SD_ERRCODE == 0);
        DONE();
    }
    if (SD_ID & 2) {                                           /* ---- write protected card */
        fill(0x40);
        t0 = __cyclo();
        s = xfer(3, 1);
        dt = __cyclo() - t0;
        CHECK(s == SD_ERROR);
        CHECK(SD_ERRCODE == 8);
        CHECK(dt < 1000);                                      /* rejected without a transfer */
        CHECK(xfer(3, 0) == SD_READY);                         /* reads still work and see the old data */
        CHECK(SD_ERRCODE == 0);
        CHECK(check_sector(3) == 0);
        DONE();
    }
    CHECK(SD_ERRCODE == 0);
    /* a block write: WRITE_SETUP + EXEC; BUSY on the first STAT read, 0 while programming, READY at the end */
    fill(0x11);
    SD_LBA_LO = 3; SD_LBA_HI = 0; SD_CMD = 1; SD_CMD = 2;
    CHECK(SD_STAT == 1);
    s = 0; i = 0;
    t0 = __cyclo();
    while (!((s = SD_STAT) & (SD_ERROR | SD_READY))) { CHECK(s == 0); i++; }
    dt = __cyclo() - t0;
    CHECK(s == SD_READY);
    CHECK(SD_ERRCODE == 0);
    CHECK(i > 200);
    CHECK(dt > 10000 && dt < 30000);                           /* estimate: 8400 (transfer) + 12000 (programming) */
    CHECK(SD_BUF_PTR == 0);
    CHECK(check_buf(0x11) == 0);                               /* the buffer still holds the data written */
    /* read it back; the neighbours are untouched */
    CHECK(xfer(3, 0) == SD_READY); CHECK(check_buf(0x11) == 0);
    CHECK(xfer(2, 0) == SD_READY); CHECK(check_sector(2) == 0);
    CHECK(xfer(4, 0) == SD_READY); CHECK(check_sector(4) == 0);
    /* WRITE_SETUP is used up by one EXEC: the next EXEC without a setup is a read (the buffer gets the sector) */
    fill(0x77);
    CHECK(xfer(5, 1) == SD_READY);
    SD_LBA_LO = 5; SD_CMD = 2;                                 /* no setup: a read of sector 5 (the data just written) */
    CHECK(wait_done() == SD_READY);
    CHECK(check_buf(0x77) == 0);
    fill(0x55);                                                /* a read does not write: sector 5 keeps 0x77 */
    SD_LBA_LO = 5; SD_CMD = 2;
    CHECK(wait_done() == SD_READY);
    CHECK(check_buf(0x77) == 0);
    /* READ_SETUP cancels WRITE_SETUP */
    fill(0x99);
    SD_LBA_LO = 1; SD_CMD = 1; SD_CMD = 0; SD_CMD = 2;
    CHECK(wait_done() == SD_READY);
    CHECK(check_sector(1) == 0);                               /* sector 1 was read, not written */
    /* errors: beyond the end of the card (code 2); SD_ERRCODE clears with the next EXEC */
    fill(0x22);
    CHECK(xfer(8, 1) == SD_ERROR);
    CHECK(SD_ERRCODE == 2);
    CHECK(xfer(0, 0) == SD_READY && SD_ERRCODE == 0);
    CHECK(check_sector(0) == 0);
    /* writes to the buffer during a transfer are ignored */
    fill(0x33);
    SD_LBA_LO = 7; SD_LBA_HI = 0; SD_CMD = 1; SD_CMD = 2;
    SD_DATA = 0xEE; SD_DATA = 0xEE;                            /* (BUF_PTR and the buffer stay as they are) */
    CHECK(wait_done() == SD_READY);
    CHECK(SD_BUF_PTR == 0);
    CHECK(xfer(7, 0) == SD_READY); CHECK(check_buf(0x33) == 0);
    /* completion pulse: IRQ_EN raises INTC bit1 at the end of a write */
    IRQ_STAT = 0xFF;
    SD_IRQ_CTRL = 1;
    fill(0x44);
    SD_LBA_LO = 6; SD_CMD = 1; SD_CMD = 2;
    for (i = 0; i < 30000 && !(IRQ_STAT & 2); i++) ;
    CHECK(IRQ_STAT & 2);
    IRQ_STAT = 2;
    wait_done();
    SD_IRQ_CTRL = 0;
    CHECK(xfer(6, 0) == SD_READY); CHECK(check_buf(0x44) == 0);
    DONE();
}
