/* ============================================================
 * YSD9000_poc  tests/c/t_sd8003a_c.c
 * Version : 0.1.0
 * Date    : 2026-11-28
 * History :
 *   0.1.0  2026-11-28  Initial release.
 * ============================================================ */
/* YSD8003A: the card size comes from the CSD (CMD9) and a write beyond it is refused.  Run with a card of 2048 sectors (-S pat2048.img,
 * ysd-mkdisk -p 2048): SD_DISK = 2048 (the RTL: (C_SIZE + 1) * 1024, also when the reserved bits of CSD byte 7 are set: -csd 1),
 * a write to LBA 2047 works, to LBA 2048 and to 0x10000 ends in ERROR with SD_ERRCODE 2 (RANGE), a read is not checked by the controller. */
#include "check.h"
#include "ysd9000.h"

static int xfer(unsigned lba, int cmd)                       /* [WRITE_SETUP|READ_SETUP], EXEC, wait */
{
    unsigned char s;
    SD_LBA_LO = lba; SD_LBA_HI = 0;
    SD_CMD = (unsigned char)cmd;
    SD_CMD = 2;
    do { s = SD_STAT; } while (!(s & (SD_ERROR | SD_READY)));
    return s;
}

int main(void)
{
    unsigned i;
    if (!(SD_ID & 1)) DONE();                                  /* a YSD8003 (or the plain run of every test): nothing to do */
    if ((SD_DISK_LO | SD_DISK_HI) == 0) DONE();                /* no card */
    CHECK(SD_DISK_LO == 2048 && SD_DISK_HI == 0);
    SD_BUF_PTR = 0;
    for (i = 0; i < 512; i++) SD_DATA = (unsigned char)(i + 5);
    CHECK(xfer(2047, 1) == SD_READY);                          /* the last block */
    CHECK(SD_ERRCODE == 0);
    SD_BUF_PTR = 0;
    for (i = 0; i < 512; i++) SD_DATA = (unsigned char)(i + 9);
    CHECK(xfer(2048, 1) == SD_ERROR);                          /* the first block beyond the card */
    CHECK(SD_ERRCODE == 2);
    SD_BUF_PTR = 0;
    for (i = 0; i < 512; i++) SD_DATA = (unsigned char)(i + 9);
    SD_LBA_HI = 0;
    CHECK(xfer(0x8000, 1) == SD_ERROR);
    CHECK(SD_ERRCODE == 2);
    CHECK(xfer(2047, 0) == SD_READY);                          /* the card is still usable; the block written first is read back */
    SD_BUF_PTR = 0;
    for (i = 0; i < 512; i++) CHECK(SD_DATA == (unsigned char)(i + 5));
    DONE();
}
