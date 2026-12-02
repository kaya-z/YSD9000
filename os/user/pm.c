/* ============================================================
 * YSD9000_poc  os/user/pm.c
 * Version : 0.1.0
 * Date    : 2026-10-04
 * History :
 *   0.1.0  2026-10-04  Initial release.
 *   0.1.0  2026-10-04  ipcdrv needs no SPAWN right any more.
 *   0.1.0  2026-10-26  A program from the card is read here (ysd_fs_read) and started with SYS_EXEC: the heap of this server is big (36 KB; the file system server's is 24 KB).
 * ============================================================ */
/* Process server.  The kernel keeps the mechanisms (create a task from the ROM archive or from an image, kill, the
 * scheduler); this server keeps everything else about processes:
 *   - names: a program is a ROM program (looked up by name) or an executable on the SD card (/bin/<name> or a path)
 *   - policy: which privileges a started program gets (a table here, not the caller's choice)
 *   - the process table: name, parent, state, exit code
 *   - wait: PM_RUN / PM_WAIT replies are deferred until the kernel reports the exit (SYS_REAP after a TAG_EXIT message)
 *   - kill: only applications started through this server; the system servers are protected
 *   - the process list for `ps`, and shutdown.
 * Needs F_SPAWN (and F_EXEC to hand it on to the shell).  Protocol: os/include/ysdos.h, docs/PM.md. */
#include <string.h>
#include "ysdos.h"

#define NT 16
#define NAME_MAX 64

typedef struct { int state; int parent; int waiter; int code; char name[12]; } proc_t;   /* state: 0 free, 1 running, 2 exited */
static proc_t tab[NT];

static const struct { const char *name; unsigned flags; } policy[] = {       /* privileges of programs started here */
    { "shell", F_EXEC },        /* the shell compiles Forth into its data pages */
    { "fstest", F_SPAWN },      /* the file system test also exercises SYS_EXEC directly */
    { 0, 0 }
};
static const struct { const char *name; unsigned flags; } sd_policy[] = {    /* privileges of programs from the card, by the file name (the last component of the path) */
    { "digits", F_NPU },        /* the NPU demos: the NPU window only */
    { "lm", F_NPU },
    { "seiyuu", F_NPU | F_MEM },   /* the same program as ask, the voice actors */
    { "ask", F_NPU | F_MEM },   /* ask: the weights are in RAM frames (SYS_FRAMEALLOC / SYS_MAPFRAME) and the NPU streams them by DMA */
    { "cube", F_GPU },          /* the GPU demo: the GPU window */
    { 0, 0 }
};
static const char *alias[][2] = { { "dhrystone", "dhry" }, { 0, 0 } };      /* ROM program names are at most 8 characters */

static int get_cstr(int from, unsigned addr, char *dst, unsigned max)
{
    unsigned got = 0;
    while (got < max) {
        unsigned n = 4096 - (addr & 4095), i;
        if (n > max - got) n = max - got;
        if (ysd_getdata(from, addr, dst + got, n) < 0) return -1;
        for (i = 0; i < n; i++) if (dst[got + i] == 0) return 0;
        got += n; addr += n;
    }
    return -1;
}

static void set_name(proc_t *p, const char *s)
{
    int i;
    for (i = 0; i < 11 && s[i]; i++) p->name[i] = s[i];
    p->name[i] = 0;
}

#define EXEC_MAX 0x8E00UL           /* the largest program image: the heap of this server (0x4000 - 0xD000) */

static void give_back(unsigned n)                               /* the heap goes back to where it was */
{
    while (n) { unsigned k = n > 0x4000u ? 0x4000u : n; sbrk(-(int)k); n -= k; }
}

/* an executable of the card: read into the heap (the file system server has a smaller one) and handed to the kernel */
static int load_exec(const char *path, int prio)
{
    unsigned long size, off = 0;
    int type, r, tid;
    unsigned nbuf, got;
    unsigned char *buf;
    r = ysd_fs_stat(path, &size, &type);
    if (r < 0) return r;
    if (type != FS_TYPE_FILE) return FS_ENOTDIR;
    if (size < 16 || size > EXEC_MAX) return FS_EBIG;
    nbuf = ((unsigned)size + 1u) & ~1u;
    buf = (unsigned char *)sbrk(0);
    for (got = 0; got < nbuf; ) {                                   /* (sbrk takes an int: pieces of 16 KB at the most) */
        unsigned n = nbuf - got > 0x4000u ? 0x4000u : nbuf - got;
        if (sbrk((int)n) == (void *)-1) { give_back(got); return FS_EBIG; }
        got += n;
    }
    while (off < size) {
        unsigned n = size - off > 0x4000UL ? 0x4000u : (unsigned)(size - off);
        r = ysd_fs_read(path, off, buf + (unsigned)off, n);
        if (r <= 0) { give_back(nbuf); return r < 0 ? r : FS_EIO; }
        off += (unsigned long)r;
    }
    {
        unsigned fl = 0;
        const char *base = path, *q;
        int i;
        for (q = path; *q; q++) if (*q == '/') base = q + 1;
        for (i = 0; sd_policy[i].name; i++) if (!strcmp(base, sd_policy[i].name)) fl = sd_policy[i].flags;
        tid = ysd_exec(buf, (unsigned)size, (int)fl, prio, 0x8000);        /* flags 0 unless the name is in sd_policy: programs from the card get no privileges */
    }
    give_back(nbuf);
    return tid;
}

