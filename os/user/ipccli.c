/* ============================================================
 * YSD9000_poc  os/user/ipccli.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* IPC stress test, client side */
#include <stdio.h>
#include <stdlib.h>
#include "ysdos.h"

int main(void)
{
    int srv, i, errs = 0, me = ysd_gettid();
    ysd_msg_t m;
    while ((srv = ysd_getsvc(SVC_TIMER)) == 0) ysd_sleep(1);
    srand(me * 7);
    for (i = 0; i < 150; i++) {
        m.tag = 1; m.w1 = i; m.w2 = i * 3 + me; m.w3 = 0;
        if (ysd_call(srv, &m) < 0) { printf("CLI%d: call failed at %d\n", me, i); return 1; }
        if (m.w1 != i + 1 || m.w2 != ((i * 3 + me) ^ 0x5555) || m.w3 != me) { errs++; printf("CLI%d: bad reply at %d: %d %d %d\n", me, i, m.w1, m.w2, m.w3); }
        if ((rand() & 3) == 0) ysd_sleep(rand() & 3);
    }
    printf("CLI%d: %d calls, %d errors\n", me, i, errs);
    return errs != 0;
}
