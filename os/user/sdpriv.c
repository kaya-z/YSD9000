/* ============================================================
 * YSD9000_poc  os/user/sdpriv.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* /bin/sdpriv: a program started from the card runs without privileges (flags 0): the kernel must refuse it
 * SYS_EXEC, SYS_SPAWN, SYS_KILL and SYS_SHUTDOWN, and must not let it touch the I/O page. */
#include <stdio.h>
#include "ysdos.h"

int main(void)
{
    char img[32];
    ysd_msg_t m;
    int bad = 0;
    if (ysd_exec(img, sizeof img, 0, 1, 0) != -3) bad |= 1;
    if (ysd_spawn(3, 0, 1) != -3) bad |= 2;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    if (_ipc(SYS_KILL, 3, &m) != -3) bad |= 4;
    if (_ipc(SYS_SHUTDOWN, 0, &m) != -3) bad |= 8;
    if (_ipc(SYS_IRQ_ATTACH, 0, &m) != -3) bad |= 16;
    printf(bad ? "sdpriv: FAIL %d\n" : "sdpriv: privileges denied, ok\n", bad);
    return bad;
}
