/* SPDX-License-Identifier: MIT */
/* ============================================================
 * YSD9000_poc  bench/osbhal.h
 * Version : 0.1.0
 * Date    : 2026-12-24
 * History :
 *   0.1.0  2026-12-24  Initial release (osbench 1.0).
 * ============================================================ */
/* osbench: everything that differs between SORA and MK09.  The programs (osbench.c, osbsrv.c, osbnop.c) use only what is defined here, so that both
 * systems do the same work.  SORA: built with -DOS_USER (Makefile); MK09: mk09/apps/osb*.c define OSB_MK09 and include the programs. */
#ifndef OSBHAL_H
#define OSBHAL_H

#define OP_ECHO 1               /* a -> a + 1, b -> b ^ 0x5555 */
#define OP_GET  2               /* the server copies c bytes at b out of the client's memory */
#define OP_PUT  3               /* the server copies c bytes to b in the client's memory */
#define OP_QUIT 4
#define XFER    512             /* bytes of a bulk transfer (a sector) */

#ifdef OSB_MK09
#include "types.h"
#include "mk09.h"
#include "mklib.h"
#include "mkstr.h"
#define OS_NAME "MK09"
#define HZ      TICK_HZ
typedef msg_t osb_msg;
#define M_OP(m) ((m).op)
#define M_A(m)  ((m).a)
#define M_B(m)  ((m).b)
#define M_C(m)  ((m).c)
#define os_flush()        fflush()
#define os_sleep(t)       mk_sleep(t)
#define os_self()         mk_self()
#define os_yield()        mk_yield()
#define os_call(t, m)     (mk_call((u8)(t), (m)) != E_OK)
#define os_callget(t, m)  (mk_callg((u8)(t), (m), GR_READ) != E_OK)
#define os_callput(t, m)  (mk_callg((u8)(t), (m), GR_WRITE) != E_OK)
#define os_get(t, m, p)   mk_copyfrom((u8)(t), 0, (p), (m)->c)
#define os_put(t, m, p)   mk_copyto((u8)(t), 0, (p), (m)->c)
static int os_recv(osb_msg *m) { while (mk_recv(TID_ANY, m) || m->src == TID_HW) ; return m->src; }
static int os_replyrecv(int to, osb_msg *m)
{
    if (mk_replyrecv((u8)to, m, m) || m->src == TID_HW) return os_recv(m);
    return m->src;
}
static int os_start(const char *name)                       /* start a program of /bin; its task id, or < 0 */
{
    char b[20];
    u16 n;
    strcpy(b, "/bin/"); strcat(b, name); strcat(b, ".mx");
    n = (u16)strlen(b) + 1;
    b[n] = 0;
    return spawn_bg(b, n + 1, 0xFF, 0xFF);
}
static int os_run(const char *name)                         /* run it and wait for its end; its exit code, or < 0 */
{
    char b[20];
    u16 n;
    strcpy(b, "/bin/"); strcat(b, name); strcat(b, ".mx");
    n = (u16)strlen(b) + 1;
    b[n] = 0;
    return spawn(b, n + 1, 0xFF, 0xFF);
}
static int os_create(const char *p) { int f = open(p, FO_WRITE | FO_CREATE | FO_EXCL); return f < 0 ? f : close(f); }
static int os_unlink(const char *p) { return unlink(p); }
#define os_sync() sync()
/* n bytes to / from the file in pieces; 0 = all of them */
static int os_fwrite(const char *p, unsigned char *b, unsigned n, unsigned piece)
{
    unsigned o;
    int f = open(p, FO_WRITE), bad = 0;
    if (f < 0) return f;
    for (o = 0; o < n && !bad; o += piece) bad = write(f, b + o, piece) != (int)piece;
    return close(f) || bad;
}
static int os_fread(const char *p, unsigned char *b, unsigned n, unsigned piece)
{
    unsigned o;
    int f = open(p, FO_READ), bad = 0;
    if (f < 0) return f;
    for (o = 0; o < n && !bad; o += piece) bad = read(f, b + o, piece) != (int)piece;
    return close(f) || bad;
}

#else                                                       /* ---- SORA ---- */
#include <stdio.h>
#include <string.h>
#include "ysdos.h"
#define OS_NAME "SORA"
#define HZ      100
typedef ysd_msg_t osb_msg;
#define M_OP(m) ((m).tag)
#define M_A(m)  ((m).w1)
#define M_B(m)  ((m).w2)
#define M_C(m)  ((m).w3)
#define os_flush()        ysd_flush()
#define os_sleep(t)       ysd_sleep(t)
#define os_self()         ysd_gettid()
#define os_yield()        ysd_yield()
#define os_call(t, m)     (ysd_call((t), (m)) < 0)
#define os_callget        os_call
#define os_callput        os_call
#define os_get(t, m, p)   (ysd_getdata((t), (unsigned)(m)->w2, (p), (unsigned)(m)->w3) < 0)
#define os_put(t, m, p)   (ysd_putdata((t), (unsigned)(m)->w2, (p), (unsigned)(m)->w3) < 0)
static int os_recv(osb_msg *m) { int t; while ((t = ysd_recv(YSD_ANY, m)) <= 0) ; return t; }
static int os_replyrecv(int to, osb_msg *m) { int t = ysd_replyrecv(to, m); return t > 0 ? t : os_recv(m); }
static int os_start(const char *name) { return ysd_pm_spawn(name, P_NORMAL); }
static int os_run(const char *name) { int c = 0, r = ysd_pm_run(name, &c); return r < 0 ? r : c; }
static int os_create(const char *p) { return ysd_fs_create(p, FS_TYPE_FILE); }
static int os_unlink(const char *p) { return ysd_fs_unlink(p); }
#define os_sync() 0                                         /* (the file system server writes at once) */
static int os_fwrite(const char *p, unsigned char *b, unsigned n, unsigned piece)
{
    unsigned o;
    for (o = 0; o < n; o += piece) if (ysd_fs_write(p, (unsigned long)o, b + o, piece) != (int)piece) return 1;
    return 0;
}
static int os_fread(const char *p, unsigned char *b, unsigned n, unsigned piece)
{
    unsigned o;
    for (o = 0; o < n; o += piece) if (ysd_fs_read(p, (unsigned long)o, b + o, piece) != (int)piece) return 1;
    return 0;
}
#endif

/* the 32 bit clock counter of the CPU (a program may read it; docs/ISA.md, CYCLO / CYCHI) */
static unsigned long os_clocks(void)
{
    unsigned lo, hi;
    __asm__ volatile ("mfsr %0, cyclo\n\tmfsr %1, cychi" : "=r"(lo), "=r"(hi));
    return ((unsigned long)hi << 16) | lo;
}
#endif
