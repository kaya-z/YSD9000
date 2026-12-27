# ============================================================
# YSD9000_poc  os/ld/pasrt.ld
# Version : 0.1.0
# Date    : 2026-12-26
# History :
#   0.1.0  2026-12-26  Initial release.
# ============================================================
# the run time of the Pascal compiler pc (/lib/pasrt.bin, docs/PASC.md): text at 0x1000, data and bss at 0xA000; the code of
# the program is appended to the text by pc, its global variables follow the bss
entry  _start
place  .text    at 0x1000
place  .rodata  after .text
place  .data    at 0xA000
place  .bss     after .data
define __stack_top   0xF000
define __heap_limit  0xD000
define __rstack_top  0xE400
