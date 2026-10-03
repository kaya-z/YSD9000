/* ============================================================
 * YSD9000_poc  os/user/hello.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include <stdio.h>
#include "ysdos.h"

int main(void)
{
    int i;
    printf("Hello from a C program in user mode! tid=%d\n", ysd_gettid());
    for (i = 1; i <= 3; i++) {
        printf("  tick count %lu, sleeping...\n", ysd_ticks());
        ysd_sleep(20);
    }
    printf("done, ticks=%lu\n", ysd_ticks());
    return 0;
}
