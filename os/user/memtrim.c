/* ============================================================
 * YSD9000_poc  os/user/memtrim.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 * ============================================================ */
/* /bin/memtrim: free() gives whole pages at the top of the heap back to the system (sbrk shrinks), so a program that
 * allocates and frees a big block over and over never exceeds its quota.  Exit code: 0 ok, 2..5 which check failed. */
#include <stdlib.h>
#include <string.h>
#include "ysdos.h"
int main(void)
{
    unsigned fr0, res0, ser, fr1, res1, fr2, res2;
    int me = ysd_gettid(), i;
    char *p;
    ysd_meminfo(me, &fr0, &res0, &ser);
    for (i = 0; i < 10; i++) {                                     /* 10 x 4 pages > the 6-page quota if nothing came back */
        p = (char *)malloc(14000);
        if (!p) return 2;
        memset(p, 1, 14000);
        ysd_meminfo(me, &fr1, &res1, &ser);
        if (res1 < res0 + 3) return 3;                             /* the pages are resident while in use */
        free(p);
        ysd_meminfo(me, &fr2, &res2, &ser);
        if (res2 > res0 + 1) return 4;                             /* ... and (all but the header page) back after free */
        if (fr2 > fr0 + 1) return 5;
    }
    return 0;
}
