# ============================================================
# YSD9000_poc  os/ld/user.ld
# Version : 0.1.0
# Date    : 2026-10-03
# History :
#   0.1.0  2026-10-03  Initial release.
# ============================================================
# user program (YXE): text/rodata at 0x1000 executed in place from ROM, data+bss in private RAM pages
entry  _start
place  .text    at 0x1000
place  .rodata  after .text
place  .data    after .rodata align 4096
place  .bss     after .data
define __stack_top   0xF000
define __heap_limit  0xD000
define __rstack_top  0xE400
