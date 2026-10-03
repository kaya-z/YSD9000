/* ============================================================
 * YSD9000_poc  lib/os_mm.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 *   0.1.0  2026-10-04  ysd_shm_*.
 * ============================================================ */
/* libos: client side of the memory server (os/user/mm.c). */
#include "../os/include/ysdos.h"

static int mm_tid;

static int mm_call(int op, int arg, ysd_msg_t *r)
{
    ysd_msg_t m;
    if (!mm_tid) {
        while ((mm_tid = ysd_getsvc(SVC_MM)) == 0) ysd_sleep(1);
    }
    m.tag = op; m.w1 = arg; m.w2 = m.w3 = 0;
    if (ysd_call(mm_tid, &m) < 0) return -1;
    *r = m;
    return m.tag;
}

int ysd_mm_info(unsigned *freef, unsigned *total, unsigned *reserved)
{
    ysd_msg_t r;
    int st = mm_call(MM_INFO, 0, &r);
    if (st == 0) { *freef = (unsigned)r.w1; *total = (unsigned)r.w2; *reserved = (unsigned)r.w3; }
    return st;
}
int ysd_mm_usage(int tid, unsigned *frames, unsigned *quota, unsigned *served)
{
    ysd_msg_t r;
    int st = mm_call(MM_USAGE, tid, &r);
    if (st == 0) { *frames = (unsigned)r.w1; *quota = (unsigned)r.w2; *served = (unsigned)r.w3; }
    return st;
}
int ysd_mm_stats(unsigned *served, unsigned *denied, unsigned *refused)
{
    ysd_msg_t r;
    int st = mm_call(MM_STATS, 0, &r);
    if (st == 0) { *served = (unsigned)r.w1; *denied = (unsigned)r.w2; *refused = (unsigned)r.w3; }
    return st;
}

int ysd_shm_get(int key, unsigned pages, int create)
{
    ysd_msg_t m;
    if (!mm_tid) {
        while ((mm_tid = ysd_getsvc(SVC_MM)) == 0) ysd_sleep(1);
    }
    m.tag = MM_SHM_GET; m.w1 = key; m.w2 = (int)pages; m.w3 = create;
    if (ysd_call(mm_tid, &m) < 0) return -1;
    return m.tag;
}
void *ysd_shm_attach(int id, int rw)
{
    ysd_msg_t r;
    int st;
    if (!mm_tid) {
        while ((mm_tid = ysd_getsvc(SVC_MM)) == 0) ysd_sleep(1);
    }
    r.tag = MM_SHM_ATTACH; r.w1 = id; r.w2 = rw; r.w3 = 0;
    st = ysd_call(mm_tid, &r) < 0 ? -1 : r.tag;
    return st == 0 ? (void *)(unsigned)r.w1 : (void *)0;
}
int ysd_shm_detach(void *p)
{
    int st;
    ysd_msg_t m;
    if (!mm_tid) {
        while ((mm_tid = ysd_getsvc(SVC_MM)) == 0) ysd_sleep(1);
    }
    m.tag = MM_SHM_DETACH; m.w1 = (int)p; m.w2 = m.w3 = 0;
    st = ysd_call(mm_tid, &m) < 0 ? -1 : m.tag;
    return st;
}
int ysd_shm_remove(int id)
{
    ysd_msg_t m;
    if (!mm_tid) {
        while ((mm_tid = ysd_getsvc(SVC_MM)) == 0) ysd_sleep(1);
    }
    m.tag = MM_SHM_REMOVE; m.w1 = id; m.w2 = m.w3 = 0;
    return ysd_call(mm_tid, &m) < 0 ? -1 : m.tag;
}
