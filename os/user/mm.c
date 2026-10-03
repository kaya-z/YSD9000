/* ============================================================
 * YSD9000_poc  os/user/mm.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 *   0.1.0  2026-10-04  Shared memory segments.
 *   0.1.0  2026-10-04  Quota against the pages held now (sbrk can shrink).
 * ============================================================ */
/* Memory server (the pager).  The kernel keeps the mechanisms: frames, page maps, forwarding of page faults.  This
 * server keeps the policy and the bookkeeping:
 *   - demand paging: the heap of an ordinary task is lazy (sbrk only moves the break); the first touch of a heap page
 *     faults, the kernel blocks the task and notifies us (TAG_FAULT); we answer with SYS_MAPNEW (a zeroed frame in the
 *     task's map) and SYS_RESUME (retry the instruction)
 *   - quotas: how many heap pages a task may be given (a table by program name, a default for the rest)
 *   - out of memory / over quota: the task is killed (exit code -4) instead of getting a frame
 *   - shared memory: named segments (frames from the kernel's SYS_FRAMEALLOC), attach/detach into a task's address space
 *     (SYS_FINDVA + SYS_MAPFRAME), removal when no live task has it attached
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
        {                                                                  /* the quota counts pages the task holds NOW (sbrk can shrink) */
            unsigned fr, res, ser;
            if (ysd_meminfo(tid, &fr, &res, &ser) < 0) continue;
            if (res >= a->quota) { st_denied++; ysd_resume(tid, serial, MM_EQUOTA); continue; }
        }
        r = ysd_mapnew(tid, serial, addr >> 12);
        if (r == 0) { a->served++; st_served++; ysd_resume(tid, serial, 0); }
        else if (r == -4) { st_refused++; ysd_resume(tid, serial, MM_EQUOTA); }       /* the pool is empty */
        else if (r != -1) ysd_resume(tid, serial, -5);                                  /* bad address: should not happen */
    }
}

/* ---- shared memory ---------------------------------------------------------------------------------------------- */
#define NSEG 8
#define SEG_PAGES 8
#define NATT 6
typedef struct {
    int used, key, removed, natt;
    unsigned pages, ppn[SEG_PAGES];
    struct { int tid; unsigned serial, vpage; } att[NATT];        /* where it is attached (serial: which incarnation of the tid) */
} seg_t;
static seg_t seg[NSEG];

static int is_live(int tid, unsigned serial)                          /* the same task is still there */
{
    unsigned a, b, c;
    return tid >= 1 && tid < NT && ysd_meminfo(tid, &a, &b, &c) == 0 && c == serial;
}
static int live_count(seg_t *s)                                       /* drops the attachments of tasks that have exited */
{
    int i, n = 0;
    for (i = 0; i < s->natt; i++) {
        if (is_live(s->att[i].tid, s->att[i].serial)) s->att[n++] = s->att[i];
    }
    s->natt = n;
    return n;
}
static void destroy(seg_t *s)
{
    unsigned i;
    for (i = 0; i < s->pages; i++) ysd_framefree((int)s->ppn[i]);
    memset(s, 0, sizeof *s);
}
static int shm_get(int key, unsigned pages, int create)
{
    int i, free_slot = -1;
    unsigned p;
    if (pages < 1 || pages > SEG_PAGES) return -5;
    for (i = 0; i < NSEG; i++) {
        if (seg[i].used && !seg[i].removed && seg[i].key == key) return pages <= seg[i].pages ? i + 1 : -5;
        if (!seg[i].used && free_slot < 0) free_slot = i;
    }
    if (!create) return MM_ENOENT;
    if (free_slot < 0) return MM_ENOMEM;
    memset(&seg[free_slot], 0, sizeof seg[0]);
    for (p = 0; p < pages; p++) {
        int ppn = ysd_framealloc();
        if (ppn < 0) {
            while (p > 0) ysd_framefree((int)seg[free_slot].ppn[--p]);
            return MM_ENOMEM;
        }
        seg[free_slot].ppn[p] = (unsigned)ppn;
    }
    seg[free_slot].used = 1; seg[free_slot].key = key; seg[free_slot].pages = pages;
    return free_slot + 1;
}
static int shm_attach(int tid, int id, int rw, unsigned *vaddr)
{
    seg_t *s;
    int base, p;
    unsigned a, b, c;
    if (id < 1 || id > NSEG || !seg[id - 1].used || seg[id - 1].removed) return MM_ENOENT;
    s = &seg[id - 1];
    live_count(s);
    if (s->natt >= NATT) return MM_ENOMEM;
    if (ysd_meminfo(tid, &a, &b, &c) < 0) return -1;
    base = ysd_findva(tid, s->pages);
    if (base < 0) return MM_ENOMEM;
    for (p = 0; p < (int)s->pages; p++) {
        if (ysd_mapframe(tid, (unsigned)(base + p), (int)s->ppn[p], rw) < 0) {
            while (--p >= 0) ysd_mapframe(tid, (unsigned)(base + p), 0, 0);
            return MM_ENOMEM;
        }
    }
    s->att[s->natt].tid = tid; s->att[s->natt].serial = c; s->att[s->natt].vpage = (unsigned)base; s->natt++;
    *vaddr = (unsigned)base << 12;
    return 0;
}
static int shm_detach(int tid, unsigned vaddr)
{
    int i, k;
    for (k = 0; k < NSEG; k++) {
        seg_t *s = &seg[k];
        if (!s->used) continue;
        live_count(s);
        for (i = 0; i < s->natt; i++) {
            if (s->att[i].tid == tid && s->att[i].vpage == (vaddr >> 12)) {
                unsigned p;
                for (p = 0; p < s->pages; p++) ysd_mapframe(tid, s->att[i].vpage + p, 0, 0);
                s->att[i] = s->att[--s->natt];
                if (s->removed && s->natt == 0) destroy(s);
                return 0;
            }
        }
    }
    return -5;
}
static int shm_remove(int id)
{
    seg_t *s;
    if (id < 1 || id > NSEG || !seg[id - 1].used || seg[id - 1].removed) return MM_ENOENT;
    s = &seg[id - 1];
    s->removed = 1;
    if (live_count(s) == 0) destroy(s);                                /* else the last detach frees it */
    return 0;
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
        case MM_SHM_GET:
            m.tag = shm_get(m.w1, (unsigned)m.w2, m.w3);
            m.w1 = m.w2 = m.w3 = 0;
            break;
        case MM_SHM_ATTACH: {
            unsigned va = 0;
            m.tag = shm_attach(from, m.w1, m.w2, &va);
            m.w1 = (int)va; m.w2 = m.w3 = 0;
            break;
        }
        case MM_SHM_DETACH:
            m.tag = shm_detach(from, (unsigned)m.w1);
            m.w1 = m.w2 = m.w3 = 0;
            break;
        case MM_SHM_REMOVE:
            m.tag = shm_remove(m.w1);
            m.w1 = m.w2 = m.w3 = 0;
            break;
        case MM_STATS:
            m.tag = 0; m.w1 = (int)st_served; m.w2 = (int)st_denied; m.w3 = (int)st_refused;
            break;
        default:
            m.tag = -5;
        }
        ysd_reply(from, &m);
    }
}
