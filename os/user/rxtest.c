/* ============================================================
 * YSD9000_poc  os/user/rxtest.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#include <stdio.h>
int main(void)
{
    int i, c, n = 0;
    printf("rxtest ready\n");
    for (i = 0; i < 60; i++) {
        c = getchar();
        n++;
        printf("%02x ", c);
        if (c == 10) break;
    }
    printf("\n%d chars\n", n);
    return 0;
}
