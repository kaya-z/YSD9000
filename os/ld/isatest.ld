# ============================================================
# YSD9000_poc  os/ld/isatest.ld
# Version : 0.1.0
# Date    : 2026-10-03
# History :
#   0.1.0  2026-10-03  Initial release.
# ============================================================
window 0xF0000
entry  _start
place  .vectors at 0x0000
place  .text    after .vectors
place  .rodata  after .text
place  .user    at 0x3000
place  .data    at 0x8000 load-after .user
place  .bss     after .data
define __stack_top 0xC000
