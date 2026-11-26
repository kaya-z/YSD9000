/* ============================================================
 * YSD9000_poc  tests/c/t_sd8003a_sc.c
 * Version : 0.1.0
 * Date    : 2026-11-26
 * History :
 *   0.1.0  2026-11-26  Initial release.
 * ============================================================ */
/* YSD8003A: a byte addressed SDSC card (ysd-sim -sd 8003a -sdsc -S pat8.img): the initialisation ends with CMD58, the OCR has CCS = 0, so the
 * initialisation fails and every EXEC ends in ERROR with SD_ERRCODE 1 (INIT) (YSD8800 review of 2026-11-26: a write would land in another block). */
#include "check.h"
#include "ysd9000.h"

int main(void)
{
    unsigned char s;
    if ((SD_DISK_LO | SD_DISK_HI) == 0) DONE();                /* no card (the plain run of every test): nothing to do */
    SD_LBA_LO = 7; SD_LBA_HI = 0;
    SD_CMD = 0; SD_CMD = 2;                                    /* the first EXEC waits for the end of the initialisation */
    do { s = SD_STAT; } while (!(s & (SD_ERROR | SD_READY)));
    CHECK(s == SD_ERROR);
    if (SD_ID & 1) CHECK(SD_ERRCODE == 1);                     /* YSD8003A: INIT */
    SD_CMD = 2;                                                /* later EXECs: the same */
    do { s = SD_STAT; } while (!(s & (SD_ERROR | SD_READY)));
    CHECK(s == SD_ERROR);
    DONE();
}
