/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 YUKARI Semiconductor Devices */
/*
 * mm.h - the memory manager (part of PM, servers/mm.c)
 *
 * It keeps the books of the frame pool (POOL_N frames of 4 KB from POOL_BASE, memmap.h) and chooses the frames of a program
 * (they need not touch: every task has its own address space).  The kernel checks that a frame is a free pool frame when it
 * builds the space (tcreate_t.fr) and takes the frames back when the task has exited.  A frame is a number POOL_BASE ..
 * POOL_BASE + POOL_N - 1.
 */
#ifndef MM_H
#define MM_H

#include "types.h"
#include "memmap.h"

void mm_init(void);
/* n frames, any free ones; stores them in fr[0..n-1]; returns 0, or -1 (and takes nothing) when there are not enough */
int  mm_alloc(u8 n, u8 *fr);
void mm_free(const u8 *fr, u8 n);
/* the frames of the pool, the free ones and the biggest free piece (= the free ones) */
void mm_info(u8 *total, u8 *freep, u8 *largest);

#endif
