\ ============================================================
\ YSD9000_poc  os/user/init.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ init: starts the system servers and the shell, then exits
include ulib.fs
: svc-wait ( svc -- tid )  begin dup getsvc ?dup 0= while 2 sleep repeat nip ;
: main
    ['] debug-emit 'emit !  10 base !
    ." init: starting servers" cr
    1  F_IO F_IRQ or  P_SERVER  spawn dup 0< abort" init: cannot start console"
    drop
    SVC_CONSOLE svc-wait drop
    ." init: console is up" cr
    2  F_SPAWN F_EXEC or  P_NORMAL  spawn drop      \ the shell (program 2)
    0 exit-task ;
