# ============================================================
# YSD9000_poc  tests/kc/kc.ld
# Version : 0.1.0
# Date    : 2026-10-03
# History :
#   0.1.0  2026-10-03  Initial release.
# ============================================================
# image of the "kernel in C" test: boot ROM window (logical 0000-7FFF = physical F0000-F7FFF), boot RAM at 8000
window 0xF0000
entry  _reset
place  .vectors at 0x0000
place  .text    after .vectors
place  .rodata  after .text
place  .utext   at 0x4000
place  .data    at 0x8000 load-after .rodata
place  .bss     after .data
define __stack_top 0xBFFE
