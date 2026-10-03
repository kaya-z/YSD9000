/* ============================================================
 * YSD9000_poc  os/user/ipcsrv.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-03  Client table for 16 tasks.
 * ============================================================ */
/* IPC stress test, server side: echoes (w1+1, w2^0x5555) and checks the call sequence per client */
#include <stdio.h>
#include "ysdos.h"

int main(void)
{
    ysd_msg_t m;
    int from, n = 0;
    int last[16];
    int i;
    for (i = 0; i < 16; i++) last[i] = -1;
    ysd_setsvc(SVC_TIMER);
    from = ysd_recv(YSD_ANY, &m);
    for (;;) {
        if (from > 0 && from < 16) {
            if (m.w1 != last[from] + 1) { printf("SRV: client %d sequence error: got %d expected %d\n", from, m.w1, last[from] + 1); return 1; }
            last[from] = m.w1;
        }
        n++;
        if (m.tag == 99) { printf("SRV: done after %d requests\n", n); return 0; }
        m.tag = 0; m.w1 = m.w1 + 1; m.w2 = m.w2 ^ 0x5555; m.w3 = from;
        from = ysd_replyrecv(from, &m);
    }
}
