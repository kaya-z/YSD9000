/* ============================================================
 * YSD9000_poc  lib/os_fs.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-04  ysd_fs_prog, ysd_progname, ysd_findprog over /rom.
 * ============================================================ */
/* libos: client side of the file system service (os/user/fs.c).  Requests carry the address of an fs_req_t. */
#include "../os/include/ysdos.h"

static int fs_tid;

static int fs_call(int op, fs_req_t *rq, ysd_msg_t *reply)
{
    ysd_msg_t m;
    if (!fs_tid) {
        while ((fs_tid = ysd_getsvc(SVC_FS)) == 0) ysd_sleep(1);
    }
    m.tag = op; m.w1 = (int)rq; m.w2 = m.w3 = 0;
    if (ysd_call(fs_tid, &m) < 0) return FS_EIO;
    if (reply) *reply = m;
    return m.tag;
}

int ysd_fs_info(unsigned long *sectors)
{
    fs_req_t rq;
    ysd_msg_t r;
    int st;
    rq.path = 0; rq.off_lo = rq.off_hi = rq.buf = rq.len = rq.arg = 0;
    st = fs_call(FS_INFO, &rq, &r);
    if (st >= 0 && sectors) *sectors = ((unsigned long)(unsigned)r.w2 << 16) | (unsigned)r.w1;
    return st;
}

int ysd_fs_stat(const char *path, unsigned long *size, int *type)
{
    fs_req_t rq;
    ysd_msg_t r;
    int st;
    rq.path = (unsigned)path; rq.off_lo = rq.off_hi = rq.buf = rq.len = rq.arg = 0;
    st = fs_call(FS_STAT, &rq, &r);
    if (st >= 0) {
        if (size) *size = ((unsigned long)(unsigned)r.w2 << 16) | (unsigned)r.w1;
        if (type) *type = r.w3;
    }
    return st;
}

int ysd_fs_read(const char *path, unsigned long offset, void *buf, unsigned len)
{
    fs_req_t rq;
    rq.path = (unsigned)path; rq.off_lo = (unsigned)offset; rq.off_hi = (unsigned)(offset >> 16);
    rq.buf = (unsigned)buf; rq.len = len > 0x7FFF ? 0x7FFF : len; rq.arg = 0;
    return fs_call(FS_READ, &rq, 0);
}

int ysd_fs_readdir(const char *dir, unsigned index, fs_dirent_t *ent)
{
    fs_req_t rq;
    rq.path = (unsigned)dir; rq.off_lo = rq.off_hi = 0; rq.buf = (unsigned)ent; rq.len = sizeof *ent; rq.arg = index;
    return fs_call(FS_READDIR, &rq, 0);
}

int ysd_fs_exec(const char *path, int prio)
{
    fs_req_t rq;
    rq.path = (unsigned)path; rq.off_lo = rq.off_hi = rq.buf = rq.len = 0; rq.arg = (unsigned)prio;
    return fs_call(FS_EXEC, &rq, 0);
}

int ysd_fs_prog(const char *name)
{
    fs_req_t rq;
    rq.path = (unsigned)name; rq.off_lo = rq.off_hi = rq.buf = rq.len = rq.arg = 0;
    return fs_call(FS_PROG, &rq, 0);
}
int ysd_progname(int id, char *name)
{
    fs_dirent_t e;
    int i;
    if (ysd_fs_readdir("/rom", (unsigned)id, &e) != 0) return -1;
    for (i = 0; i < 8 && e.name[i]; i++) name[i] = e.name[i];
    name[i] = 0;
    return 0;
}
int ysd_findprog(const char *name)
{
    int id = ysd_fs_prog(name);
    return id < 0 ? -1 : id;
}
