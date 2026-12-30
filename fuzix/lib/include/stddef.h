/* SPDX-License-Identifier: MIT */
/* ============================================================
 * YSD9000_poc  lib/include/stddef.h
 * Version : 0.1.0
 * Date    : 2026-10-03
 * History :
 *   0.1.0  2026-10-03  Initial release.
 * ============================================================ */
#ifndef _STDDEF_H
#define _STDDEF_H
typedef unsigned int size_t;
typedef int ptrdiff_t;
#define NULL ((void *)0)
#define offsetof(t, m) __builtin_offsetof(t, m)
#endif
