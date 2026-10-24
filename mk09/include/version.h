/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 YUKARI Semiconductor Devices */
/*
 * version.h - the version of MK09 (shown at boot and by `ver`; the documents carry the same number)
 *
 *   1.0  2026-10-15  first version (kernel, TTY / DISK / FS / PM, shell)
 *   1.1  2026-10-23  as MK09 1.1 of sim09: several programs at the same time (`prog &`, kill, mem), console owner
 *                    (TTYC_SETFG), round robin per priority, FS_TIME, the memory manager (servers/mm.c, a task of its own: MM chooses the
 *                    frames of a program, the kernel checks and maps them).  No relocation (MX stays version 1):
 *                    every program has its own address space and sits at 0x1000.
 *   1.2  2026-10-24  the memory manager is a task of its own (servers/mm.c, TID_MM = 5, protocol MM_ALLOC / MM_FREE / MM_INFO); the tasks of the
 *                    programs start at 6.  (The version is the one of the whole system, not of a server.)
 *   1.3  2026-10-24  mk_tinfo gives the stack figures of a task (taskinfo_t.stk / stkend; `stk` works again with the separate address spaces);
 *                    PM's start-up message lists MM and asks it ("MK09: mm      24 frames of 4 KB for programs").
 */
#ifndef MK_VERSION_H
#define MK_VERSION_H

#define MK09_VERSION    "1.3"
#define MX_VERSION      1           /* version of the MX executable format */

#endif
