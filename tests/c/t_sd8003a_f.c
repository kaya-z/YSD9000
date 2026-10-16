/* ============================================================
 * YSD9000_poc  tests/c/t_sd8003a_f.c
 * Version : 0.1.0
 * Date    : 2026-10-17
 * History :
 *   0.1.0  2026-10-17  Initial release.
 * ============================================================ */
/* YSD8003A fault injection (ysd-sim -sd 8003a -sdbad 6:CODE -S pat8.img): prints "code=<SD_ERRCODE> clocks=<n>" for a
 * write to block 6 (rejected by the card with CODE 5 / 6, or a card that stays busy: 7) and checks that the card is
 * still usable (block 5 writes fine). */
#include "check.h"
#include "ysd9000.h"

int main(void)
{
    unsigned n, i;
    unsigned char s;
    if ((SD_DISK_LO | SD_DISK_HI) == 0) DONE();                /* no card (the plain run of every test): nothing to do */
    SD_CMD = 2;                                                /* (the first EXEC waits for the card's initialisation) */
    do { s = SD_STAT; } while (!(s & (SD_ERROR | SD_READY)));
    SD_BUF_PTR = 0;
    for (i = 0; i < 512; i++) SD_DATA = (unsigned char)i;
    SD_LBA_LO = 6; SD_LBA_HI = 0; SD_CMD = 1;
    SD_CMD = 2;
    SD_STAT;
    for (n = 0; !((s = SD_STAT) & (SD_ERROR | SD_READY)); n++) ;
    CHECK(s == SD_ERROR);
    printf("code=%d clocks=%s\n", SD_ERRCODE, n > 2000u ? "long" : "short");
    SD_LBA_LO = 5; SD_CMD = 1; SD_CMD = 2;
    do { s = SD_STAT; } while (!(s & (SD_ERROR | SD_READY)));
    CHECK(s == SD_READY && SD_ERRCODE == 0);
    SD_LBA_LO = 6; SD_CMD = 0; SD_CMD = 2;                    /* the failed block was not changed */
    do { s = SD_STAT; } while (!(s & (SD_ERROR | SD_READY)));
    SD_BUF_PTR = 0;
    for (i = 0; i < 512; i++) if (SD_DATA != (unsigned char)(42 + i)) { CHECK(0); break; }
    DONE();
}
