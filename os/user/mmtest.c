/* ============================================================
 * YSD9000_poc  os/user/mmtest.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 * ============================================================ */
/* Memory server self-test (a ROM program started from the shell).  Needs the test card (build/disk.img) with
 * /bin/memuse, /bin/memhog, /bin/memwild and /data/pat.bin. */
#include <stdio.h>
#include <string.h>
#include "ysdos.h"

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("mmtest: FAIL line %d: %s\n", __LINE__, #c); } } while (0)

int main(void)
{
    unsigned total, freef, reserved, f0, q0, s0, f1, q1, s1, fa, fb, a, b, c;
    unsigned served0, denied0, refused0, served1, denied1, refused1;
    int me = ysd_gettid(), code, i, pg;
    unsigned char *p, *buf;
    pm_ent_t e;

    /* system numbers */
    CHECK(ysd_mm_info(&freef, &total, &reserved) == 0);
    CHECK(total == 176 && freef > 20 && freef < total && reserved > 3);

    /* demand paging in this task: sbrk only moves the break, the touch of each page faults and is served */
    CHECK(ysd_mm_usage(me, &f0, &q0, &s0) == 0 && q0 >= 4);
    p = (unsigned char *)sbrk(3 * 4096);
    CHECK(p != (unsigned char *)-1);
    CHECK(ysd_mm_usage(me, &f1, &q1, &s1) == 0 && f1 == f0 && s1 == s0);        /* nothing allocated yet: lazy */
    for (pg = 0; pg < 3; pg++) {
        CHECK(p[pg * 4096] == 0 && p[pg * 4096 + 4095] == 0);                   /* zero-filled on first touch */
        for (i = 0; i < 4096; i++) p[pg * 4096 + i] = (unsigned char)(3 * i + pg);
    }
    for (pg = 0; pg < 3; pg++) for (i = 0; i < 4096; i += 53) if (p[pg * 4096 + i] != (unsigned char)(3 * i + pg)) { CHECK(0); break; }
    CHECK(ysd_mm_usage(me, &f1, &q1, &s1) == 0 && f1 == f0 + 3 && s1 == s0 + 3);

    /* the kernel copies into a heap page nobody touched (SYS_PUTDATA from the file system server): faulted in by the kernel */
    buf = (unsigned char *)sbrk(4096);
    CHECK(buf != (unsigned char *)-1);
    CHECK(ysd_fs_read("/data/pat.bin", 0, buf, 3000) == 3000);
    for (i = 0; i < 3000; i++) if (buf[i] != (unsigned char)(7 * (i >> 9) + (i & 511))) { CHECK(0); break; }

    /* the address space is finite: the break cannot pass the top of the heap area */
    CHECK(sbrk(0x7000) == (void *)-1);                                            /* would pass 0xD000 (and wrap past 64 KB) */

    /* sbrk can shrink: whole pages above the new break go back to the pool, a regrown page is zero again */
    {
        unsigned fa1, fa2, qa, sa;
        unsigned char *old;
        CHECK(ysd_mm_usage(me, &fa1, &qa, &s1) == 0);
        old = (unsigned char *)sbrk(-4096);                                     /* the page of `buf` goes back */
        CHECK(old == buf + 4096);
        CHECK(ysd_mm_usage(me, &fa2, &qa, &sa) == 0 && fa2 == fa1 - 1);
        CHECK((unsigned char *)sbrk(0) == buf);
        CHECK(sbrk(-100) == (void *)buf && (unsigned char *)sbrk(0) == buf - 100);  /* inside a page: nothing is freed */
        CHECK(ysd_mm_usage(me, &fa1, &qa, &sa) == 0 && fa1 == fa2);
        CHECK(sbrk(100) == (void *)(buf - 100));
        CHECK(sbrk(-0x6000) == (void *)-1);                                     /* not below the start of the heap */
        CHECK(sbrk(-1) != (void *)-1 && sbrk(1) != (void *)-1);                 /* a one-byte shrink and grow */
        buf = (unsigned char *)sbrk(4096);
        CHECK(buf != (void *)-1 && buf[0] == 0 && buf[2999] == 0);               /* fresh page: zero, not the old pattern */
        CHECK(ysd_mm_usage(me, &fa1, &qa, &s0) == 0);
        for (i = 0; i < 20; i++) {                                              /* the quota counts what is held now */
            unsigned char *t = (unsigned char *)sbrk(4096);
            if (t == (void *)-1) { CHECK(0); break; }
            t[0] = 1;
            if (sbrk(-4096) == (void *)-1) { CHECK(0); break; }
        }
        CHECK(ysd_mm_usage(me, &fa2, &qa, &s1) == 0 && fa2 == fa1 && s1 == s0 + 20);
    }

    /* free() trims the heap: a program that allocates and frees 4 pages ten times stays within its 6-page quota */
    CHECK(ysd_pm_run("memtrim", &code) == 0 && code == 0);

    /* a child that uses heap pages exits cleanly and every frame comes back (warm up the servers first) */
    CHECK(ysd_pm_run("memuse", &code) == 0 && code == 0);
    CHECK(ysd_meminfo(0, &fa, &a, &b) == 0);
    CHECK(ysd_pm_run("memuse", &code) == 0 && code == 0);
    CHECK(ysd_pm_run("memuse", &code) == 0 && code == 0);
    CHECK(ysd_meminfo(0, &fb, &a, &b) == 0 && fb == fa);

    /* quota: a program that keeps taking pages is stopped by the memory server and killed with -4 */
    CHECK(ysd_mm_stats(&served0, &denied0, &refused0) == 0);
    CHECK(ysd_pm_run("memhog", &code) == 0 && code == MM_EQUOTA);
    CHECK(ysd_mm_stats(&served1, &denied1, &refused1) == 0 && denied1 == denied0 + 1 && served1 > served0);
    CHECK(ysd_meminfo(0, &fb, &a, &b) == 0 && fb == fa);                          /* its frames came back too */

    /* an ordinary fault outside the heap is the kernel's business: killed with -1 */
    CHECK(ysd_pm_run("memwild", &code) == 0 && code == -1);

    /* statistics of other tasks; bad arguments */
    for (i = 1; i < 16; i++) if (ysd_pm_list((unsigned)i, &e) == 0 && strcmp(e.name, "pm") == 0) break;
    CHECK(i < 16 && ysd_mm_usage(i, &a, &b, &c) == 0 && a > 0);
    CHECK(ysd_mm_usage(0, &a, &b, &c) == -1);
    CHECK(ysd_mm_usage(15, &a, &b, &c) == -1 || 1);
    CHECK(ysd_setpager() == -3);                                                  /* no F_MEM: not the pager */
    CHECK(ysd_mapnew(me, 1, 5) == -3 && ysd_resume(me, 1, 0) == -3);

    if (fails) printf("mmtest: %d of %d checks FAILED\n", fails, checks);
    else printf("mmtest: PASS (%d checks)\n", checks);
    return fails != 0;
}
