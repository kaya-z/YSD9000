/* ============================================================
 * YSD9000_poc  lib/os_sys.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-03  ysd_exec, ysd_putdata, ysd_getdata.
 *   0.1.0  2026-10-04  ysd_setpm, ysd_reap, ysd_kill, ysd_shutdown.
 *   0.1.0  2026-10-04  ysd_setpager, ysd_nextfault, ysd_mapnew, ysd_resume, ysd_meminfo.
 *   0.1.0  2026-10-04  ysd_framealloc/framefree/findva/mapframe.
 *   0.1.0  2026-10-04  __lesscore.
 * ============================================================ */
/* libos: system call wrappers and console-backed stdio for C programs under YMK */
#include <stdio.h>
#include <stdlib.h>
#include "../os/include/ysdos.h"

int ysd_send(int dest, ysd_msg_t *m) { return _ipc(SYS_SEND, dest, m); }
int ysd_recv(int from, ysd_msg_t *m) { return _ipc(SYS_RECV, from, m); }
int ysd_call(int dest, ysd_msg_t *m) { return _ipc(SYS_CALL, dest, m); }
int ysd_reply(int dest, ysd_msg_t *m) { return _ipc(SYS_REPLY, dest, m); }
int ysd_replyrecv(int dest, ysd_msg_t *m) { return _ipc(SYS_REPLYRECV, dest, m); }

static int sys1(int nr, int a)
{
    ysd_msg_t m;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    return _ipc(nr, a, &m);
}
void ysd_yield(void) { sys1(SYS_YIELD, 0); }
void ysd_sleep(int ticks) { sys1(SYS_SLEEP, ticks); }
int ysd_gettid(void) { return sys1(SYS_GETTID, 0); }
int ysd_getsvc(int svc) { return sys1(SYS_GETSVC, svc); }
int ysd_setsvc(int svc) { return sys1(SYS_SETSVC, svc); }
unsigned long ysd_ticks(void)
{
    ysd_msg_t m;
    unsigned int lo;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    lo = (unsigned int)_ipc(SYS_TICKS, 0, &m);
    return ((unsigned long)(unsigned int)m.tag << 16) | lo;
}
int ysd_spawn(int prog, int flags, int prio)
{
    ysd_msg_t m;
    m.tag = flags; m.w1 = prio; m.w2 = m.w3 = 0;
    return _ipc(SYS_SPAWN, prog, &m);
}
int ysd_progname(int id, char *name)
{
    ysd_msg_t m;
    int r, i;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    r = _ipc(SYS_PROGNAME, id, &m);
    if (r < 0) return r;
    for (i = 0; i < 8; i++) {
        int w = i < 2 ? m.tag : i < 4 ? m.w1 : i < 6 ? m.w2 : m.w3;
        name[i] = (i & 1) ? (w >> 8) & 0xFF : w & 0xFF;
    }
    name[8] = 0;
    return 0;
}
int ysd_findprog(const char *name)
{
    char buf[9];
    int id, i;
    for (id = 0; ysd_progname(id, buf) == 0; id++) {
        for (i = 0; i < 8 && buf[i] && buf[i] == name[i]; i++) ;
        if ((i == 8 || (!buf[i])) && (name[i] == 0)) return id;
    }
    return -1;
}
int ysd_ps(int slot, int *state, int *prio, int *prog)
{
    ysd_msg_t m;
    int r;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    r = _ipc(SYS_PS, slot, &m);
    if (r < 0) return r;
    *state = r & 0xFF; *prio = (r >> 8) & 0xFF; *prog = m.tag;
    return 0;
}
void *sbrk(int n)
{
    ysd_msg_t m;
    int r;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    r = _ipc(SYS_SBRK, n, &m);
    if (r == -4) return (void *)-1;
    return (void *)r;
}
unsigned long ysd_cycles(void)
{
    unsigned int lo, hi;
    __asm__ volatile ("mfsr %0, cyclo\n\tmfsr %1, cychi" : "=r"(lo), "=r"(hi));
    return ((unsigned long)hi << 16) | lo;
}

