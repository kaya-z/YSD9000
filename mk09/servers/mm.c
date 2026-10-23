/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 YUKARI Semiconductor Devices */
/*
 * mm.c - the memory manager (TASK 5): the books of the frame pool (see mm.h)
 *
 * MM_ALLOC and MM_FREE come from PM only (the frames of the programs it starts and gives back); MM_INFO from anybody.  The frame
 * numbers travel in a buffer that the client grants (mk_callg), as the data of FS_READ does.
 */
#include "types.h"
#include "mk09.h"
#include "proto.h"
#include "mklib.h"
#include "memmap.h"
#include "mm.h"

#define BOOTN   POOL_BOOT               /* the pool frames that the kernel took when it started the servers (bss, stacks) and the idle task (memmap.h) */

static u8 used[POOL_N];                 /* 1 = in use */
static u8 nfree;

static void reply(u8 tid, u8 st, u16 a, u16 b, u16 c)
{
    msg_t r;
    r.op = st;
    r.a = a;
    r.b = b;
    r.c = c;
    r.d = 0;
    mk_reply(tid, &r);
}

static void do_alloc(msg_t *m)
{
    u8 fr[16], n = (u8)m->a, i, k = 0;
    if (m->src != TID_PM) { reply(m->src, E_PERM, 0, 0, 0); return; }
    if (n == 0 || n > sizeof(fr) || m->c < n) { reply(m->src, E_INVAL, 0, 0, 0); return; }
    if (n > nfree) { reply(m->src, E_NOMEM, 0, 0, 0); return; }
    for (i = 0; i < POOL_N && k < n; i++)
        if (!used[i]) { used[i] = 1; fr[k++] = (u8)(POOL_BASE + i); }
    nfree -= n;
    if (mk_copyto(m->src, 0, fr, n)) {                  /* the buffer is not the client's: take the frames back */
        for (i = 0; i < n; i++) used[fr[i] - POOL_BASE] = 0;
        nfree += n;
        reply(m->src, E_FAULT, 0, 0, 0);
        return;
    }
    reply(m->src, E_OK, n, 0, 0);
}

static void do_free(msg_t *m)
{
    u8 fr[16], n = (u8)m->a, i;
    if (m->src != TID_PM) { reply(m->src, E_PERM, 0, 0, 0); return; }
    if (n == 0 || n > sizeof(fr) || m->c < n) { reply(m->src, E_INVAL, 0, 0, 0); return; }
    if (mk_copyfrom(m->src, 0, fr, n)) { reply(m->src, E_FAULT, 0, 0, 0); return; }
    for (i = 0; i < n; i++) {
        u8 f = fr[i] - POOL_BASE;
        if (f < POOL_N && used[f]) { used[f] = 0; nfree++; }
    }
    reply(m->src, E_OK, 0, 0, 0);
}

int main(void)
{
    msg_t m;
    u8 i;
    for (i = 0; i < POOL_N; i++) used[i] = (i < BOOTN);
    nfree = POOL_N - BOOTN;
    for (;;) {
        if (mk_recv(TID_ANY, &m)) continue;
        if (m.src == TID_HW) continue;
        switch (m.op) {
        case MM_ALLOC:
            do_alloc(&m);
            break;
        case MM_FREE:
            do_free(&m);
            break;
        case MM_INFO:
            reply(m.src, E_OK, POOL_N - BOOTN, nfree, nfree);
            break;
        default:
            reply(m.src, E_NOSYS, 0, 0, 0);
        }
    }
    return 0;
}
