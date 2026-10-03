/* ============================================================
 * YSD9000_poc  lib/os_pm.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 * ============================================================ */
/* libos: client side of the process server (os/user/pm.c). */
#include "../os/include/ysdos.h"

static int pm_tid;

static int pm_call(int op, pm_req_t *rq, int *w1)
{
    ysd_msg_t m;
    if (!pm_tid) {
        while ((pm_tid = ysd_getsvc(SVC_PM)) == 0) ysd_sleep(1);
    }
    m.tag = op; m.w1 = (int)rq; m.w2 = m.w3 = 0;
    if (ysd_call(pm_tid, &m) < 0) return PM_ESRCH;
    if (w1) *w1 = m.w1;
    return m.tag;
}

int ysd_pm_spawn(const char *name, int prio)
{
    pm_req_t rq;
    rq.name = (unsigned)name; rq.arg = (unsigned)prio; rq.buf = rq.tid = 0;
    return pm_call(PM_SPAWN, &rq, 0);
}
int ysd_pm_run(const char *name, int *code)
{
    pm_req_t rq;
    int c = 0, st;
    rq.name = (unsigned)name; rq.arg = 1; rq.buf = rq.tid = 0;
    st = pm_call(PM_RUN, &rq, &c);
    if (st == 0 && code) *code = c;
    return st;
}
int ysd_pm_wait(int tid, int *code)
{
    pm_req_t rq;
    int c = 0, st;
    rq.name = rq.arg = rq.buf = 0; rq.tid = (unsigned)tid;
    st = pm_call(PM_WAIT, &rq, &c);
    if (st == 0 && code) *code = c;
    return st;
}
int ysd_pm_kill(int tid)
{
    pm_req_t rq;
    rq.name = rq.arg = rq.buf = 0; rq.tid = (unsigned)tid;
    return pm_call(PM_KILL, &rq, 0);
}
int ysd_pm_list(unsigned slot, pm_ent_t *ent)
{
    pm_req_t rq;
    rq.name = 0; rq.arg = slot; rq.buf = (unsigned)ent; rq.tid = 0;
    return pm_call(PM_LIST, &rq, 0);
}
int ysd_pm_shutdown(int code)
{
    pm_req_t rq;
    rq.name = rq.buf = rq.tid = 0; rq.arg = (unsigned)code;
    return pm_call(PM_SHUTDOWN, &rq, 0);
}
