/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 YUKARI Semiconductor Devices */
/* mm.c - the memory manager of PM: the books of the frame pool (see mm.h) */
#include "types.h"
#include "mm.h"
#include "memmap.h"

#define BOOTN   POOL_BOOT               /* the pool frames that the kernel took when it started the servers (bss, stacks) and the idle task (memmap.h) */

static u8 used[POOL_N];                 /* 1 = in use */
static u8 nfree;

void mm_init(void)
{
    u8 i;
    for (i = 0; i < POOL_N; i++) used[i] = (i < BOOTN);
    nfree = POOL_N - BOOTN;
}

int mm_alloc(u8 n, u8 *fr)
{
    u8 i, k = 0;
    if (n > nfree) return -1;
    for (i = 0; i < POOL_N && k < n; i++)
        if (!used[i]) { used[i] = 1; fr[k++] = (u8)(POOL_BASE + i); }
    nfree -= n;
    return 0;
}

void mm_free(const u8 *fr, u8 n)
{
    u8 i;
    for (i = 0; i < n; i++) {
        u8 f = fr[i] - POOL_BASE;
        if (f < POOL_N && used[f]) { used[f] = 0; nfree++; }
    }
}

void mm_info(u8 *total, u8 *freep, u8 *largest)
{
    *total = POOL_N - BOOTN;
    *freep = nfree;
    *largest = nfree;
}
