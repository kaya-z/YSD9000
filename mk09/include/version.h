/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 YUKARI Semiconductor Devices */
/*
 * version.h - the versions of MK09 (shown at boot and by `ver`; the documents carry the same numbers)
 *
 * There are two versions (as in the MC6809 MK09 since its 1.38):
 *   the SYSTEM version (MK09_VERSION): raised when anything changes in the commands, the applications or the kernel (the servers, the libraries and the
 *       tools belong to the system; a change of the documents only does not raise it).  It carries on from the first version of MK09.
 *   the KERNEL version (MK09_KERNEL_VERSION): raised only when the kernel changes (kernel/, arch/ysd9000, bsp/ysd9000/bsp.c, include/sysnum.h: tasks,
 *       messages, interrupts, the system calls).  A change of the kernel raises both versions.
 * The kernel version of every system version (made when the versions were split, 1.16): 1.0 for 1.0, 1.1 for 1.1, 1.2 for 1.2, 1.3 for 1.3,
 * 1.4 for 1.4 (timer fast path), 1.5 for 1.14 (one-pass pick, send hint, message copy), 1.6 for 1.17 (the 32 bit uptime and the clock), 1.7 for 1.19 (the storage interrupt: asynchronous disk),
 * 1.8 for 1.21 (the idle task no longer counts as another READY task in the tick fast path), 1.9 for 1.23 (SYS_REPLYRECV, faster switches).
 * Between these the kernel did not change.
 *
 * The history of the system version:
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
 *   1.4  2026-10-26  the timer tick is counted in the interrupt entry when nothing needs the kernel (entry.s xs_irq0, fast path); f_div and
 *                    f_from_long of the BASIC in assembler; BASIC 1.1 (the program in an internal form, compiled expressions).
 *   1.5  2026-10-26  the development tools on MK09: as, ld, ar (dev/as9.c, ld9.c, ar9.c; ld -f mx), /LIB, /DEV; programs get up to 16 arguments (argc);
 *                    the shell says when the kernel stopped a program.
 *   1.6  2026-10-26  the C compiler on MK09: cc (driver), cpp, cc1, cg (dev/cpp9.c, cc1.c, cg9.c); /INC.
 *   1.7  2026-10-26  the code of the C compiler: register variables (r8..r14, r6/r7 in leaf functions), loop inversion, compare/branch and call results
 *                    in r0, address folding; extended asm (asm with operands), __attribute__((interrupt)).
 *   1.8  2026-10-26  the C compiler inlines small functions: inl (dev/inl9.c), a pass between cc1 and cg; dev/irtree.h (the trees) is shared by inl and cg.
 *   1.9  2026-10-26  Pascal on MK09: cc compiles .pas files (pas1, dev/pas1.c, makes the IR of cdef.h; then inl, cg, as, ld); the run time is lib/mk_pasrt.c and mk_pasnew.c in libmk.a.
 *   1.10 2026-10-26  the shell: a | b | c (the programs run one after the other through /PIPE0.TMP and /PIPE1.TMP, removed at the end).
 *   1.11 2026-10-26  more reads its standard input when it has no file name (ls | more); the keys come from the console (read(2)).
 *   1.12 2026-10-27  faster compiling on MK09 (cc of hip.pas: 77 s -> 51 s in the simulator): fseek / ftell inside the read-ahead buffer need no request to FS (hosted_io.c), ld looks up the archive members once and reads relocations in order and patches the image through a 512 byte page.\n *   1.13 2026-10-27  faster compiling again (hip.pas 51 s -> 41 s, hi.c 60 s -> 51 s in the simulator): the cache of FS has 8 blocks (was 2), the files of the development tools have buffers of 256 / 512 bytes
 *                    (FBUFSZ, NFILES per tool), DISK moves the bytes of a sector eight at a time.
 *   1.14 2026-10-27  the speed-ups of MK09 1.4 / 1.5 of the MC6809 kernel (new-sbc09) in this kernel: one-pass pick(), the send hint of ipc_recv, a message is copied through one window mapping and five words
 *                    (arch_msg_*); arch_space_switch loads only the map entries that differ.  Message round trip 3900 -> 3240 us.  The kernel has 4 pages (K_PAGES; the boot image is 112 sectors).
 *   1.15 2026-10-27  BASIC 1.2 (and the register allocation of ysd-cc spills by cost): FOR / NEXT with a step of 1 or -1 on whole numbers add to the bits of the variable and compare the words (no call of f_add / f_cmp), NEXT returns to the statement after the colon,
 *                    an IF finds its ELSE once, GOTO / GOSUB / THEN n remember the line, "variable <op> variable or number" is one operation.  The loops of disk/bas/bfor.bas take 35% less, bif.bas 26% less.
 *   1.16 2026-11-19  taken over from the MC6809 MK09 (1.30, 1.36, 1.37, 1.40 and the jwp of 11-16): BASIC 1.3 (^C breaks a running program: ?Break in n,
 *                    back to Ok), the shell: ^C drops the rest of a script and of a pipeline, more 1.1 (usage instead of waiting for keys), the command time,
 *                    jwp: SKK in the registration and search prompts (recursive dictionary registration, 3 levels).  The versions are split into the
 *                    system version and the kernel version (the kernel is 1.5).
 *   1.17 2026-11-19  the clock can be set: `date -s YYYY-MM-DD [HH:MM[:SS]]` (FS_STIME, bsp/ysd9000/rtc.c); the clock counts the ticks from the build date
 *                    or from the date set.  The kernel keeps a 32 bit uptime (SYS_TICKHI, entry.s carries into tickhi): kernel 1.6.
 *   1.18 2026-11-25  the file system up to 2GB (FAT16), as in the MC6809 MK09 1.33: a volume and a file are no longer limited to 32MB (the block number in the FS
 *                    is a pair of 16 bit words; the volume has clusters of up to 64 blocks; mkdisk chooses them); df shows MB; tests/fs_host.c and `make fstest`.
 *   1.19 2026-11-25  the disk server sleeps while the storage controller works (as the MC6809 MK09 1.32, with the interrupt that the YSD8003 / YSD8003A already have:
 *                    SD_IRQCTRL bit 0 -> YSD8004 bit 1 -> IRQ1; no change of the hardware): after EXEC it waits for NFY_DISK (mk_recv(TID_HW), notifications only) instead of
 *                    reading SD_STAT in a loop, so the other tasks run during the transfer.  The kernel: xs_irq1 takes INTC bit 1 (sd_flag, k_irq1 / k_rxcheck notify the disk
 *                    server), ipc_recv / notify know TID_HW as the source to wait for.  Kernel 1.7.
 *   1.20 2026-11-29  the RAM of the machine is 704KB (YSD9000 ISA 0.3.1): the frame pool for programs is 80 frames of 4KB (was 32; frames 20-6F), the RAM block store
 *                    (64 frames) is at 70-AF (was 40-7F).  memmap.mk only; the kernel is unchanged (1.7).
 *   1.21 2026-12-24  less time in the timer tick: k_schedule does not count the idle task as READY (the fast path was left on every 2nd tick), and the
 *                    console server no longer hooks the tick to poll the UART (the receiver interrupt wakes it).  Kernel 1.8.
 *   1.22 2026-12-24  dhry 2.0: the benchmark is ../bench/dhrystone.c, the same source as the dhry of SORA (2000 runs without an argument; `-t seconds` is gone).
 *                    The kernel is unchanged (1.8).
 *   1.23 2026-12-24  faster messages (docs/MK09_PERF.md): SYS_REPLYRECV (15: reply and wait for the next request in one call; FS, DISK and TTY use it), one pass over
 *                    the tasks in the scheduler, the switch of the address space looks only at the pages in use.  Kernel 1.9.
 *   1.24 2026-12-24  osbench (with osbsrv and osbnop): the benchmark that SORA and MK09 share (../bench/osb*, docs/OSBENCH.md).  The kernel is unchanged (1.9).
 */
#ifndef MK_VERSION_H
#define MK_VERSION_H

#define MK09_VERSION    "1.24"           /* the system version */
#define MK09_KERNEL_VERSION "1.9"        /* the kernel version */
#define MX_VERSION      1           /* version of the MX executable format */

#endif
