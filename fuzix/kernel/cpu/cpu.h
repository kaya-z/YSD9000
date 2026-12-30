/* SPDX-License-Identifier: GPL-2.0-only */
/* ============================================================
 * YSD9000_poc  fuzix/kernel/cpu/cpu.h
 * Version : 0.1.0
 * Date    : 2026-10-09
 * History :
 *   0.1.0  2026-10-09  Initial release (FUZIX port).
 * ============================================================ */
/* YSD9000: 16-bit little-endian CPU, kernel/user maps, 64 KB logical address space.  The u_data of the running process
   always lives at logical C000 (kernel map page C is switched with the process), its kernel stack grows down from D000. */
#define uputp  uputw			/* Copy user pointer type */
#define ugetp  ugetw			/* between user and kernel */
#define uputi  uputw			/* Copy user int type */
#define ugeti  ugetw			/* between user and kernel */

typedef uint16_t irqflags_t;

#define UDATA_ADDR	0xC000
#define udata		(*(struct u_data *)UDATA_ADDR)
#define KSTACK_TOP	0xD000		/* top of the per-process kernel stack (same page as u_data) */

/* Allow a minimum of 512 bytes gap between stack and top of allocations */
#define brk_limit() (udata.u_syscall_sp - 512)

extern void *memcpy(void *dest, const void *src, size_t n);
extern char *strcpy(char *dest, const char *src);
extern char *strncpy(char *dest, const char *src, size_t n);
extern char *strchr(const char *s, int c);
extern void *memset(void *dest, int c, size_t n);
extern void *memmove(void *dest, const void *src, size_t n);
extern int memcmp(const void *a, const void *b, size_t n);
extern int strcmp(const char *, const char *);
extern size_t strlen(const char *p);
extern uint16_t swab(uint16_t);

#define staticfast	auto

/* User's structure for times() system call */
typedef unsigned long clock_t;

typedef union {            /* this structure is endian dependent */
    clock_t  full;         /* 32-bit count of ticks since boot */
    struct {
      uint16_t low;         /* 16-bit count of ticks since boot */
      uint16_t high;
    } h;
} ticks_t;

#define used(x)

/* word alignment: argument strings and the stack setup of execve must be even */
#define ALIGNUP(v)	(((v) + 1) & ~1)
#define ALIGNDOWN(v)	((v) & ~1)

#define cpu_to_le16(x)	(x)
#define le16_to_cpu(x)	(x)
#define cpu_to_le32(x)	(x)
#define le32_to_cpu(x)	(x)

#define ntohs(x)	((((x) & 0xFF) << 8) | (((x) & 0xFF00) >> 8))
#define ntohl(x)	((((x) & 0xFF) << 24) | (((x) & 0xFF00) << 8) | \
                         (((x) & 0xFF0000) >> 8) | (((x >> 24) & 0xFF)))

#define __packed
#define barrier()
#define __fastcall
#define NORETURN
