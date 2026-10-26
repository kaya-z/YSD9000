# SPDX-License-Identifier: MIT
# memmap.mk - the memory map of MK09 on the YSD9000_poc (sizes in 4 KB pages).
#
# Every task has its own address space (a user map of 16 pages).  The system servers and the programs are all linked at
# MOD_BASE = 1000 (page 1; page 0 stays unmapped so that a null pointer is invalid) and sit in their own frames:
#   TTY DISK FS PM   <name>_IMGN pages of image (code, constant and initialised data, read from the boot image)
#                    <name>_REGN pages of memory in all (the rest: bss and stack, taken from the frame pool)
#   programs (MX)    the pages of [load, load + size + bss + stack + start-up block), from the frame pool
#   page F           the I/O page (the tasks that drive hardware: TTY and DISK)
# The kernel is in its own map: K_PAGES pages from 0 (code, data, the frames of the tasks, its stack), then one window page
# through which it reaches the memory of the tasks, then the I/O page.
#
# Physical frames (4 KB):  00.. the boot image (kernel, then TTY DISK FS PM)    POOL_BASE.. the pool for bss, stacks, programs
#                          XBLK_BASE.. the RAM block store behind the disk server (8 blocks of 512 bytes per frame)
K_PAGES   = 4
TTY_IMGN  = 2
TTY_REGN  = 3
DISK_IMGN = 1
DISK_REGN = 3
FS_IMGN   = 4
FS_REGN   = 6
PM_IMGN   = 2
PM_REGN   = 3
MM_IMGN   = 1
MM_REGN   = 2
POOL_BASE = 0x20
POOL_N    = 32
XBLK_BASE = 0x40
XBLK_N    = 64
