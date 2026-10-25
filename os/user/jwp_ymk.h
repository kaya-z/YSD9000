/* ============================================================
 * YSD9000_poc  os/user/jwp_ymk.h
 * Version : 0.1.0
 * Date    : 2026-10-25
 * History :
 *   0.1.0  2026-10-25  Initial release.
 * ============================================================ */
/* The SORA side of jwp (mk09/apps/jwp/jwp.c, skk.c are shared with MK09; this header is included when YMK is defined):
 * the types, and the sc_ functions on the file system server (a path and an offset for every request: the "files" here are slots with a path,
 * a position and a mode).  The console of SORA is always raw (the console server hands out the bytes as they come; the screen is written
 * through putchar / write of the C library), so there is no terminal mode to set. */
#ifndef JWP_YMK_H
#define JWP_YMK_H
#include <stdio.h>
#include <string.h>
#include "ysdos.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned long u32;
typedef unsigned char uchar;

#define E_NOENT 10                 /* (FS_ENOENT is -10: jwp keeps the positive number in ioerr) */
#define NFD 4
static struct { char path[48]; unsigned long pos; int mode; } fds[NFD];        /* mode 0: free, 1: read, 2: read / write */
static int ioerr;                  /* last error code (E_*) */
static unsigned g_hi, g_lo;        /* results of sc_size */

static int sc_slot(char *name, int mode)
{
    int i;
    for (i = 0; i < NFD; i++) if (!fds[i].mode) break;
    if (i == NFD || strlen(name) >= sizeof(fds[0].path)) { ioerr = 1; return -1; }
    strcpy(fds[i].path, name);
    fds[i].pos = 0;
    fds[i].mode = mode;
    return i + 3;                  /* (0, 1, 2 are the console) */
}

static int sc_read(int path, uchar *b, int n)
{
    int r;
    if (path == 0) {               /* the keyboard: wait for one byte */
        int c = getchar();
        if (c < 0) return -1;
        b[0] = (uchar)c;
        return 1;
    }
    r = ysd_fs_read(fds[path - 3].path, fds[path - 3].pos, b, n);
    if (r < 0) { ioerr = -r; return -1; }
    fds[path - 3].pos += r;
    return r;
}

static int sc_write(int path, uchar *b, int n)
{
    int r;
    if (path == 1) {               /* the screen */
        int i;
        for (i = 0; i < n; i++) putchar(b[i]);
        return n;
    }
    r = ysd_fs_write(fds[path - 3].path, fds[path - 3].pos, b, n);
    if (r < 0) { ioerr = -r; return -1; }
    fds[path - 3].pos += r;
    return r;
}

/* mode 1: read, 2: read and write (existing file) */
static int sc_open(char *name, int mode)
{
    unsigned long size;
    int type, r = ysd_fs_stat(name, &size, &type);
    if (r < 0 || type != FS_TYPE_FILE) { ioerr = r < 0 ? -r : 2; return -1; }
    return sc_slot(name, mode);
}

static int sc_create(char *name)
{
    unsigned long size;
    int type, r;
    if (ysd_fs_stat(name, &size, &type) == 0) r = ysd_fs_trunc(name, 0);
    else r = ysd_fs_create(name, FS_TYPE_FILE);
    if (r < 0) { ioerr = -r; return -1; }
    return sc_slot(name, 2);
}

static void sc_close(int path)
{
    if (path >= 3) fds[path - 3].mode = 0;
}

static int sc_delete(char *name)
{
    int r = ysd_fs_unlink(name);
    if (r < 0) { ioerr = -r; return -1; }
    return 0;
}

/* the position hi:lo (32 bit) */
static int sc_seek(int path, unsigned hi, unsigned lo)
{
    fds[path - 3].pos = ((unsigned long)hi << 16) | lo;
    return 0;
}

/* the file size in g_hi:g_lo */
static int sc_size(int path)
{
    unsigned long size;
    int type, r = ysd_fs_stat(fds[path - 3].path, &size, &type);
    if (r < 0) { ioerr = -r; return -1; }
    g_hi = (unsigned)(size >> 16);
    g_lo = (unsigned)size;
    return 0;
}

/* number of characters waiting on the keyboard (CON_POLL of the console server) */
static int sc_ready(void)
{
    int r = ysd_kbhit();
    return r > 0 ? r : 0;
}

/* a program started by the SORA shell gets no arguments: main() is renamed and called without a file name (^O opens one) */
#define main jwp_main
#define TM_RAW 0
static int tty_getmode(u8 *mode, u8 *charset, u8 *cols, u8 *rows) { (void)mode; (void)charset; (void)cols; (void)rows; return -1; }
static int tty_setmode(u8 mode, u8 charset, u8 cols, u8 rows) { (void)mode; (void)charset; (void)cols; (void)rows; return 0; }
#endif
