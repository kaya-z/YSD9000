\ ============================================================
\ YSD9000_poc  os/user/init1.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ first user-mode smoke test: runs in user mode, prints through SYS_DEBUG
include ulib.fs
: dstr ( addr len -- )  ?dup if over + swap do i c@ debug-emit loop else drop then ;
: main
    ['] debug-emit 'emit !  10 base !
    ." init: hello from user mode, tid " gettid . cr
    ticks drop ." ticks=" . cr
    50 sleep
    ticks drop ." after sleep ticks=" . cr
    ." spawn(5) -> " 5 0 1 spawn . cr
    0 exit-task ;
