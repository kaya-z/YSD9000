/* ============================================================
 * YSD9000_poc  lib/os_fs.c
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-25  info, readdir, exec, rename, statfs, prog, progname, findprog moved to os_fs2.c (a program links only what it uses).
 *   0.1.0  2026-10-03  Initial release.
 *   0.1.0  2026-10-04  ysd_fs_prog, ysd_progname, ysd_findprog over /rom.
 *   0.1.0  2026-10-18  ysd_fs_create/write/trunc/unlink/rename/statfs (YFS version 2).
 * ============================================================ */
/* libos: client side of the file system service (os/user/fs.c).  Requests carry the address of an fs_req_t. */
#include "../os/include/ysdos.h"

static int fs_tid;

int __fs_call(int op, fs_req_t *rq, ysd_msg_t *reply)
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

int ysd_fs_stat(const char *path, unsigned long *size, int *type)
{
    fs_req_t rq;
    ysd_msg_t r;
    int st;
    rq.path = (unsigned)path; rq.off_lo = rq.off_hi = rq.buf = rq.len = rq.arg = 0;
    st = __fs_call(FS_STAT, &rq, &r);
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
    return __fs_call(FS_READ, &rq, 0);
}

int ysd_fs_create(const char *path, int type)
{
    fs_req_t rq;
    rq.path = (unsigned)path; rq.off_lo = rq.off_hi = rq.buf = rq.len = 0; rq.arg = (unsigned)type;
    return __fs_call(FS_CREATE, &rq, 0);
}

int ysd_fs_write(const char *path, unsigned long offset, const void *buf, unsigned len)
{
    fs_req_t rq;
    rq.path = (unsigned)path; rq.off_lo = (unsigned)offset; rq.off_hi = (unsigned)(offset >> 16);
    rq.buf = (unsigned)buf; rq.len = len > 0x7FFF ? 0x7FFF : len; rq.arg = 0;
    return __fs_call(FS_WRITE, &rq, 0);
}

int ysd_fs_trunc(const char *path, unsigned long size)
{
    fs_req_t rq;
    rq.path = (unsigned)path; rq.off_lo = (unsigned)size; rq.off_hi = (unsigned)(size >> 16); rq.buf = rq.len = rq.arg = 0;
    return __fs_call(FS_TRUNC, &rq, 0);
}

int ysd_fs_unlink(const char *path)
{
    fs_req_t rq;
    rq.path = (unsigned)path; rq.off_lo = rq.off_hi = rq.buf = rq.len = rq.arg = 0;
    return __fs_call(FS_UNLINK, &rq, 0);
}

