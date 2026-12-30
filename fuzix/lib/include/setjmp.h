/* SPDX-License-Identifier: LGPL-2.1-only */
/* YSD9000_poc  fuzix/lib/include/setjmp.h  0.1.0 2026-10-09 */
#ifndef __SETJMP_H
#define __SETJMP_H
#include <stdint.h>
typedef uint16_t jmp_buf[9];		/* r8..r14, sp, return address */
extern int setjmp(jmp_buf __env);
extern void longjmp(jmp_buf __env, int __rv);
#endif
