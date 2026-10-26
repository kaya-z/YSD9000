/* SPDX-License-Identifier: MIT */
/*
 * arch.h - the machine dependent interface of the MK09 kernel (YSD9000_poc)
 *
 * The YSD9000 has user and kernel mode, a bank of 16 registers saved by the entry code, and an MMU
 * (16 pages of 4 KB per map, a kernel map and a user map).  Every task has its own user map, so a task
 * sees only its own memory; the kernel reaches the memory of a task through a window page of its own map
 * (arch_from_user / arch_to_user / arch_xcopy).  The portable kernel is the same as on the MC6809.
 *
 * A task is suspended with its registers in a frame in the kernel's memory (ctx[tid]); the trap entry
 * builds the frame there (the kernel stack pointer of the CPU is at the end of the frame while the task
 * runs), so a task has no kernel stack of its own.
 */
#ifndef ARCH_H
#define ARCH_H

#include "types.h"

/* what the entry code leaves for the kernel: usp, r0-r14 (pushm #7FFF), then the pc and psw of the exception entry */
struct frame {
    u16 usp;
    u16 r[15];
    u16 pc;
    u16 psw;
};
#define FRAME_SIZE      36
#define UFRAME_SIZE     0           /* bytes that a trap leaves on the task's own stack */
#define FRAME_SP(f)     ((f)->usp)
#define PSW_USER        0x0100
#define PSW_IE          0x0010

/* system call convention: r0 = number, r1 = u8 argument (B), r2, r3, r4 = arguments X, Y, U.
 * Result: r0 = status, r1 = value. */
#define SC_NR(f)        ((u8)(f)->r[0])
#define SC_B(f)         ((u8)(f)->r[1])
#define SC_X(f)         ((f)->r[2])
#define SC_Y(f)         ((f)->r[3])
#define SC_U(f)         ((f)->r[4])
#define SC_STATUS(f, v) ((f)->r[0] = (u8)(v))
#define SC_VALUE(f, v)  ((f)->r[1] = (u16)(v))

extern struct frame ctx[];          /* the saved registers of every task */

/* build the first frame of task 'tid' (user mode, interrupts on, stack pointer 'top', pc = entry, r2 = arg) */
u16  arch_frame_init(u8 tid, u16 top, u16 entry, u16 arg);

/* the memory of the tasks: copy between the kernel and a task, or between two tasks (addresses are the task's own) */
void arch_from_user(u8 tid, void *kdst, u16 uaddr, u16 n);
void arch_to_user(u8 tid, u16 uaddr, const void *ksrc, u16 n);
void arch_xcopy(u8 dtid, u16 daddr, u8 stid, u16 saddr, u16 n);
/* a message (MSG_SIZE bytes, in one page, even address): one window mapping and five words; otherwise the general copy */
void arch_msg_from_user(u8 tid, void *kdst, u16 uaddr);
void arch_msg_to_user(u8 tid, u16 uaddr, const void *ksrc);
u16  arch_a5run(u8 tid, u16 lo, u16 hi, u16 *endoff);   /* the longest run of $A5 bytes in the memory [lo, hi) of a task (stk); *endoff = where it ends, from lo */

/* address spaces */
u8   arch_space_new(u8 tid, u16 lo, u16 hi, const u8 *fr);    /* map the frames fr[page] (chosen by PM) for the pages of [lo, hi); 0 = ok */
void arch_space_free(u8 tid);
void arch_space_boot(u8 tid, u8 io);            /* a system server: its pages are in the boot image */
void arch_space_idle(void);                     /* the idle task */
void arch_space_switch(u8 tid);                 /* make it the user map */
u8   arch_io(u8 tid);                           /* may the task use the I/O page? */

/* the RAM block store behind the disk server (volatile, outside the 64 KB of any task) */
void arch_xblk(u8 tid, u16 blk, u16 uaddr, u8 write);

u8   arch_user_frame(struct frame *f);          /* did the trap come from user mode? */
void arch_panic(struct frame *f, u8 cause);

/* assembler (entry.s) */
extern u16 kstack[];                /* kernel stack */
void arch_mapw(u16 index, u16 entry);

#endif