int ysd_setpm(void)
{
    ysd_msg_t m;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    return _ipc(SYS_SETPM, 0, &m);
}
int ysd_reap(int *code, unsigned *tag)
{
    ysd_msg_t m;
    int tid;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    tid = _ipc(SYS_REAP, 0, &m);
    if (tid > 0) { *code = m.tag; *tag = (unsigned)m.w1; }
    return tid;
}
int ysd_kill(int tid)
{
    ysd_msg_t m;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    return _ipc(SYS_KILL, tid, &m);
}
int ysd_shutdown(int code)
{
    ysd_msg_t m;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    return _ipc(SYS_SHUTDOWN, code, &m);
}
int ysd_setpager(void)
{
    ysd_msg_t m;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    return _ipc(SYS_SETPAGER, 0, &m);
}
int ysd_nextfault(unsigned *serial, unsigned *addr, unsigned *cause, unsigned *tag)
{
    ysd_msg_t m;
    int tid;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    tid = _ipc(SYS_NEXTFAULT, 0, &m);
    if (tid > 0) { *serial = (unsigned)m.tag; *addr = (unsigned)m.w1; *cause = (unsigned)m.w2; *tag = (unsigned)m.w3; }
    return tid;
}
int ysd_mapnew(int tid, unsigned serial, unsigned vpage)
{
    ysd_msg_t m;
    m.tag = (int)serial; m.w1 = (int)vpage; m.w2 = m.w3 = 0;
    return _ipc(SYS_MAPNEW, tid, &m);
}
int ysd_resume(int tid, unsigned serial, int code)
{
    ysd_msg_t m;
    m.tag = (int)serial; m.w1 = code; m.w2 = m.w3 = 0;
    return _ipc(SYS_RESUME, tid, &m);
}
int ysd_framealloc(void)
{
    ysd_msg_t m;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    return _ipc(SYS_FRAMEALLOC, 0, &m);
}
int ysd_framefree(int ppn)
{
    ysd_msg_t m;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    return _ipc(SYS_FRAMEFREE, ppn, &m);
}
int ysd_findva(int tid, unsigned pages)
{
    ysd_msg_t m;
    m.tag = (int)pages; m.w1 = m.w2 = m.w3 = 0;
    return _ipc(SYS_FINDVA, tid, &m);
}
int ysd_mapframe(int tid, unsigned vpage, int ppn, int rw)
{
    ysd_msg_t m;
    m.tag = (int)vpage; m.w1 = ppn; m.w2 = rw; m.w3 = 0;
    return _ipc(SYS_MAPFRAME, tid, &m);
}
int ysd_meminfo(int tid, unsigned *a, unsigned *b, unsigned *c)
{
    ysd_msg_t m;
    int r;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    r = _ipc(SYS_MEMINFO, tid, &m);
    if (r >= 0) { *a = (unsigned)r; *b = (unsigned)m.tag; *c = (unsigned)m.w1; return 0; }
    return r;
}
int ysd_exec(const void *image, unsigned len, int flags, int prio, int tag)
{
    ysd_msg_t m;
    m.tag = flags; m.w1 = prio; m.w2 = (int)len; m.w3 = tag;
    return _ipc(SYS_EXEC, (int)image, &m);
}
int ysd_putdata(int to_tid, unsigned remote, const void *local, unsigned len)
{
    ysd_msg_t m;
    m.tag = (int)remote; m.w1 = (int)local; m.w2 = (int)len; m.w3 = 0;
    return _ipc(SYS_PUTDATA, to_tid, &m);
}
int ysd_getdata(int from_tid, unsigned remote, void *local, unsigned len)
{
    ysd_msg_t m;
    m.tag = (int)remote; m.w1 = (int)local; m.w2 = (int)len; m.w3 = 0;
    return _ipc(SYS_GETDATA, from_tid, &m);
}

/* ---- console ------------------------------------------------------------------------------- */
static int console_tid;
static char obuf[48];
static int olen;

static void con_call(int tag, int w1, int w2, int w3, ysd_msg_t *reply)
{
    ysd_msg_t m;
    if (!console_tid) {
        while ((console_tid = ysd_getsvc(SVC_CONSOLE)) == 0) ysd_sleep(1);
    }
    m.tag = tag; m.w1 = w1; m.w2 = w2; m.w3 = w3;
    ysd_call(console_tid, &m);
    if (reply) *reply = m;
}

void ysd_flush(void)
{
    int i = 0;
    while (i < olen) {
        int n = olen - i > 6 ? 6 : olen - i;
        int w[3], k;
        for (k = 0; k < 3; k++) {
            int lo = 2 * k < n ? (unsigned char)obuf[i + 2 * k] : 0;
            int hi = 2 * k + 1 < n ? (unsigned char)obuf[i + 2 * k + 1] : 0;
            w[k] = lo | (hi << 8);
        }
        con_call(CON_WRITE | (n << 8), w[0], w[1], w[2], 0);
        i += n;
    }
    olen = 0;
}
int putchar(int c)
{
    obuf[olen++] = c;
    if (c == '\n' || olen == sizeof obuf) ysd_flush();
    return c;
}
int getchar(void)
{
    ysd_msg_t r;
    ysd_flush();
    con_call(CON_GETC, 0, 0, 0, &r);
    return r.tag;
}
void exit(int code)
{
    ysd_msg_t m;
    ysd_flush();
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    _ipc(SYS_EXIT, code, &m);
    for (;;) ;
}
void abort(void) { exit(134); }
/* give pages at the top of the heap back to the system (free() calls this); returns 1 if they went */
int __lesscore(char *end, unsigned int n)
{
    void *cur = sbrk(0);
    if (cur != (void *)end || n == 0 || (n & 4095)) return 0;
    return sbrk(-(int)n) != (void *)-1;
}
char *__morecore(unsigned int *n)
{
    unsigned int want = (*n + 4095u) & ~4095u;
    void *p = sbrk((int)want);
    if (p == (void *)-1) { *n = 0; return 0; }
    *n = want;
    return (char *)p;
}
