\ ============================================================
\ YSD9000_poc  os/user/svc.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-04  Memory server protocol constants.
\   0.1.0  2026-10-04  Process server protocol constants.
\   0.1.0  2026-10-03  File system protocol constants.
\   0.1.0  2026-10-18  FS_CREATE..FS_STATFS (YFS version 2).
\   0.1.0  2026-10-25  CON_POLL.
\ ============================================================
\ service protocols (shared ABI between servers and clients; the C twin is os/include/ysdos.h)
\ console server: tag low byte = operation, tag high byte = byte count (CON_WRITE)
1 CONSTANT CON_PUTC       \ w1 = char                      -> reply status 0
2 CONSTANT CON_WRITE      \ w1..w3 = up to 6 bytes (LE)    -> reply status 0
3 CONSTANT CON_GETC       \ blocks for a char               -> reply tag = char
4 CONSTANT CON_POLL       \ number of chars waiting         -> reply tag = count (does not take any)
\ file system server (os/user/fs.c; the C twin is os/include/ysdos.h): tag = operation, w1 = address of the request block
\ fsreq (12 bytes: path off_lo off_hi buf len arg)  -> reply tag = status
1 CONSTANT FS_STAT        \ w1/w2 = size, w3 = type
2 CONSTANT FS_READ        \ reads len bytes at offset into buf -> bytes read
3 CONSTANT FS_READDIR     \ arg = index, the 32-byte entry is stored at buf -> 0, or 1 at the end
4 CONSTANT FS_EXEC        \ loads and starts the file as a program (arg = priority) -> tid
5 CONSTANT FS_INFO
7 CONSTANT FS_CREATE      \ arg = 1 file / 2 directory: a new empty one
8 CONSTANT FS_WRITE       \ offset (<= size), buf, len -> bytes written
9 CONSTANT FS_TRUNC       \ off = the new size (<= size)
10 CONSTANT FS_UNLINK     \ a file or an empty directory
11 CONSTANT FS_RENAME     \ the new path is the string at buf
12 CONSTANT FS_STATFS     \ buf = 6 words: total (lo hi), free (lo hi), flags (bit0 writable), version
\ process server (os/user/pm.c): tag = operation, w1 = address of the request block pmreq (8 bytes: name arg buf tid)
1 CONSTANT PM_SPAWN       \ name, arg = priority -> tid
2 CONSTANT PM_RUN         \ spawn and wait -> exit code in w1 (the reply comes when the program ends)
3 CONSTANT PM_WAIT
4 CONSTANT PM_KILL
5 CONSTANT PM_LIST        \ arg = slot, buf = 20-byte entry -> 0 filled, 1 empty slot, 2 past the end
6 CONSTANT PM_SHUTDOWN
\ memory server (os/user/mm.c): tag = operation, w1 = argument; reply tag = status, w1..w3 = results
1 CONSTANT MM_INFO        \ -> free frames, total frames, reserved frames
2 CONSTANT MM_USAGE       \ w1 = tid -> frames held, quota (pages), pages served
