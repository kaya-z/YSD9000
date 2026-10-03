/* ============================================================
 * YSD9000_poc  os/user/memuse.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 * ============================================================ */
/* /bin/memuse: uses four heap pages (demand paging): every page reads as zero, then holds what was written. */
#include "ysdos.h"
int main(void)
{
    int pg, i;
    unsigned char *p = (unsigned char *)sbrk(4 * 4096);
    if (p == (unsigned char *)-1) return 2;
    for (pg = 0; pg < 4; pg++) {
        unsigned char *q = p + pg * 4096;
        if (q[0] != 0 || q[2047] != 0 || q[4095] != 0) return 3;            /* a fresh page is zero-filled */
        for (i = 0; i < 4096; i++) q[i] = (unsigned char)(i + pg);
    }
    for (pg = 0; pg < 4; pg++)
        for (i = 0; i < 4096; i += 97) if (p[pg * 4096 + i] != (unsigned char)(i + pg)) return 4;
    return 0;
}
