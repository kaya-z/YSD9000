/* ============================================================
 * YSD9000_poc  os/user/sdhello.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
/* An application that lives only on the SD card (/bin/sdhello): started by the file system server through SYS_EXEC,
 * runs from private RAM frames, and reads another file of the card through the file system client library. */
#include <stdio.h>
#include "ysdos.h"

int main(void)
{
    char buf[64];
    int n;
    printf("Hello from an application stored on the SD card! tid=%d\n", ysd_gettid());
    n = ysd_fs_read("/etc/motd", 0, buf, sizeof buf - 1);
    if (n > 0) { buf[n] = 0; printf("motd: %s", buf); }
    else printf("cannot read /etc/motd (%d)\n", n);
    return 0;
}
