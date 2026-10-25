\ ============================================================
\ YSD9000_poc  os/user/ulib.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ ===========================================================================
\  User-mode Forth library: system call words over the SORA ABI
\    messages are (tag w1 w2 w3) in r2..r5;  peer in r1;  syscall number in r0
\ ===========================================================================
include core.fs
include defs.fs

\  (trap) ( tag w1 w2 w3 peer nr -- sender tag w1 w2 w3 )
CODE (trap)
        mov   r0,tos
        mov   r1,[sp]+
        mov   r5,[sp]+
        mov   r4,[sp]+
        mov   r3,[sp]+
        mov   r2,[sp]+
        trap  #0
        st    r0,-[sp]
        st    r2,-[sp]
        st    r3,-[sp]
        st    r4,-[sp]
        mov   tos,r5
        next
END-CODE

: 4drop      2drop 2drop ;
: send       ( tag w1 w2 w3 dest -- status )                SYS_SEND (trap) 4drop ;
: recv       ( from -- sender tag w1 w2 w3 )                >r 0 0 0 0 r> SYS_RECV (trap) ;
: call       ( tag w1 w2 w3 dest -- status tag w1 w2 w3 )   SYS_CALL (trap) ;
: reply      ( tag w1 w2 w3 dest -- status )                SYS_REPLY (trap) 4drop ;
: replyrecv  ( tag w1 w2 w3 dest -- sender tag w1 w2 w3 )   SYS_REPLYRECV (trap) ;
: sys1       ( a nr -- r0 )     >r >r 0 0 0 0 r> r> (trap) 4drop ;     \ one argument in r1
: yield      0 SYS_YIELD sys1 drop ;
: exit-task  ( code -- )        SYS_EXIT sys1 drop ;
: sleep      ( ticks -- )       SYS_SLEEP sys1 drop ;
: ticks      ( -- lo hi )       0 0 0 0 0 SYS_TICKS (trap) drop drop drop ;
: gettid     ( -- tid )         0 SYS_GETTID sys1 ;
: sbrk       ( n -- oldbreak )  SYS_SBRK sys1 ;
: spawn      ( id flags prio -- tid )   rot >r 0 0 r> SYS_SPAWN (trap) 4drop ;
: irq-attach ( -- status )      1 SYS_IRQ_ATTACH sys1 ;
: irq-done   ( -- status )      1 SYS_IRQ_DONE sys1 ;
: setsvc     ( svc -- )         SYS_SETSVC sys1 drop ;
: getsvc     ( svc -- tid )     SYS_GETSVC sys1 ;
: sys-kill   ( tid -- status )  SYS_KILL sys1 ;
: debug-emit ( c -- )           SYS_DEBUG sys1 drop ;
: bye        ( code -- )        exit-task ;
: exit_task  ( -- )             0 exit-task ;     \ referenced by the start-up thread (user_start.s)
