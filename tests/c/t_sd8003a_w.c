/* ============================================================
 * YSD9000_poc  tests/c/t_sd8003a_w.c
 * Version : 0.1.0
 * Date    : 2026-12-02
 * History :
 *   0.1.0  2026-12-02  Initial release.
 * ============================================================ */
/* YSD8003A: the word port SD_DATAW (FCB6 / FCB7).  A 16 bit read of SD_DATAW gives two bytes of the sector buffer (the even byte of the pair at BUF_PTR in the low byte, the
 * odd one in the high byte) and adds 2 to BUF_PTR; a 16 bit write puts two bytes.  Run with a card of 8 or more sectors (-S pat8.img): a block read with words equals the
 * same block read with bytes; a block written with words reads back the same with bytes and with words; BUF_PTR counts by 2; SD_ID bit2 says that the port exists. */
#include "check.h"
#include "ysd9000.h"


static unsigned char a[512], b[512];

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
    unsigned i, w;
    if (!(SD_ID & 4)) DONE();                                  /* a YSD8003 (or the plain run of every test): no word port */
    if ((SD_DISK_LO | SD_DISK_HI) == 0) DONE();                /* no card */
    CHECK(SD_ID & 1);
    CHECK(xfer(3, 0) == SD_READY);                             /* block 3 read */
    SD_BUF_PTR = 0;
    for (i = 0; i < 512; i++) a[i] = SD_DATA;                  /* with bytes */
    CHECK(xfer(3, 0) == SD_READY);
    SD_BUF_PTR = 0;
    for (i = 0; i < 512; i += 2) {                             /* with words */
        w = SD_DATAW;
        b[i] = (unsigned char)w; b[i + 1] = (unsigned char)(w >> 8);
        if (i == 0) CHECK(SD_BUF_PTR == 2);
    }
    CHECK(SD_BUF_PTR == 0);                                    /* 512 wraps to 0 */
    for (i = 0; i < 512; i++) if (a[i] != b[i]) { CHECK(a[i] == b[i]); break; }
    SD_BUF_PTR = 100;                                          /* the pair at an even BUF_PTR in the middle */
    w = SD_DATAW;
    CHECK(w == (unsigned)(a[100] | (a[101] << 8)) && SD_BUF_PTR == 102);
    SD_BUF_PTR = 7;                                            /* an odd BUF_PTR: the pair that contains it (6, 7), BUF_PTR + 2 */
    w = SD_DATAW;
    CHECK(w == (unsigned)(a[6] | (a[7] << 8)) && SD_BUF_PTR == 9);
    SD_BUF_PTR = 510; w = SD_DATAW; CHECK(w == (unsigned)(a[510] | (a[511] << 8)) && SD_BUF_PTR == 0);   /* the end */
    /* write with words, read with bytes, write to the card, read back with words */
    SD_BUF_PTR = 0;
    for (i = 0; i < 512; i += 2) SD_DATAW = (unsigned)((unsigned char)(i * 7 + 3) | ((unsigned)(unsigned char)((i + 1) * 7 + 3) << 8));
    CHECK(SD_BUF_PTR == 0);
    SD_BUF_PTR = 0;
    for (i = 0; i < 512; i++) if (SD_DATA != (unsigned char)(i * 7 + 3)) { CHECK(0); break; }
    CHECK(xfer(5, 1) == SD_READY);                             /* WRITE_SETUP + EXEC: block 5 */
    CHECK(xfer(5, 0) == SD_READY);
    SD_BUF_PTR = 0;
    for (i = 0; i < 512; i += 2) {
        w = SD_DATAW;
        if (w != (unsigned)((unsigned char)(i * 7 + 3) | ((unsigned)(unsigned char)((i + 1) * 7 + 3) << 8))) { CHECK(0); break; }
    }
    /* during a transfer the writes are ignored, as with SD_DATA */
    SD_BUF_PTR = 0; SD_DATAW = 0x1234; CHECK(SD_BUF_PTR == 2);
    DONE();
}
