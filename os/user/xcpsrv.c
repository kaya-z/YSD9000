/* ============================================================
 * YSD9000_poc  os/user/xcpsrv.c
 * Version : 0.1.0
 * Date    : 2026-12-25
 * History :
 *   0.1.0  2026-12-25  Initial release.
 * ============================================================ */
/* xcpsrv - the server of xcptest: SYS_GETDATA / SYS_PUTDATA with whatever addresses the client asks for */
#include "ysdos.h"
#include <stdlib.h>
#include <string.h>

static unsigned char sbuf[8800];

int main(void)
{
    ysd_msg_t m;
    int from, r;
    while ((from = ysd_recv(YSD_ANY, &m)) <= 0) ;
    for (;;) {
        switch (m.tag) {
        case 1: r = ysd_getdata(from, (unsigned)m.w1, (void *)m.w2, (unsigned)m.w3); break;    /* client w1 -> server w2, w3 bytes */
        case 2: r = ysd_putdata(from, (unsigned)m.w1, (void *)m.w2, (unsigned)m.w3); break;    /* server w2 -> client w1 */
        case 3: r = (int)sbuf; break;
        case 4: r = (int)sbrk(m.w1); break;                                                    /* untouched pages */
        case 5: r = ysd_getdata(m.w1, 0x2000, sbuf, 4); break;                                 /* from a task that does not wait for us */
        case 6: r = ysd_putdata(m.w1, 0x2000, sbuf, 4); break;
        case 7: memset(sbuf, m.w1, sizeof sbuf); r = 0; break;
        default: m.w1 = 0; ysd_reply(from, &m); return 0;
        }
        m.w1 = r;
        while ((from = ysd_replyrecv(from, &m)) <= 0) from = -1;
    }
}
