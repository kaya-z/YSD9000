/* ============================================================
 * YSD9000_poc  lib/os_sys.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-25  ysd_kbhit (CON_POLL).
 *   0.1.0  2026-10-25  The privileged and server calls moved to os_priv.c (a program links only what it uses).
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-03  ysd_exec, ysd_putdata, ysd_getdata.
 *   0.1.0  2026-10-04  ysd_setpm, ysd_reap, ysd_kill, ysd_shutdown.
 *   0.1.0  2026-10-04  ysd_setpager, ysd_nextfault, ysd_mapnew, ysd_resume, ysd_meminfo.
 *   0.1.0  2026-10-04  ysd_framealloc/framefree/findva/mapframe.
 *   0.1.0  2026-10-04  __lesscore.
 *   0.1.0  2026-10-04  ysd_romread, ysd_taskflags (progname/findprog moved to os_fs.c).
 * ============================================================ */
/* libos: system call wrappers and console-backed stdio for C programs under SORA */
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
int ysd_kbhit(void)
{
    ysd_msg_t r;
    ysd_flush();
    con_call(CON_POLL, 0, 0, 0, &r);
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
