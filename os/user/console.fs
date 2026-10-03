\ ============================================================
\ YSD9000_poc  os/user/console.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ ===========================================================================
\  Console server: user-mode driver for the YSD8001 UART (+ YSD8004 interrupt controller)
\    - owns the I/O page mapping and IRQ1; the kernel turns the interrupt into a message from HW
\    - clients talk to it through IPC (see svc.fs)
\ ===========================================================================
include ulib.fs
include svc.fs
0 CONSTANT DEBUGC

$FC80 CONSTANT UART_TX
$FC82 CONSTANT UART_RX
$FC84 CONSTANT UART_STAT
$FCB2 CONSTANT IRQ_STAT
$FCB4 CONSTANT IRQ_MASK

: tx-wait   begin UART_STAT c@ 1 and until ;
: tx        ( c -- )  tx-wait UART_TX c! ;

256 BYTES rxbuf
VARIABLE rxhead
VARIABLE rxtail
VARIABLE rxcount
VARIABLE reader                   \ tid of a client parked in GETC (0 = none)
6 BYTES wbuf

VARIABLE m-from  VARIABLE m-tag  VARIABLE m-w1  VARIABLE m-w2  VARIABLE m-w3
VARIABLE r-tag   VARIABLE r-w1   VARIABLE r-w2  VARIABLE r-w3   VARIABLE r-dest  VARIABLE r-valid

: rx-put ( c -- )
    rxcount @ 256 < if  rxbuf rxhead @ + c!  rxhead @ 1+ 255 and rxhead !  1 rxcount +!  else drop then ;
: rx-get ( -- c )
    rxbuf rxtail @ + c@  rxtail @ 1+ 255 and rxtail !  -1 rxcount +! ;

: set-reply ( tag dest -- )   r-dest !  r-tag !  0 r-w1 !  0 r-w2 !  0 r-w3 !  1 r-valid ! ;

: rx-irq ( -- )
    \ YSD8004 latches the RX pulse: drain the UART, clear IRQ_STAT, then re-check RX_READY so that a
    \ character arriving between the two steps cannot be lost (its pulse would have been cleared)
    begin
        begin UART_STAT c@ 2 and while  UART_RX c@ rx-put  2 UART_STAT c!  repeat
        $FF IRQ_STAT c!
        UART_STAT c@ 2 and 0=
    until
    [ DEBUGC ] [IF] 82 debug-emit rxcount @ 48 + debug-emit reader @ 48 + debug-emit [THEN]
    irq-done drop
    reader @ if  rxcount @ if  rx-get reader @ set-reply  0 reader !  then then ;

: do-write ( -- )
    m-w1 @ wbuf !  m-w2 @ wbuf 2+ !  m-w3 @ wbuf 4 + !
    m-tag @ 8 rshift 6 min 0 ?do  wbuf i + c@ tx  loop
    0 m-from @ set-reply ;

: process ( sender tag w1 w2 w3 -- )
    m-w3 !  m-w2 !  m-w1 !  m-tag !  m-from !
    0 r-valid !
    m-from @ HW_TID = if  rx-irq exit  then
    m-tag @ 255 and case
        CON_PUTC  of  m-w1 @ tx  0 m-from @ set-reply  endof
        CON_WRITE of  do-write  endof
        CON_GETC  of
            [ DEBUGC ] [IF] 71 debug-emit rxcount @ 48 + debug-emit [THEN]
            rxcount @ if  rx-get m-from @ set-reply
            else  m-from @ reader !  then
        endof
        E_INVAL m-from @ set-reply
    endcase ;

: serve ( -- )
    ANY recv process
    begin
        r-valid @ if  r-tag @ r-w1 @ r-w2 @ r-w3 @ r-dest @ replyrecv
        else  ANY recv  then
        process
    again ;

: main
    0 rxhead !  0 rxtail !  0 rxcount !  0 reader !
    irq-attach drop
    SVC_CONSOLE setsvc
    serve ;
