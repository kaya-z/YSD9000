\ ============================================================
\ YSD9000_poc  os/user/svc.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ service protocols (shared ABI between servers and clients; the C twin is os/include/ysdos.h)
\ console server: tag low byte = operation, tag high byte = byte count (CON_WRITE)
1 CONSTANT CON_PUTC       \ w1 = char                      -> reply status 0
2 CONSTANT CON_WRITE      \ w1..w3 = up to 6 bytes (LE)    -> reply status 0
3 CONSTANT CON_GETC       \ blocks for a char               -> reply tag = char
