/* ============================================================
 * YSD9000_poc  os/user/sdspin.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 * ============================================================ */
/* /bin/sdspin: sleeps for about 30 seconds (process server test: killed from outside before it ends). */
#include "ysdos.h"
int main(void) { int i; for (i = 0; i < 3000; i++) ysd_sleep(1); return 0; }
