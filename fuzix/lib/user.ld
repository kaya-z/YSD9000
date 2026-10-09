# ============================================================
# YSD9000_poc  fuzix/lib/user.ld
# Version : 0.1.0
# Date    : 2026-10-09
# History :
#   0.1.0  2026-10-09  Initial release (FUZIX port).
# ============================================================
# FUZIX user program: loaded at 0100 behind a 16-byte header (added by ysd-mkfuzixbin), entry = 0110.
window 0x0000
entry  _start
place  .text    at 0x0110
place  .rodata  after .text
place  .data    after .rodata
place  .bss     after .data
