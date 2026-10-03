/* ============================================================
 * YSD9000_poc  os/user/memhog.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 * ============================================================ */
/* /bin/memhog: takes heap pages and touches them until the memory server's quota stops it (killed, exit code -4). */
#include "ysdos.h"
int main(void)
{
    int i;
    for (i = 0; i < 40; i++) {
        char *p = (char *)sbrk(4096);
        if (p == (char *)-1) return 1;                                     /* the address space ran out first */
        p[0] = 1;
    }
    return 0;
}
