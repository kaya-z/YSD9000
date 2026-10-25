/* ============================================================
 * YSD9000_poc  os/user/ipcbench.c
 * Version : 0.1.0
 * Date    : 2026-10-24
 * History :
 *   0.1.0  2026-10-24  Initial release.
 * ============================================================ */
/* IPC and scheduler benchmark: calls to the echo server of ipcsrv (two context switches each), and yields */
#include <stdio.h>
#include "ysdos.h"

#define NCALL  3000
#define NYIELD 3000

int main(void)
{
    int srv, i, errs = 0;
    unsigned long t0, t1, t2;
    ysd_msg_t m;
    srv = ysd_pm_spawn("ipcsrv", P_NORMAL);
    while (ysd_getsvc(SVC_TIMER) == 0) ysd_sleep(1);
    t0 = ysd_ticks();
    for (i = 0; i < NCALL; i++) {
        m.tag = 1; m.w1 = i; m.w2 = i * 3; m.w3 = 0;
        if (ysd_call(srv, &m) < 0 || m.w1 != i + 1 || m.w2 != ((i * 3) ^ 0x5555)) errs++;
    }
    t1 = ysd_ticks();
    for (i = 0; i < NYIELD; i++) ysd_yield();
    t2 = ysd_ticks();
    m.tag = 99; m.w1 = NCALL; m.w2 = 0; m.w3 = 0;
    ysd_call(srv, &m);
    printf("ipcbench: %d calls in %lu ticks, %d yields in %lu ticks, %d errors\n", NCALL, t1 - t0, NYIELD, t2 - t1, errs);
    return errs != 0;
}
