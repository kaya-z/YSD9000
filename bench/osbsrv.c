/* SPDX-License-Identifier: MIT */
/* ============================================================
 * YSD9000_poc  bench/osbsrv.c
 * Version : 0.1.0
 * Date    : 2026-12-24
 * History :
 *   0.1.0  2026-12-24  Initial release (osbench 1.0).
 * ============================================================ */
/* osbsrv - the echo server of osbench: an ordinary program that answers the requests OP_* until OP_QUIT */
#include "osbhal.h"

static int buf[XFER / 2];

int main(void)
{
    osb_msg m;
    int from = os_recv(&m);
    for (;;) {
        switch (M_OP(m)) {
        case OP_ECHO: M_A(m) = M_A(m) + 1; M_B(m) = M_B(m) ^ 0x5555; M_OP(m) = 0; break;
        case OP_GET:  M_OP(m) = os_get(from, &m, buf) ? 1 : 0; break;
        case OP_PUT:  M_OP(m) = os_put(from, &m, buf) ? 1 : 0; break;
        case OP_QUIT:
            M_OP(m) = 0;
#ifdef OSB_MK09
            mk_reply((u8)from, &m);
#else
            ysd_reply(from, &m);
#endif
            return 0;
        default: M_OP(m) = 99;
        }
        from = os_replyrecv(from, &m);
    }
}
