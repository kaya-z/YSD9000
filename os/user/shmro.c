/* ============================================================
 * YSD9000_poc  os/user/shmro.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 * ============================================================ */
/* /bin/shmro: attaches segment 42 read-only: reading works, writing faults and the kernel kills the task (exit code -1). */
#include "ysdos.h"
int main(void)
{
    volatile unsigned char *p;
    int id = ysd_shm_get(42, 2, 0);
    if (id < 1) return 2;
    p = (volatile unsigned char *)ysd_shm_attach(id, 0);
    if (!p) return 3;
    if (p[0] != 1) return 4;
    p[0] = 9;                                                                          /* write to a read-only mapping */
    return 0;
}