static int do_spawn(int from, const char *name, int prio)
{
    char lname[NAME_MAX], path[NAME_MAX + 8];
    const char *base;
    int id = -1, tid, i;
    unsigned flags = 0;
    for (i = 0; i < NAME_MAX - 1 && name[i]; i++) lname[i] = (name[i] >= 'A' && name[i] <= 'Z') ? name[i] + 32 : name[i];
    lname[i] = 0;
    prio = prio == 2 ? P_LOW : P_NORMAL;
    if (!strchr(lname, '/')) {
        for (i = 0; alias[i][0]; i++) if (!strcmp(lname, alias[i][0])) { strcpy(lname, alias[i][1]); break; }
        id = ysd_findprog(lname);
    }
    if (id >= 0) {                                          /* a ROM program */
        for (i = 0; policy[i].name; i++) if (!strcmp(lname, policy[i].name)) flags = policy[i].flags;
        tid = ysd_spawn(id, (int)flags, prio);
        base = lname;
    } else {                                                /* an executable on the SD card */
        if (strchr(name, '/')) strcpy(path, name);
        else { strcpy(path, "/bin/"); strcat(path, name); }
        tid = strncmp(path, "/rom/", 5) ? load_exec(path, prio) : ysd_fs_exec(path, prio);     /* (a ROM program by its path: the file system server starts it in place) */
        if (tid == FS_ENOENT || tid == FS_ENOFS || tid == FS_EIO || tid == FS_ENOTDIR) tid = PM_ENOENT;
        base = strrchr(path, '/');
        base = base ? base + 1 : path;
    }
    if (tid > 0 && tid < NT) {
        memset(&tab[tid], 0, sizeof tab[tid]);
        tab[tid].state = 1; tab[tid].parent = from;
        set_name(&tab[tid], base);
    }
    return tid;
}

static void reply(int to, int tag, int w1)
{
    ysd_msg_t m;
    m.tag = tag; m.w1 = w1; m.w2 = m.w3 = 0;
    ysd_reply(to, &m);
}

static void reap_all(void)                                  /* kernel exit records -> table, wake the waiters */
{
    int tid, code;
    unsigned tag;
    while ((tid = ysd_reap(&code, &tag)) > 0) {
        if (tid >= NT || tab[tid].state != 1) continue;     /* not started through this server */
        tab[tid].state = 2; tab[tid].code = code;
        if (tab[tid].waiter) {
            reply(tab[tid].waiter, 0, code);
            tab[tid].state = 0; tab[tid].waiter = 0;
        }
    }
}

static void do_list(int from, pm_req_t *rq)
{
    pm_ent_t e;
    int st, pr, prog, slot = (int)rq->arg;
    if (slot < 1 || slot >= NT) { reply(from, 2, 0); return; }
    if (ysd_ps(slot, &st, &pr, &prog) < 0 || st == 0) { reply(from, 1, 0); return; }
    memset(&e, 0, sizeof e);
    e.tid = (unsigned)slot; e.state = (unsigned)st; e.prio = (unsigned)pr;
    e.parent = tab[slot].state ? (unsigned)tab[slot].parent : 0;
    if (slot == 1) strcpy(e.name, "idle");
    else if (tab[slot].state) strcpy(e.name, tab[slot].name);
    else if ((unsigned)prog & 0x8000u) strcpy(e.name, "(sd)");
    else {
        char buf[9];
        int i;
        if (ysd_progname(prog, buf) == 0) for (i = 0; i < 11 && buf[i]; i++) e.name[i] = buf[i];
    }
    reply(from, ysd_putdata(from, rq->buf, &e, sizeof e) < 0 ? -5 : 0, 0);
}

int main(void)
{
    ysd_msg_t m;
    int from;
    ysd_setpm();                                            /* exit notifications come to us */
    ysd_setsvc(SVC_PM);
    for (;;) {
        pm_req_t rq;
        char name[NAME_MAX];
        int tid;
        from = ysd_recv(YSD_ANY, &m);
        if (from == 0) { reap_all(); continue; }            /* a TAG_EXIT message from the kernel */
        if (ysd_getdata(from, (unsigned)m.w1, &rq, sizeof rq) < 0) { reply(from, -5, 0); continue; }
        switch (m.tag) {
        case PM_SPAWN:
        case PM_RUN:
            if (get_cstr(from, rq.name, name, sizeof name) < 0) { reply(from, PM_ENOENT, 0); break; }
            tid = do_spawn(from, name, (int)rq.arg);
            if (m.tag == PM_SPAWN || tid <= 0) reply(from, tid, 0);
            else tab[tid].waiter = from;                    /* PM_RUN: the reply comes when the program exits */
            break;
        case PM_WAIT:
            tid = (int)rq.tid;
            if (tid < 1 || tid >= NT || tab[tid].state == 0) reply(from, PM_ESRCH, 0);
            else if (tab[tid].state == 2) { reply(from, 0, tab[tid].code); tab[tid].state = 0; }
            else if (tab[tid].waiter) reply(from, PM_EPERM, 0);
            else tab[tid].waiter = from;
            break;
        case PM_KILL:
            tid = (int)rq.tid;
            if (tid < 1 || tid >= NT) reply(from, PM_ESRCH, 0);
            else if (tab[tid].state != 1) {
                int st, pr, pg;
                reply(from, (ysd_ps(tid, &st, &pr, &pg) == 0 && st != 0) ? PM_EPERM : PM_ESRCH, 0);   /* alive: a system server */
            } else reply(from, ysd_kill(tid), 0);
            break;
        case PM_LIST:
            do_list(from, &rq);
            break;
        case PM_SHUTDOWN:
            reply(from, ysd_shutdown((int)rq.arg), 0);
            break;
        default:
            reply(from, -5, 0);
        }
    }
}
