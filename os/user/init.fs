\ ============================================================
\ YSD9000_poc  os/user/init.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-04  Starts the memory server first.
\   0.1.0  2026-10-04  Starts the process server; the shell has no SPAWN right.
\   0.1.0  2026-10-03  Status lines through the console.
\   0.1.0  2026-10-03  Starts the sdrv and fs servers.
\ ============================================================
\ init: starts the system servers and the shell, then exits
include ulib.fs
include svc.fs
include conclient.fs
: svc-wait ( svc -- tid )  begin dup getsvc ?dup 0= while 2 sleep repeat nip ;
: main
    ['] debug-emit 'emit !  10 base !
    14 F_SPAWN F_MEM or  P_SERVER  spawn dup 0< abort" init: cannot start mm"   \ memory server (program 14): first, so every later task gets a lazy heap
    drop
    1  F_IO F_IRQ or  P_SERVER  spawn dup 0< abort" init: cannot start console"
    drop
    SVC_CONSOLE svc-wait drop
    ['] shell-emit 'emit !                        \ from here on init talks to the console (the UART), not the debug port
    ."   [ ok ] memory server (pager)" cr
    ."   [ ok ] console server" cr
    9  F_IO  P_SERVER  spawn dup 0< abort" init: cannot start sdrv"      \ SD card block driver (program 9)
    drop
    ."   [ ok ] SD card block driver" cr
    10 F_SPAWN P_SERVER spawn dup 0< abort" init: cannot start fs"        \ YFS file system server (program 10)
    drop
    ."   [ ok ] file system server (YFS)" cr
    12 F_SPAWN F_EXEC or F_NPU or F_GPU or F_MEM or  P_SERVER spawn dup 0< abort" init: cannot start pm"   \ process server (program 12)
    drop
    ."   [ ok ] process server" cr
    ."   [ ok ] shell" cr cr
    2  F_EXEC  P_NORMAL  spawn drop                 \ the shell (program 2): no SPAWN/KILL rights, it asks the process server
    0 exit-task ;
