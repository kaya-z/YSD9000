/* ============================================================
 * YSD9000_poc  os/user/shmchild.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 * ============================================================ */
/* /bin/shmchild: attaches shared segment 42 (two pages) read/write, checks what the parent wrote in the first page,
 * writes its own pattern into the second page and exits WITHOUT detaching (the server must cope with that). */
#include "ysdos.h"
int main(void)
{
    unsigned char *p;
    int id, i;
    id = ysd_shm_get(42, 2, 0);
    if (id < 1) return 2;
    p = (unsigned char *)ysd_shm_attach(id, 1);
    if (!p) return 3;
    for (i = 0; i < 4096; i++) if (p[i] != (unsigned char)(7 * i + 1)) return 4;       /* the parent's data is visible here */
    for (i = 0; i < 4096; i++) p[4096 + i] = (unsigned char)(255 - (i & 255));
    return 0;
}
