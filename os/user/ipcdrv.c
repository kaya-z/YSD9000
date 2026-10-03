/* ============================================================
 * YSD9000_poc  os/user/ipcdrv.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-04  Starts its server and clients through the process server.
 * ============================================================ */
/* IPC stress test driver: starts the server and two clients, waits, then stops the server */
#include <stdio.h>
#include "ysdos.h"

int main(void)
{
    int srv, c1, c2, st, pr, pg;
    ysd_msg_t m;
    srv = ysd_pm_spawn("ipcsrv", P_NORMAL);                     /* through the process server: this program has no SPAWN right */
    c1 = ysd_pm_spawn("ipccli", P_NORMAL);
    c2 = ysd_pm_spawn("ipccli", P_NORMAL);
    printf("driver: srv=%d clients=%d,%d\n", srv, c1, c2);
    for (;;) {
        ysd_sleep(5);
        if (ysd_ps(c1, &st, &pr, &pg) == 0 && st != 0) continue;
        if (ysd_ps(c2, &st, &pr, &pg) == 0 && st != 0) continue;
        break;
    }
    m.tag = 99; m.w1 = 0; m.w2 = 0; m.w3 = 0;
    ysd_call(srv, &m);
    printf("driver: finished\n");
    return 0;
}
