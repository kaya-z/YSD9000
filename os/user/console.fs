\ ============================================================
\ YSD9000_poc  os/user/console.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-03  Reads the UART receive ring instead of the UART.
\   0.1.0  2026-10-25  CON_POLL.
\ ============================================================
\ ===========================================================================
\  Console server: user-mode driver for the YSD8001 UART (transmit) and the receive ring
\    - owns the I/O page mapping and IRQ1; the kernel reads received bytes into the ring (fast path) and sends a message from HW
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
: tx-raw    ( c -- )  tx-wait UART_TX c! ;
: tx        ( c -- )  dup 10 = if 13 tx-raw then tx-raw ;     \ LF -> CR LF

\ UART receive ring, filled by the kernel's IRQ1 fast path (hal.fs): head/tail words and 256 data bytes in page C
$C000 CONSTANT RING_HEAD
$C002 CONSTANT RING_TAIL
$C010 CONSTANT RING_DATA
VARIABLE reader                   \ tid of a client parked in GETC (0 = none)
6 BYTES wbuf

VARIABLE m-from  VARIABLE m-tag  VARIABLE m-w1  VARIABLE m-w2  VARIABLE m-w3
VARIABLE r-tag   VARIABLE r-w1   VARIABLE r-w2  VARIABLE r-w3   VARIABLE r-dest  VARIABLE r-valid

: rxcount ( -- n )  RING_HEAD @ RING_TAIL @ - 255 and ;
: rx-get ( -- c )
    RING_TAIL @ dup RING_DATA + c@  swap 1+ 255 and RING_TAIL ! ;

: set-reply ( tag dest -- )   r-dest !  r-tag !  0 r-w1 !  0 r-w2 !  0 r-w3 !  1 r-valid ! ;

: rx-irq ( -- )                \ notification from the kernel: a received byte is waiting in the ring
    reader @ if  rxcount if  rx-get reader @ set-reply  0 reader !  then then ;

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
            rxcount if  rx-get m-from @ set-reply
            else  m-from @ reader !  then
        endof
        CON_POLL  of  rxcount m-from @ set-reply  endof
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
    0 reader !
    irq-attach drop
    SVC_CONSOLE setsvc
    serve ;
