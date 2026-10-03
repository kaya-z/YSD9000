/* ============================================================
 * YSD9000_poc  os/user/shmtest.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 * ============================================================ */
/* Shared memory self-test (a ROM program started from the shell).  Needs the test card with /bin/shmchild, /bin/shmro. */
#include <stdio.h>
#include <string.h>
#include "ysdos.h"

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("shmtest: FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(void)
{
    unsigned f0, f1, f2, a, b, total;
    unsigned char *p;
    int id, id2, i, code;

    /* warm up the servers (the file system server's buffer, the process table) so that frame counts are comparable */
    ysd_pm_run("shmchild", &code); ysd_pm_run("shmro", &code);
    CHECK(ysd_meminfo(0, &f0, &total, &a) == 0);

    /* create, attach, fill */
    id = ysd_shm_get(42, 2, 1);
    CHECK(id >= 1);
    CHECK(ysd_shm_get(42, 2, 0) == id);                              /* the same key: the same segment */
    CHECK(ysd_shm_get(77, 1, 0) == MM_ENOENT);                       /* does not exist, not asked to create */
    CHECK(ysd_shm_get(5, 9, 1) == -5);                               /* at most 8 pages */
    CHECK(ysd_shm_get(5, 0, 1) == -5);
    p = (unsigned char *)ysd_shm_attach(id, 1);
    CHECK(p != 0 && ((unsigned)p & 4095) == 0);
    CHECK(ysd_meminfo(0, &f1, &a, &b) == 0 && f1 == f0 - 2);         /* two frames came out of the pool */
    CHECK(p[0] == 0 && p[4095] == 0 && p[8191] == 0);                /* zero-filled */
    for (i = 0; i < 4096; i++) p[i] = (unsigned char)(7 * i + 1);

    /* another process attaches the same frames: it sees our data and we see its data */
    CHECK(ysd_pm_run("shmchild", &code) == 0 && code == 0);
    for (i = 0; i < 4096; i++) if (p[4096 + i] != (unsigned char)(255 - (i & 255))) { CHECK(0); break; }

    /* a read-only mapping: a write faults, the kernel kills the writer */
    CHECK(ysd_pm_run("shmro", &code) == 0 && code == -1);
    CHECK(p[0] == 1);                                                /* and our data is intact */

    /* the break cannot grow into the shared pages; our data survives the refused sbrk */
    CHECK(sbrk(0x7000) == (void *)-1);
    CHECK(p[100] == (unsigned char)(7 * 100 + 1));

    /* detach and attach again: the data is still there (the segment outlives the mapping) */
    CHECK(ysd_shm_detach(p) == 0);
    CHECK(ysd_shm_detach(p) == -5);                                  /* not attached any more */
    p = (unsigned char *)ysd_shm_attach(id, 1);
    CHECK(p != 0 && p[1] == 8 && p[4096] == 255);

    /* removal while attached is deferred; the last detach frees the frames; attaching a removed segment fails */
    CHECK(ysd_shm_remove(id) == 0);
    CHECK(ysd_meminfo(0, &f2, &a, &b) == 0 && f2 == f1);
    CHECK(ysd_shm_attach(id, 1) == 0);
    CHECK(ysd_shm_remove(id) == MM_ENOENT);
    CHECK(ysd_shm_detach(p) == 0);
    CHECK(ysd_meminfo(0, &f2, &a, &b) == 0 && f2 == f0);              /* every frame is back */

    /* a task that exits without detaching does not keep the frames alive once the segment is removed */
    id2 = ysd_shm_get(42, 2, 1);
    CHECK(id2 >= 1);
    p = (unsigned char *)ysd_shm_attach(id2, 1);
    CHECK(p != 0);
    for (i = 0; i < 4096; i++) p[i] = (unsigned char)(7 * i + 1);
    CHECK(ysd_pm_run("shmchild", &code) == 0 && code == 0);          /* exits attached */
    CHECK(ysd_shm_detach(p) == 0 && ysd_shm_remove(id2) == 0);
    CHECK(ysd_meminfo(0, &f2, &a, &b) == 0 && f2 == f0);

    /* the mechanisms belong to the memory server */
    CHECK(ysd_framealloc() == -3);
    CHECK(ysd_framefree(5) == -3);
    CHECK(ysd_findva(ysd_gettid(), 1) == -3);
    CHECK(ysd_mapframe(ysd_gettid(), 8, 5, 1) == -3);

    if (fails) printf("shmtest: %d of %d checks FAILED\n", fails, checks);
    else printf("shmtest: PASS (%d checks)\n", checks);
    return fails != 0;
}
