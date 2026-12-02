/* ============================================================
 * YSD9000_poc  os/user/sdrv.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-18  BLK_WRITE (YSD8003A: CMD24), BLK_INFO flags (w3).
 * ============================================================ */
/* SD card block driver (user mode server for the YSD8003 storage controller).  Needs F_IO (the I/O page).
 * Polls SD_STAT, yielding the CPU between polls (the IRQ1 line is owned by the console server).
 * Protocol: BLK_READ / BLK_INFO / BLK_WRITE (os/include/ysdos.h).  Writes need the YSD8003A (SD_ID bit0). */
#include "ysdos.h"
#include "ysd9000.h"

static unsigned blkw[256];                                  /* the block, as words (the word port needs an even address) */
#define blk ((unsigned char *)blkw)
#define NMAX 8                                              /* BLK_READN: up to 8 sectors a request */
static unsigned blkn[256 * NMAX];                           /* ... read into this buffer, and handed over with one PUTDATA */

static int read_block(unsigned lo, unsigned hi, unsigned *dst)           /* the sector goes to dst (512 bytes, even address) */
{
    unsigned char s;
    unsigned i;
    SD_LBA_LO = lo; SD_LBA_HI = hi;
    SD_CMD = 0; SD_CMD = 2;                                   /* READ_SETUP, EXEC */
    for (;;) {
        s = SD_STAT;                                          /* BUSY (first), 0 while in flight, then ERROR or READY */
        if (s & (SD_ERROR | SD_READY)) break;
        ysd_yield();
    }
    if (s & SD_ERROR) return -1;
    if (SD_ID & 4) {                                          /* the word port of the YSD8003A: two bytes a access, 8 words a turn */
        unsigned *w = dst;
        for (i = 0; i < 32; i++) {
            w[0] = SD_DATAW; w[1] = SD_DATAW; w[2] = SD_DATAW; w[3] = SD_DATAW; w[4] = SD_DATAW; w[5] = SD_DATAW; w[6] = SD_DATAW; w[7] = SD_DATAW;
            w += 8;
        }
    } else { unsigned char *b = (unsigned char *)dst; for (i = 0; i < 512; i++) b[i] = SD_DATA; }
    return 0;
}

static int write_block(unsigned lo, unsigned hi)
{
    unsigned char s;
    unsigned i;
    if (!(SD_ID & 1)) return -2;                              /* YSD8003: no write */
    if (SD_ID & 2) return -2;                                 /* the card is write protected */
    SD_BUF_PTR = 0;
    if (SD_ID & 4) {                                          /* the word port: BUF_PTR is 0, the words go in pairs of bytes */
        const unsigned *w = blkw;
        for (i = 0; i < 32; i++) {
            SD_DATAW = w[0]; SD_DATAW = w[1]; SD_DATAW = w[2]; SD_DATAW = w[3]; SD_DATAW = w[4]; SD_DATAW = w[5]; SD_DATAW = w[6]; SD_DATAW = w[7];
            w += 8;
        }
    } else for (i = 0; i < 512; i++) SD_DATA = blk[i];
    SD_LBA_LO = lo; SD_LBA_HI = hi;
    SD_CMD = 1; SD_CMD = 2;                                   /* WRITE_SETUP, EXEC */
    for (;;) {
        s = SD_STAT;
        if (s & (SD_ERROR | SD_READY)) break;
        ysd_yield();
    }
    return (s & SD_ERROR) ? -1 : 0;
}

int main(void)
{
    ysd_msg_t m;
    int from;
    ysd_setsvc(SVC_BLOCK);
    from = ysd_recv(YSD_ANY, &m);
    for (;;) {
        int st;
        switch ((int)m.tag & 255) {
        case BLK_READ:
            st = read_block((unsigned)m.w1, (unsigned)m.w2, blkw);
            if (st == 0) st = ysd_putdata(from, (unsigned)m.w3, blk, 512);
            m.tag = st < 0 ? st : 0;
            break;
        case BLK_READN: {                                     /* tag = BLK_READN | (n << 8): n sectors from the LBA to the buffer (n * 512 bytes) with one PUTDATA */
            unsigned n = (unsigned)m.tag >> 8, i;
            unsigned long lba = ((unsigned long)(unsigned)m.w2 << 16) | (unsigned)m.w1;
            st = (n == 0 || n > NMAX) ? -5 : 0;
            for (i = 0; st == 0 && i < n; i++, lba++) st = read_block((unsigned)lba, (unsigned)(lba >> 16), blkn + 256u * i);
            if (st == 0) st = ysd_putdata(from, (unsigned)m.w3, blkn, 512u * n);
            m.tag = st < 0 ? st : 0;
            break;
        }
        case BLK_WRITE:
            st = ysd_getdata(from, (unsigned)m.w3, blk, 512) < 0 ? -5 : write_block((unsigned)m.w1, (unsigned)m.w2);
            m.tag = st;
            break;
        case BLK_INFO:
            m.w1 = (int)SD_DISK_LO; m.w2 = (int)SD_DISK_HI;
            m.w3 = (SD_ID & 1) ? ((SD_ID & 2) ? 3 : 1) : 0;   /* bit0 writes supported, bit1 write protected */
            m.tag = (SD_DISK_LO | SD_DISK_HI) ? 0 : -1;
            break;
        default:
            m.tag = -5;
        }
        from = ysd_replyrecv(from, &m);
    }
}
