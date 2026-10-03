/* ============================================================
 * YSD9000_poc  os/user/pmtest.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 * ============================================================ */
/* Process server self-test (a ROM program started from the shell).  Needs the test card (build/disk.img) with
 * /bin/sdexit (exit code 42), /bin/sdspin (long sleeper), /bin/sdpriv. */
#include <stdio.h>
#include <string.h>
#include "ysdos.h"

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("pmtest: FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static int find(const char *name, pm_ent_t *e)               /* the process list entry called `name` (tid >0) / 0 */
{
    unsigned slot;
    for (slot = 1; slot < 16; slot++) {
        int r = ysd_pm_list(slot, e);
        if (r == 0 && strcmp(e->name, name) == 0) return (int)e->tid;
        if (r == 2) break;
    }
    return 0;
}

int main(void)
{
    pm_ent_t e;
    int code, tid, t1, t2, t3, me = ysd_gettid();

    /* run = spawn + wait; the exit code comes back */
    CHECK(ysd_pm_run("sdexit", &code) == 0 && code == 42);            /* /bin/sdexit on the card */
    CHECK(ysd_pm_run("/bin/sdexit", &code) == 0 && code == 42);
    CHECK(ysd_pm_run("hello", &code) == 0 && code == 0);              /* a ROM program */
    CHECK(ysd_pm_run("HELLO", &code) == 0);                           /* names are case-insensitive */

    /* three at once, waited for in a different order */
    t1 = ysd_pm_spawn("sdexit", 1); t2 = ysd_pm_spawn("sdexit", 1); t3 = ysd_pm_spawn("sdexit", 2);
    CHECK(t1 > 0 && t2 > 0 && t3 > 0 && t1 != t2 && t2 != t3);
    CHECK(ysd_pm_wait(t3, &code) == 0 && code == 42);
    CHECK(ysd_pm_wait(t1, &code) == 0 && code == 42);
    CHECK(ysd_pm_wait(t2, &code) == 0 && code == 42);
    CHECK(ysd_pm_wait(t2, &code) == PM_ESRCH);                        /* already reaped */

    /* a long-running process: listed with name and parent, killed, exit code -2 */
    tid = ysd_pm_spawn("sdspin", 1);
    CHECK(tid > 0);
    CHECK(find("sdspin", &e) == tid && e.parent == (unsigned)me);
    CHECK(ysd_pm_kill(tid) == 0);
    CHECK(ysd_pm_wait(tid, &code) == 0 && code == -2);
    CHECK(find("sdspin", &e) == 0);

    /* alias for the 8-character ROM names; killed right away */
    tid = ysd_pm_spawn("dhrystone", 1);
    CHECK(tid > 0 && find("dhry", &e) == tid);
    CHECK(ysd_pm_kill(tid) == 0 && ysd_pm_wait(tid, &code) == 0 && code == -2);

    /* the system servers are listed and protected */
    CHECK(find("console", &e) > 0);
    CHECK(find("sdrv", &e) > 0);
    CHECK(find("fs", &e) > 0);
    CHECK(find("pm", &e) > 0);
    CHECK(find("idle", &e) == 1);
    CHECK(find("pmtest", &e) == me);
    CHECK(ysd_pm_kill(find("console", &e)) == PM_EPERM);
    CHECK(ysd_pm_kill(find("fs", &e)) == PM_EPERM);
    CHECK(ysd_pm_kill(find("pm", &e)) == PM_EPERM);
    CHECK(ysd_pm_kill(15) == PM_ESRCH);
    CHECK(ysd_pm_kill(0) == PM_ESRCH);
    CHECK(ysd_pm_wait(15, &code) == PM_ESRCH);

    /* errors */
    CHECK(ysd_pm_run("nosuchprog", &code) == PM_ENOENT);
    CHECK(ysd_pm_run("/bin/missing", &code) == PM_ENOENT);
    CHECK(ysd_pm_run("/etc/motd", &code) == -5);                       /* a data file: the kernel rejects the image */
    CHECK(ysd_pm_list(16, &e) == 2);

    /* policy: programs started here have no privileges unless the table says so; we ourselves cannot spawn */
    CHECK(ysd_spawn(3, 0, 1) == -3);
    CHECK(ysd_pm_run("sdpriv", &code) == 0 && code == 0);              /* sdpriv checks its own denials */

    if (fails) printf("pmtest: %d of %d checks FAILED\n", fails, checks);
    else printf("pmtest: PASS (%d checks)\n", checks);
    return fails != 0;
}
