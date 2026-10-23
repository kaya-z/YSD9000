/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 YUKARI Semiconductor Devices */
/*
 * version.h - the version of MK09 (shown at boot and by `ver`; the documents carry the same number)
 *
 *   1.0  2026-10-15  first version (kernel, TTY / DISK / FS / PM, shell)
 *   1.1  2026-10-23  as MK09 1.1 of sim09: several programs at the same time (`prog &`, kill, mem), console owner
 *                    (TTYC_SETFG), round robin per priority, FS_TIME, the memory manager (servers/mm.c: PM chooses the
 *                    frames of a program, the kernel checks and maps them).  No relocation (MX stays version 1):
 *                    every program has its own address space and sits at 0x1000.
 */
#ifndef MK_VERSION_H
#define MK_VERSION_H

#define MK09_VERSION    "1.1"
#define MX_VERSION      1           /* version of the MX executable format */

#endif
