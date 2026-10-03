/* ============================================================
 * YSD9000_poc  os/user/sdrv.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* SD card block driver (user mode server for the YSD8003 storage controller).  Needs F_IO (the I/O page).
 * Polls SD_STAT, yielding the CPU between polls (the IRQ1 line is owned by the console server).
 * Protocol: BLK_READ / BLK_INFO (os/include/ysdos.h). */
#include "ysdos.h"
#include "ysd9000.h"

static unsigned char blk[512];

static int read_block(unsigned lo, unsigned hi)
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
    for (i = 0; i < 512; i++) blk[i] = SD_DATA;
    return 0;
}

int main(void)
{
    ysd_msg_t m;
    int from;
    ysd_setsvc(SVC_BLOCK);
    from = ysd_recv(YSD_ANY, &m);
    for (;;) {
        int st;
        switch (m.tag) {
        case BLK_READ:
            st = read_block((unsigned)m.w1, (unsigned)m.w2);
            if (st == 0) st = ysd_putdata(from, (unsigned)m.w3, blk, 512);
            m.tag = st < 0 ? st : 0;
            break;
        case BLK_INFO:
            m.w1 = (int)SD_DISK_LO; m.w2 = (int)SD_DISK_HI;
            m.tag = (SD_DISK_LO | SD_DISK_HI) ? 0 : -1;
            break;
        default:
            m.tag = -5;
        }
        from = ysd_replyrecv(from, &m);
    }
}
