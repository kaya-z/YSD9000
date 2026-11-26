/* ============================================================
 * YSD9000_poc  tests/c/t_sd8003a_p.c
 * Version : 0.1.0
 * Date    : 2026-11-26
 * History :
 *   0.1.0  2026-11-26  Initial release.
 * ============================================================ */
/* YSD8003A: WRITE_SETUP is taken by the EXEC when the EXEC is accepted (ysd-sim -sd 8003a -S pat8.img).  The program starts while the card is still
 * being initialised, so its EXEC is pended; a READ_SETUP written after it must not turn the pended write into a read (YSD8800 review of 2026-11-26).
 * Block 7 of the card must hold the 8 bytes written. */
#include "check.h"
#include "ysd9000.h"

int main(void)
{
    unsigned i;
    unsigned char s;
    if ((SD_DISK_LO | SD_DISK_HI) == 0) DONE();                /* no card (the plain run of every test): nothing to do */
    if (!(SD_ID & 1)) DONE();                                  /* YSD8003 (the default model): no write */
    SD_BUF_PTR = 0;
    for (i = 0; i < 8; i++) SD_DATA = (unsigned char)(0xC0 + i);
    SD_LBA_LO = 7; SD_LBA_HI = 0;
    SD_CMD = 1;                                                /* WRITE_SETUP */
    SD_CMD = 2;                                                /* EXEC: pended, the initialisation is not over */
    SD_CMD = 0;                                                /* READ_SETUP afterwards: no effect on the EXEC that was accepted */
    do { s = SD_STAT; } while (!(s & (SD_ERROR | SD_READY)));
    CHECK(s == SD_READY);
    SD_LBA_LO = 7; SD_CMD = 0; SD_CMD = 2;                     /* read block 7 back */
    do { s = SD_STAT; } while (!(s & (SD_ERROR | SD_READY)));
    CHECK(s == SD_READY);
    SD_BUF_PTR = 0;
    for (i = 0; i < 8; i++) CHECK(SD_DATA == (unsigned char)(0xC0 + i));
    DONE();
}
