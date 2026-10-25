/* ============================================================
 * YSD9000_poc  lib/os_priv.c
 * Version : 0.1.0
 * Date    : 2026-10-25
 * History :
 *   0.1.0  2026-10-25  Initial release (split from os_sys.c).
 * ============================================================ */
/* libos: the system calls of the servers and of the process / memory managers (spawn, exec, pager, frames, ...), apart from os_sys.c so that a program that
 * only talks and prints does not carry them */
#include "../os/include/ysdos.h"

int ysd_spawn(int prog, int flags, int prio)
{
    ysd_msg_t m;
    m.tag = flags; m.w1 = prio; m.w2 = m.w3 = 0;
    return _ipc(SYS_SPAWN, prog, &m);
}
int ysd_romread(unsigned page, unsigned off, void *buf, unsigned len)
{
    ysd_msg_t m;
    m.tag = (int)off; m.w1 = (int)buf; m.w2 = (int)len; m.w3 = 0;
    return _ipc(SYS_ROMREAD, (int)page, &m);
}
int ysd_taskflags(int tid)
{
    ysd_msg_t m;
    int r;
    m.tag = m.w1 = m.w2 = m.w3 = 0;
    r = _ipc(SYS_PS, tid, &m);
    return r < 0 ? r : m.w1;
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
