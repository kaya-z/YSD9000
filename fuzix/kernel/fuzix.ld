# ============================================================
# YSD9000_poc  fuzix/kernel/fuzix.ld
# Version : 0.1.0
# Date    : 2026-10-09
# History :
#   0.1.0  2026-10-09  Initial release (FUZIX port).
# ============================================================
# FUZIX kernel image: loaded by the SD boot loader into 12 consecutive RAM frames, mapped at logical 0000-BFFF.
window 0xF0000
entry  __kstart
place  .vectors at 0x0000
place  .text    after .vectors
place  .rodata  after .text
place  .data    after .rodata
place  .bss     after .data
