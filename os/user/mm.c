/* ============================================================
 * YSD9000_poc  os/user/mm.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 * ============================================================ */
/* Memory server (the pager).  The kernel keeps the mechanisms: frames, page maps, forwarding of page faults.  This
 * server keeps the policy and the bookkeeping:
 *   - demand paging: the heap of an ordinary task is lazy (sbrk only moves the break); the first touch of a heap page
 *     faults, the kernel blocks the task and notifies us (TAG_FAULT); we answer with SYS_MAPNEW (a zeroed frame in the
 *     task's map) and SYS_RESUME (retry the instruction)
 *   - quotas: how many heap pages a task may be given (a table by program name, a default for the rest)
 *   - out of memory / over quota: the task is killed (exit code -4) instead of getting a frame
 *   - statistics for `free`: system totals, per-task usage.
 * Needs F_MEM (and F_SPAWN): it registers as the pager (SYS_SETPAGER) and its own heap is never lazy.
 * Protocol: os/include/ysdos.h, docs/MM.md. */
#include <string.h>
#include "ysdos.h"

#define NT 16

typedef struct { unsigned serial, quota, served; } acct_t;           /* per task slot; the serial tells incarnations apart */
static acct_t acct[NT];
static unsigned st_served, st_denied, st_refused;

static const struct { const char *name; unsigned pages; } quota_tab[] = {   /* heap pages (4 KB) a program may be given */
    { "console", 1 }, { "sdrv", 1 }, { "pm", 2 }, { "fs", 9 }, { "shell", 4 }, { 0, 0 }
};
#define QUOTA_DEFAULT 6                                               /* 24 KB for everything else: the whole address space is 64 KB */

static unsigned quota_for(unsigned tag)
{
    char name[9];
    int i;
    if (!(tag & 0x8000u) && ysd_progname((int)tag, name) == 0)
        for (i = 0; quota_tab[i].name; i++) if (!strcmp(name, quota_tab[i].name)) return quota_tab[i].pages;
    return QUOTA_DEFAULT;
}

static void serve_faults(void)
{
    int tid;
    unsigned serial, addr, cause, tag;
    while ((tid = ysd_nextfault(&serial, &addr, &cause, &tag)) > 0) {
        acct_t *a;
        int r;
        if (tid >= NT) { ysd_resume(tid, serial, MM_EQUOTA); continue; }
        a = &acct[tid];
        if (a->serial != serial) { a->serial = serial; a->served = 0; a->quota = quota_for(tag); }   /* a new task in this slot */
        if (a->served >= a->quota) { st_denied++; ysd_resume(tid, serial, MM_EQUOTA); continue; }
        r = ysd_mapnew(tid, serial, addr >> 12);
        if (r == 0) { a->served++; st_served++; ysd_resume(tid, serial, 0); }
        else if (r == -4) { st_refused++; ysd_resume(tid, serial, MM_EQUOTA); }       /* the pool is empty */
        else if (r != -1) ysd_resume(tid, serial, -5);                                  /* bad address: should not happen */
    }
}

int main(void)
{
    ysd_msg_t m;
    int from;
    ysd_setpager();
    ysd_setsvc(SVC_MM);
    for (;;) {
        unsigned a, b, c;
        from = ysd_recv(YSD_ANY, &m);
        if (from == 0) { serve_faults(); continue; }                      /* TAG_FAULT from the kernel */
        switch (m.tag) {
        case MM_INFO:
            if (ysd_meminfo(0, &a, &b, &c) < 0) { m.tag = -1; break; }
            m.tag = 0; m.w1 = (int)a; m.w2 = (int)b; m.w3 = (int)c;
            break;
        case MM_USAGE: {
            int tid = m.w1;
            int st, pr, prog;
            if (tid < 1 || tid >= NT || ysd_meminfo(tid, &a, &b, &c) < 0 || ysd_ps(tid, &st, &pr, &prog) < 0) { m.tag = -1; break; }
            m.tag = 0; m.w1 = (int)a;
            m.w2 = (int)quota_for((unsigned)prog);
            m.w3 = acct[tid].serial == c ? (int)acct[tid].served : 0;
            break;
        }
        case MM_STATS:
            m.tag = 0; m.w1 = (int)st_served; m.w2 = (int)st_denied; m.w3 = (int)st_refused;
            break;
        default:
            m.tag = -5;
        }
        ysd_reply(from, &m);
    }
}
