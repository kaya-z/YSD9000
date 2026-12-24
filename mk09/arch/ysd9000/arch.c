/* SPDX-License-Identifier: MIT */
/* arch.c - YSD9000_poc: frames, address spaces (the user map of every task), copying between tasks */
#include "types.h"
#include "mk09.h"
#include "arch.h"
#include "bsp.h"
#include "memmap.h"

struct frame ctx[NTASK];
u16 kstack[256];                  /* (word aligned: the stack pointer starts at its end) */

static u8 space[NTASK][16];             /* the frame of every page of a task (0 = none) */
static u8 owned[NTASK][16];             /* the frame came from the pool: give it back at the end */
static u8 io_ok[NTASK];                 /* the I/O page is mapped for this task */
static u8 top[NTASK];                   /* the highest page of a task (settop) */
static u8 pool[POOL_N];                 /* 1 = frame in use */
static u8 bounce[512];                  /* between two tasks */

#define WIN             ((u8 *)((u16)WIN_PAGE << 12))
#define PE_RWX          0xE000u
#define PE_RW           0xC000u
#define IO_FRAME        0xFFu

extern u8 idle_code[], idle_code_end[]; /* entry.s */

static void win(u8 frame)
{
    arch_mapw(16 + WIN_PAGE, PE_RW | frame);
}

static void kcopy(u8 *d, const u8 *s, u16 n)
{
    if (!(((u16)d | (u16)s | n) & 1)) {
        u16 *dw = (u16 *)d;
        const u16 *sw = (const u16 *)s;
        n >>= 1;
        while (n--) *dw++ = *sw++;
    } else {
        while (n--) *d++ = *s++;
    }
}

static void settop(u8 tid)
{
    u8 p = 14;
    while (p && !space[tid][p]) p--;
    top[tid] = p;
}

static u8 pool_alloc(void)
{
    u8 i;
    for (i = 0; i < POOL_N; i++)
        if (!pool[i]) { pool[i] = 1; return (u8)(POOL_BASE + i); }
    return 0;
}

u16 arch_frame_init(u8 tid, u16 top, u16 entry, u16 arg)
{
    struct frame *f = &ctx[tid];
    u8 i;
    f->usp = top;
    for (i = 0; i < 15; i++) f->r[i] = 0;
    f->r[2] = arg;
    f->pc = entry;
    f->psw = PSW_USER | PSW_IE;
    return (u16)f;
}

/* ---- the memory of a task ---------------------------------------------------------------------------------- */
static void ucopy(u8 tid, u16 uaddr, u8 *k, u16 n, u8 to_user)
{
    while (n) {
        u16 off = uaddr & 0xFFF;
        u16 c = 4096 - off;
        u8 fr = space[tid][uaddr >> 12];
        if (c > n) c = n;
        if (!fr) return;                        /* cannot happen: the kernel checked the region */
        win(fr);
        if (to_user) kcopy(WIN + off, k, c);
        else kcopy(k, WIN + off, c);
        uaddr += c;
        k += c;
        n -= c;
    }
}

u16 arch_a5run(u8 tid, u16 lo, u16 hi, u16 *endoff)
{
    u16 a = lo, run = 0, best = 0, bestend = 0;
    while (a < hi) {
        u16 off = a & 0xFFF, c = 4096 - off, i;
        u8 fr = space[tid][a >> 12];
        const u8 *p;
        if (c > hi - a) c = hi - a;
        if (!fr) { run = 0; a += c; continue; }
        win(fr);
        p = WIN + off;
        for (i = 0; i < c; i++) {
            if (p[i] == 0xA5) {
                run++;
                if (run > best) { best = run; bestend = (a - lo) + i + 1; }
            } else run = 0;
        }
        a += c;
    }
    *endoff = bestend;
    return best;
}

static void msgcopy(u8 tid, u16 uaddr, u16 *k, u8 to_user)
{
    u8 fr = space[tid][uaddr >> 12];
    if ((uaddr & 1) || (uaddr & 0xFFF) > 4096 - MSG_SIZE || !fr) { ucopy(tid, uaddr, (u8 *)k, MSG_SIZE, to_user); return; }
    {
        u16 *u = (u16 *)(WIN + (uaddr & 0xFFF)), *d = to_user ? u : k, *sr = to_user ? k : u;
        win(fr);
        d[0] = sr[0]; d[1] = sr[1]; d[2] = sr[2]; d[3] = sr[3]; d[4] = sr[4];        /* MSG_SIZE = 10 */
    }
}
void arch_msg_from_user(u8 tid, void *kdst, u16 uaddr) { msgcopy(tid, uaddr, (u16 *)kdst, 0); }
void arch_msg_to_user(u8 tid, u16 uaddr, const void *ksrc) { msgcopy(tid, uaddr, (u16 *)ksrc, 1); }

void arch_from_user(u8 tid, void *kdst, u16 uaddr, u16 n)
{
    ucopy(tid, uaddr, (u8 *)kdst, n, 0);
}

void arch_to_user(u8 tid, u16 uaddr, const void *ksrc, u16 n)
{
    ucopy(tid, uaddr, (u8 *)ksrc, n, 1);
}

