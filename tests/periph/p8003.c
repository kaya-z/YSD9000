/* ============================================================
 * YSD9000_poc  tests/periph/p8003.c
 * Version : 0.1.0
 * Date    : 2026-10-17
 * History :
 *   0.1.0  2026-10-17  Initial release.
 * ============================================================ */
/* YSD8003 storage controller, the reading side, against ref/ysd8003_storage_design_v0_3.md (registers, BUF_PTR, BUSY latch, STAT, IRQ_CTRL,
 * the interrupt pulse).  No timing.  Card: the 8 sector pattern disk (byte i of sector n = (7n+i) & 255).  The write side is checked by
 * p8003a.c. */
#include "pcheck.h"

static int sd_do(unsigned lba)
{
    unsigned char s;
    SD_LBA_LO = lba; SD_LBA_HI = 0;
    SD_CMD = 0;
    SD_CMD = 2;
    do { s = SD_STAT; } while (!(s & (SD_ERROR | SD_READY)));
    return s;
}

int main(void)
{
    unsigned i, bad;
    unsigned char s;
    /* ---- reset (3.2): STAT = READY, the upper byte of the 16 bit read is 0 */
    CHECK(U16(0xFCA2) == 0x0004);
    CHECK(SD_IRQ_CTRL == 0);
    /* ---- LBA: two 16 bit registers (3.3) */
    SD_LBA_LO = 0x1234; SD_LBA_HI = 0x5678;
    CHECK(SD_LBA_LO == 0x1234 && SD_LBA_HI == 0x5678);
    CHECK(U8(0xFCA4) == 0x34 && U8(0xFCA5) == 0x12 && U8(0xFCA6) == 0x78 && U8(0xFCA7) == 0x56);
    /* ---- BUF_PTR: 0..511, only bit 0 of the upper byte is used (3.4) */
    SD_BUF_PTR = 0x1FF;
    CHECK(SD_BUF_PTR == 0x1FF);
    SD_BUF_PTR = 0x2FF;
    CHECK(SD_BUF_PTR == 0x0FF);
    SD_BUF_PTR = 0;
    /* ---- DATA: writes and reads go through the sector buffer and add 1 to BUF_PTR, 511 wraps to 0 (3.5) */
    SD_BUF_PTR = 10;
    SD_DATA = 0x5A; SD_DATA = 0xA5;
    CHECK(SD_BUF_PTR == 12);
    SD_BUF_PTR = 10;
    CHECK(SD_DATA == 0x5A && SD_DATA == 0xA5);
    SD_BUF_PTR = 511;
    (void)SD_DATA;
    CHECK(SD_BUF_PTR == 0);
    CHECK(U8(0xFCAB) == 0);                                     /* the upper byte of DATA reads 0 */
    /* ---- IRQ_CTRL (3.6): bits 0 (IRQ_EN) and 1 (kept, unused) */
    SD_IRQ_CTRL = 0xFF;
    CHECK(SD_IRQ_CTRL == 0x03);
    SD_IRQ_CTRL = 0;
    /* ---- the disk size registers (3.7): read only */
    i = SD_DISK_LO;
    SD_DISK_LO = i + 1;
    CHECK(SD_DISK_LO == i);
    CHECK((SD_DISK_LO | SD_DISK_HI) != 0);
    /* ---- a read: EXEC sets BUF_PTR to 0 and READY drops; STAT says BUSY (1) once, then 0 while in flight, then READY (4.2, 4.3);
     *      the very first EXEC may come while the card initialises: then STAT stalls and returns READY directly (D-10) */
    s = (unsigned char)sd_do(1);
    CHECK(s == SD_READY);
    SD_BUF_PTR = 77;
    SD_LBA_LO = 2; SD_LBA_HI = 0;
    SD_CMD = 0;
    SD_CMD = 2;
    CHECK(SD_BUF_PTR == 0);                                     /* EXEC resets BUF_PTR */
    s = SD_STAT;
    CHECK(s == 1);                                              /* the first read after EXEC: BUSY */
    do { s = SD_STAT; CHECK(s == 0 || s == SD_READY); } while (!(s & (SD_ERROR | SD_READY)));
    CHECK(s == SD_READY);
    CHECK(U16(0xFCA2) == SD_READY);                             /* the upper byte of STAT is 0 */
    bad = 0;
    for (i = 0; i < 512; i++) if (SD_DATA != (unsigned char)(14 + i)) bad++;
    CHECK(bad == 0);
    CHECK(SD_BUF_PTR == 0);
    /* ---- every sector reads back, and a sector beyond the card is an ERROR (4.8) */
    for (i = 0; i < 8; i++) {
        CHECK(sd_do(i) == SD_READY);
        bad = 0;
        { unsigned j; for (j = 0; j < 512; j++) if (SD_DATA != (unsigned char)(7 * i + j)) bad++; }
        CHECK(bad == 0);
    }
    CHECK(sd_do(8) == SD_ERROR);
    SD_LBA_HI = 1;
    SD_LBA_LO = 0; SD_CMD = 0; SD_CMD = 2;
    do { s = SD_STAT; } while (!(s & (SD_ERROR | SD_READY)));
    CHECK(s == SD_ERROR);
    CHECK(sd_do(3) == SD_READY);                                /* an error does not stay */
    /* ---- the completion interrupt (5): one pulse into YSD8004 bit 1 when IRQ_EN = 1, none when 0; errors give one, too */
    IRQ_STAT = 0xFF;
    CHECK((IRQ_STAT & 2) == 0);
    sd_do(1);
    CHECK((IRQ_STAT & 2) == 0);
    SD_IRQ_CTRL = 1;
    sd_do(1);
    CHECK(IRQ_STAT & 2);
    IRQ_STAT = 2;
    CHECK((IRQ_STAT & 2) == 0);                                 /* a pulse: it does not come back */
    sd_do(8);
    CHECK(IRQ_STAT & 2);
    IRQ_STAT = 2;
    SD_IRQ_CTRL = 0;
    finish("p8003");
    return 0;
}
