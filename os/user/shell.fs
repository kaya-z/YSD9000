\ ============================================================
\ YSD9000_poc  os/user/shell.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ ===========================================================================
\  YMK shell: an interactive Forth running in user mode; talks to the console server by IPC.
\  Commands:  ps  progs  run <name>  uptime  sleep  kill  shutdown  help   (+ the whole Forth)
\ ===========================================================================
include ulib.fs
include svc.fs
include outer.fs

\ ---- console client --------------------------------------------------------------------
VARIABLE con-tid
6 BYTES obuf
VARIABLE olen

: con-call ( tag w1 w2 w3 -- status tag w1 w2 w3 )
    con-tid @ 0= if begin SVC_CONSOLE getsvc dup con-tid ! until then
    con-tid @ call ;
: pack     ( lo hi -- w )  8 lshift or ;
: obuf@    ( i -- w )      dup obuf + c@ swap 1+ obuf + c@ pack ;
: flush    ( -- )
    olen @ if
        olen @ 8 lshift CON_WRITE or  0 obuf@  2 obuf@  4 obuf@  con-call 4drop drop
        0 olen !
    then ;
: shell-emit ( c -- )
    dup obuf olen @ + c!  1 olen +!
    10 = olen @ 6 = or if flush then ;
: shell-key  ( -- c )   flush  CON_GETC 0 0 0 con-call drop drop drop nip ;

\ ---- program table ----------------------------------------------------------------------
8 BYTES pname
: progname ( id -- status )                     \ name of ROM program `id` into pname
    >r 0 0 0 0 r> SYS_PROGNAME (trap)
    pname 6 + !  pname 4 + !  pname 2+ !  pname ! ;
: .pname   8 0 do pname i + c@ ?dup if emit else leave then loop ;
: progs    ( -- )   0 begin dup progname 0= while  dup . .pname cr 1+ repeat drop ;
: pname=   ( caddr -- f )
    dup c@ >r
    r@ 8 > if drop r> drop false exit then
    r@ 0 ?do dup 1+ i + c@ lc  pname i + c@ lc <> if drop unloop r> drop false exit then loop
    drop  r@ 8 = if r> drop true exit then
    pname r> + c@ 0= ;
VARIABLE want
: prog-id  ( caddr -- id | -1 )
    want !  0
    begin dup progname 0= while
        want @ pname= if exit then
        1+
    repeat drop -1 ;

\ ---- commands -------------------------------------------------------------------------------
: task-live? ( tid -- f )   SYS_PS sys1 dup 0< if drop false else 255 and 0<> then ;
: wait-exit  ( tid -- )     begin dup task-live? while 1 sleep repeat drop ;
: run        ( "name" -- )
    bl word dup c@ 0= if drop ." usage: run <program>" cr exit then
    prog-id dup 0< if drop ." no such program (try: progs)" cr exit then
    F_SPAWN P_NORMAL spawn dup 0< if drop ." cannot start program" cr exit then
    wait-exit ;
: .state   ( s -- )
    case 1 of ." ready" endof 2 of ." run  " endof 3 of ." send " endof 4 of ." recv " endof
         5 of ." reply" endof 6 of ." sleep" endof 7 of ." dead " endof
         dup . endcase ;
VARIABLE p0
VARIABLE p2
: ps-row   ( slot -- )
    >r 0 0 0 0 r@ SYS_PS (trap) drop drop drop p2 ! p0 !
    p0 @ 255 and if
        r@ . space  p0 @ 255 and .state space  p0 @ 8 rshift . space
        r@ 1 = if ." idle" else p2 @ progname drop .pname then cr
    then r> drop ;
: ps       ." tid state prio program" cr  8 1 do i ps-row loop ;
: uptime   ticks drop . ." ticks (100 Hz)" cr ;
: shutdown  0 0 0 0 0 SYS_SHUTDOWN (trap) 4drop drop ;
: help
    ." commands: ps  progs  run <prog>  uptime  sleep  kill  words  shutdown" cr
    ." plus standard Forth: 1 2 + .   : sq dup * ;   5 sq .   see 'words'" cr ;
: kill     ( tid -- )  sys-kill drop ;

: main
    ['] shell-emit 'emit !  ['] shell-key 'key !  10 base !
    udict dp !  sys-latest @ latest !  0 state !  0 olen !  0 con-tid !
    ." YMK shell (Forth, user mode). Type 'help'." cr
    quit ;

4096 BYTES udict
CREATE sys-latest latest-link
