/* SPDX-License-Identifier: GPL-2.0-only */
/* ============================================================
 * YSD9000_poc  fuzix/kernel/platform/config.h
 * Version : 0.1.0
 * Date    : 2026-10-09
 * History :
 *   0.1.0  2026-10-09  Initial release (FUZIX port).
 * ============================================================ */
/* FUZIX configuration for the YSD9000_poc machine (512 KB RAM, YSD8001 UART, YSD8002 timer, YSD8004 INTC) */
#undef CONFIG_IDUMP
#undef CONFIG_MONITOR
#undef CONFIG_PROFIL

#define CONFIG_SMALL			/* smaller process / file / inode tables */
#define CONFIG_MULTI			/* several processes in memory at once */
#define CONFIG_BANKS	1
#define CONFIG_32BIT_NOT		/* (documentation only) 16-bit pointers */

#define MAPBASE		0x0000
#define PROGBASE	0x0100		/* page 0 of every process is the start of its own memory */
#define PROGLOAD	0x0100
#define PROGTOP		0xF000		/* user space is logical 0000-EFFF; page F is not mapped for users */
#define MAX_MAPS	112

#define TICKSPERSEC	100
#define MAXTICKS	(TICKSPERSEC / 4)

#define BOOT_TTY	(512 + 1)	/* first tty */
#define TTYDEV		BOOT_TTY
#define NUM_DEV_TTY	1
#define NBUFS		4		/* (the kernel image including bss must stay below C000, where the per-process u_data page is mapped) */
#define NMOUNTS		2
#define ITABSIZE	16		/* inodes in core (the kernel bss must stay below C000: see NBUFS) */
#define BOOTDEVICE	0x0000		/* root = block device 0 (the RAM disk loaded from the SD card) */
#define CMDLINE		NULL

#define MAX_BLKDEV	2		/* hd0 = RAM disk, hd1 = SD card */

#define plt_copyright()	kputs("YSD9000_poc port\n")
