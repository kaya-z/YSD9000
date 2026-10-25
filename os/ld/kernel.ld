# ============================================================
# YSD9000_poc  os/ld/kernel.ld
# Version : 0.1.0
# Date    : 2026-10-03
# History :
#   0.1.0  2026-10-03  Initial release.
#   0.1.0  2026-10-03  .boot section at 0x7000 (SD boot loader); entry = boot loader.
# ============================================================
# SORA kernel image: boot ROM F0000 (logical 0000-7FFF), boot RAM F8000 (logical 8000-BFFF)
window 0xF0000
entry  __reset                       # boot loader (sdboot.s); the kernel proper starts at __kstart
place  .vectors at 0x0000
place  .boot    at 0x7000                 # boot loader: page 7 stays mapped to the boot ROM in DOS mode
place  .text    after .vectors
place  .rodata  after .text
place  .data    at 0x8000 load-after .rodata
place  .bss     after .data
define __stack_top  0xBFFE
define __rstack_top 0xBC00
