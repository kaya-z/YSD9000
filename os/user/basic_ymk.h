/* ============================================================
 * YSD9000_poc  os/user/basic_ymk.h
 * Version : 0.1.0
 * Date    : 2026-10-25
 * History :
 *   0.1.0  2026-10-25  Initial release.
 * ============================================================ */
/* The SORA side of basic (mk09/apps/basic/basic.c is shared with MK09; this header is included when YMK is defined): the calls of the MK09 library that
 * basic uses (write / read / open / close / gets_ / mk_ticks / utoa_) on the console server and the file system server of SORA.
 * The console of SORA is raw: gets_ does the line editing and the echo here.  The files are slots with a path and a position (the file system
 * server reads and writes at an offset). */
#ifndef BASIC_YMK_H
#define BASIC_YMK_H
#include <stdio.h>
#include <string.h>
#include "ysdos.h"
#include "types.h"

#define TICK_HZ   100                                   /* the timer of SORA: 10 ms */
#define BASIC_NAME "SORA BASIC"
#define FO_READ   1
#define FO_WRITE  2
#define FO_CREATE 4
#define FO_TRUNC  8
#define main basic_main                                 /* (a program started by the SORA shell has no arguments) */

#define NFD 2
static struct { char path[48]; unsigned long pos; int mode; } fds[NFD];

static u16 mk_ticks(void) { return (u16)ysd_ticks(); }

static u16 utoa_(u16 v, char *s, u8 base)
{
    char t[17];
    u8 n = 0, i;
    do { u8 d = (u8)(v % base); t[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10); v /= base; } while (v);
    for (i = 0; i < n; i++) s[i] = t[n - 1 - i];
    s[n] = 0;
    return n;
}

static int open(const char *name, int mode)
{
    unsigned long size;
    int type, r, i;
    for (i = 0; i < NFD; i++) if (!fds[i].mode) break;
    if (i == NFD || strlen(name) >= sizeof(fds[0].path)) return -1;
    if (mode & FO_CREATE) {
        if (ysd_fs_stat(name, &size, &type) == 0) r = (mode & FO_TRUNC) ? ysd_fs_trunc(name, 0) : 0;
        else r = ysd_fs_create(name, FS_TYPE_FILE);
    } else r = ysd_fs_stat(name, &size, &type);
    if (r < 0) return -1;
    strcpy(fds[i].path, name);
    fds[i].pos = 0;
    fds[i].mode = mode;
    return i + 3;
}

static int close(int fd) { if (fd >= 3) fds[fd - 3].mode = 0; return 0; }

static int read(int fd, void *b, int n)
{
    int r = ysd_fs_read(fds[fd - 3].path, fds[fd - 3].pos, b, (unsigned)n);
    if (r > 0) fds[fd - 3].pos += r;
    return r;
}

static int write(int fd, const void *b, int n)
{
    int i, r;
    if (fd == 1) {
        for (i = 0; i < n; i++) putchar(((const unsigned char *)b)[i]);
        ysd_flush();
        return n;
    }
    r = ysd_fs_write(fds[fd - 3].path, fds[fd - 3].pos, b, (unsigned)n);
    if (r > 0) fds[fd - 3].pos += r;
    return r;
}

/* a line from the keyboard with the echo and the editing (BS / DEL, ^U); -1 at the end of input */
static int gets_(char *buf, u16 n)
{
    u16 k = 0;
    for (;;) {
        int c = getchar();
        if (c < 0) return -1;
        if (c == '\r' || c == '\n') { putchar('\r'); putchar('\n'); ysd_flush(); buf[k] = 0; return (int)k; }
        if (c == 8 || c == 127) { if (k) { k--; putchar(8); putchar(' '); putchar(8); ysd_flush(); } continue; }
        if (c == 21) { while (k) { k--; putchar(8); putchar(' '); putchar(8); } ysd_flush(); continue; }
        if (c >= 32 && k + 1 < n) { buf[k++] = (char)c; putchar(c); ysd_flush(); }
    }
}
/* ^C stops a running program (a "Break" error); it is looked for every 64 statements.  Other keys typed meanwhile are dropped. */
static int kbd_break(void)
{
    if (ysd_kbhit() <= 0) return 0;
    return getchar() == 3;
}
#endif
