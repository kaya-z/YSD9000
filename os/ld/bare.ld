# ============================================================
# YSD9000_poc  os/ld/bare.ld
# Version : 0.1.0
# Date    : 2026-10-03
# History :
#   0.1.0  2026-10-03  Initial release.
# ============================================================
# bare-metal image: boot ROM at physical F0000 (logical 0000-7FFF), boot RAM F8000 (logical 8000-BFFF)
window 0xF0000
entry  __reset
place  .vectors at 0x0000
place  .text    after .vectors
place  .rodata  after .text
place  .data    at 0x8000 load-after .rodata
place  .bss     after .data
define __stack_top 0xC000
define __heap_limit 0xB000
define __rstack_top 0xBC00
