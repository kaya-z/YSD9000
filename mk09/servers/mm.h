/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 YUKARI Semiconductor Devices */
/*
 * mm.h - the memory manager (servers/mm.c, a task of its own: TID_MM; protocol MM_ALLOC / MM_FREE / MM_INFO in proto.h)
 *
 * It keeps the books of the frame pool (POOL_N frames of 4 KB from POOL_BASE, memmap.h) and chooses the frames of a program (they
 * need not touch: every task has its own address space).  PM is its only client for MM_ALLOC and MM_FREE.  The kernel checks that a
 * frame is a free pool frame when it builds the space (tcreate_t.fr) and takes the frames back when the task has exited, so a wrong
 * book cannot give one frame to two tasks.  A frame is a number POOL_BASE .. POOL_BASE + POOL_N - 1.
 */
#ifndef MM_H
#define MM_H
#endif
