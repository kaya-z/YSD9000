/* ============================================================
 * YSD9000_poc  lib/os_fs2.c
 * Version : 0.1.0
 * Date    : 2026-10-25
 * History :
 *   0.1.0  2026-10-25  Initial release (split from os_fs.c).
 * ============================================================ */
/* libos: the less used calls of the file system service (os/user/fs.c); the core (stat, read, write, create, trunc, unlink) is in os_fs.c */
#include "../os/include/ysdos.h"

extern int __fs_call(int op, fs_req_t *rq, ysd_msg_t *reply);

int ysd_fs_info(unsigned long *sectors)
{
    fs_req_t rq;
    ysd_msg_t r;
    int st;
    rq.path = 0; rq.off_lo = rq.off_hi = rq.buf = rq.len = rq.arg = 0;
    st = __fs_call(FS_INFO, &rq, &r);
    if (st >= 0 && sectors) *sectors = ((unsigned long)(unsigned)r.w2 << 16) | (unsigned)r.w1;
    return st;
}

int ysd_fs_readdir(const char *dir, unsigned index, fs_dirent_t *ent)
{
    fs_req_t rq;
    rq.path = (unsigned)dir; rq.off_lo = rq.off_hi = 0; rq.buf = (unsigned)ent; rq.len = sizeof *ent; rq.arg = index;
    return __fs_call(FS_READDIR, &rq, 0);
}

int ysd_fs_exec(const char *path, int prio)
{
    fs_req_t rq;
    rq.path = (unsigned)path; rq.off_lo = rq.off_hi = rq.buf = rq.len = 0; rq.arg = (unsigned)prio;
    return __fs_call(FS_EXEC, &rq, 0);
}

int ysd_fs_rename(const char *from, const char *to)
{
    fs_req_t rq;
    rq.path = (unsigned)from; rq.off_lo = rq.off_hi = 0; rq.buf = (unsigned)to; rq.len = rq.arg = 0;
    return __fs_call(FS_RENAME, &rq, 0);
}

int ysd_fs_statfs(unsigned long *total, unsigned long *free_sectors, int *writable)
{
    fs_req_t rq;
    unsigned w[6];
    int st;
    rq.path = 0; rq.off_lo = rq.off_hi = rq.len = rq.arg = 0; rq.buf = (unsigned)w;
    st = __fs_call(FS_STATFS, &rq, 0);
    if (st >= 0) {
        if (total) *total = ((unsigned long)w[1] << 16) | w[0];
        if (free_sectors) *free_sectors = ((unsigned long)w[3] << 16) | w[2];
        if (writable) *writable = w[4] & 1;
    }
    return st;
}

int ysd_fs_prog(const char *name)
{
    fs_req_t rq;
    rq.path = (unsigned)name; rq.off_lo = rq.off_hi = rq.buf = rq.len = rq.arg = 0;
    return __fs_call(FS_PROG, &rq, 0);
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
