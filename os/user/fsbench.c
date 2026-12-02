/* ============================================================
 * YSD9000_poc  os/user/fsbench.c
 * Version : 0.1.0
 * Date    : 2026-12-02
 * History :
 *   0.1.0  2026-12-02  Initial release.
 * ============================================================ */
/* /bin/fsbench: the cost of ysd_fs_read.  Reads the first 32 KB of /data/lm.bin in pieces of 128, 1024 and 4096 bytes and prints the clocks (the 32 bit clock counter) a call and
 * a KB.  The sector reads of the card (the simulator prints them at the end, ysd-sim without -q) divide into the calls.  A check sums the bytes so that a wrong read shows. */
#include <stdio.h>
#include "ysdos.h"

static unsigned char buf[4096];
static unsigned sum_of(unsigned n) { unsigned i, s = 0; for (i = 0; i < n; i++) s += buf[i]; return s; }

int main(void)
{
    static const unsigned piece[3] = { 128, 1024, 4096 };
    unsigned p, ref = 0;
    for (p = 0; p < 3; p++) {
        unsigned long off, t0, t1; unsigned calls = 0, sum = 0; int r;
        t0 = ysd_cycles();
        for (off = 0; off < 32768UL; off += piece[p]) {
            r = ysd_fs_read("/data/lm.bin", off, buf, piece[p]);
            if (r != (int)piece[p]) { printf("fsbench: read %d at %lu\n", r, off); return 1; }
            sum += sum_of(piece[p]); calls++;
        }
        t1 = ysd_cycles();
        if (p == 0) ref = sum;
        printf("fsbench: pieces of %u: %u calls, %lu clocks, %lu a call, %lu a KB (checksum %s)\n", piece[p], calls, t1 - t0, (t1 - t0) / calls, (t1 - t0) / 32, sum == ref ? "ok" : "BAD");
    }
    return 0;
}