void arch_xcopy(u8 dtid, u16 daddr, u8 stid, u16 saddr, u16 n)
{
    while (n) {
        u16 c = n > sizeof(bounce) ? sizeof(bounce) : n;
        ucopy(stid, saddr, bounce, c, 0);
        ucopy(dtid, daddr, bounce, c, 1);
        saddr += c;
        daddr += c;
        n -= c;
    }
}

/* ---- address spaces ------------------------------------------------------------------------------------------ */
u8 arch_space_new(u8 tid, u16 lo, u16 hi, const u8 *fr)
{
    u8 p0 = (u8)(lo >> 12), p1 = (u8)((u16)(hi - 1) >> 12), p, q;
    if (p1 > 14) return 1;
    for (p = p0; p <= p1; p++) {
        u8 f = fr[p];
        if (f < POOL_BASE || f >= POOL_BASE + POOL_N || pool[f - POOL_BASE]) {      /* not a pool frame, or in use */
            for (q = p0; q < p; q++) { pool[space[tid][q] - POOL_BASE] = 0; space[tid][q] = 0; owned[tid][q] = 0; }
            return 1;
        }
        pool[f - POOL_BASE] = 1;
        space[tid][p] = f;
        owned[tid][p] = 1;
    }
    settop(tid);
    io_ok[tid] = 0;
    return 0;
}

void arch_space_free(u8 tid)
{
    u8 p;
    for (p = 0; p < 16; p++) {
        if (owned[tid][p]) pool[space[tid][p] - POOL_BASE] = 0;
        space[tid][p] = 0;
        owned[tid][p] = 0;
    }
    io_ok[tid] = 0;
}

/* the system servers sit in the boot image: IMGN pages from frame IMGF, the rest of the region (bss, stack) from the pool */
static const u8 mod_imgf[5] = { TTY_IMGF, DISK_IMGF, FS_IMGF, PM_IMGF, MM_IMGF };
static const u8 mod_imgn[5] = { TTY_IMGN, DISK_IMGN, FS_IMGN, PM_IMGN, MM_IMGN };
static const u8 mod_regn[5] = { TTY_REGN, DISK_REGN, FS_REGN, PM_REGN, MM_REGN };

void arch_space_boot(u8 tid, u8 io)
{
    u8 m = tid - 1, i;
    for (i = 0; i < mod_regn[m]; i++) {
        u8 p = (u8)(MOD_BASE >> 12) + i;
        if (i < mod_imgn[m]) {
            space[tid][p] = mod_imgf[m] + i;
        } else {
            space[tid][p] = pool_alloc();
            owned[tid][p] = 1;
        }
    }
    settop(tid);
    io_ok[tid] = io;
}

void arch_space_idle(void)
{
    u8 fr = pool_alloc();
    u16 n = (u16)(idle_code_end - idle_code);
    space[0][IDLE_BASE >> 12] = fr;
    settop(0);
    win(fr);
    kcopy(WIN, idle_code, n);
}

static u8 cur_f[16];                    /* the frames of the user map as they are loaded now */
static u8 cur_io, cur_top, cur_ok;      /* the I/O page is loaded; the highest page that is loaded; 0: the map is not known yet */

/* load the user map of a task: only the entries that differ, up to the highest page of the old and the new task (above it both are 0) */
void arch_space_switch(u8 tid)
{
    u8 n = top[tid], f;
    const u8 *s = space[tid];
    u8 *c = cur_f;
    u16 p;
    if (!cur_ok) {                              /* the first time: the map may hold anything (a reset does not clear it) */
        for (p = 0; p < 16; p++) arch_mapw(p, 0);
        cur_ok = 1;
    }
    if (cur_top > n) n = cur_top;
    cur_top = top[tid];
    for (p = 0; p <= n; p++) {
        f = *s++;
        if (f != *c) { *c = f; arch_mapw(p, f ? (PE_RWX | f) : 0); }
        c++;
    }
    f = io_ok[tid];
    if (f != cur_io) { cur_io = f; arch_mapw(15, f ? (PE_RW | IO_FRAME) : 0); }
}

u8 arch_io(u8 tid)
{
    return io_ok[tid];
}

void arch_xblk(u8 tid, u16 blk, u16 uaddr, u8 write)
{
    u8 frame = (u8)(XBLK_BASE + (blk >> 3));
    u16 off = (blk & 7) << 9;
    if (write) {
        ucopy(tid, uaddr, bounce, 512, 0);
        win(frame);
        kcopy(WIN + off, bounce, 512);
    } else {
        win(frame);
        kcopy(bounce, WIN + off, 512);
        ucopy(tid, uaddr, bounce, 512, 1);
    }
}

u8 arch_user_frame(struct frame *f)
{
    return (f->psw & PSW_USER) != 0;
}

static void phex(u16 v)
{
    u8 i;
    for (i = 0; i < 4; i++) {
        u8 d = (u8)((v >> (12 - 4 * i)) & 15);
        bsp_putc((char)(d < 10 ? '0' + d : 'A' + d - 10));
    }
}

void arch_panic(struct frame *f, u8 cause)
{
    const char *m = "\r\nMK09 kernel fault ";
    while (*m) bsp_putc(*m++);
    phex(cause);
    bsp_putc(' ');
    phex(f->pc);
    bsp_putc('\r');
    bsp_putc('\n');
    bsp_power_off();
}
