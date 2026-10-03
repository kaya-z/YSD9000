\ ============================================================
\ YSD9000_poc  os/kernel/syscall.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-03  sbrk limit C000 for the IRQ owner (RX ring page).
\ ============================================================
\ ===========================================================================
\  YMK system calls, task lifecycle, timer
\ ===========================================================================
VARIABLE dead-tid

: release-as ( tcb -- )                  \ give back the private RAM frames of an address space
    16 0 do
        dup TCB_UMAP + i 2* + @
        dup PE_V and if
            $FF and dup NPAGES < if free-page else drop then
        else drop then
    loop drop ;

: wake-blocked-on ( tid -- )             \ tasks waiting for a task that died get an error
    dead-tid !
    NTASKS 1 do
        i tcb dup state@ dup S_SEND = swap S_REPLY = or
        over TCB_PEER + @ dead-tid @ = and
        if  E_DEAD over 0 reg!  enq  else drop then
    loop ;

: kill-task ( tcb code -- )
    over TCB_EXIT + !                                     ( tcb )
    dup state@ S_READY = if dup unlink-ready then
    dup state@ S_SLEEP = if -1 nsleepers +! then
    irq1_owner @ over = if 0 irq1_owner ! then
    dup release-as
    dup tid wake-blocked-on
    S_FREE swap >state ! ;

: sys-exit ( -- )   me me 1 reg@ kill-task ;

: sys-yield ( -- )  0 ret!  me enq ;

: sys-sleep ( -- )
    me 1 reg@ ?dup 0= if 0 ret! me enq exit then
    ticks @ + me TCB_WAKE + !
    0 ret!  S_SLEEP me >state !  1 nsleepers +! ;

: wake-sleepers ( -- )
    nsleepers @ 0= if exit then
    NTASKS 1 do
        i tcb dup state@ S_SLEEP = if
            ticks @ over TCB_WAKE + @ - 0< 0= if  0 over 0 reg!  enq  -1 nsleepers +!  else drop then
        else drop then
    loop ;

: irq-timer ( -- )
    hal-timer-ack
    1 ticks +!  ticks @ 0= if 1 ticks_hi +! then
    wake-sleepers
    me ?dup if  dup state@ S_RUN = if  dup >slice @ 0> if -1 swap >slice +! else drop then  else drop then  then ;

: sys-ticks ( -- )   ticks @ ret!  ticks_hi @ me 2 reg! ;

VARIABLE sb-old
VARIABLE sb-new
: sys-sbrk ( -- )                        \ r1 = bytes; returns the old break
    me TCB_BRK + @ sb-old !
    sb-old @ me 1 reg@ + sb-new !
    sb-new @  me TCB_FLAGS + @ F_IRQ and if $C000 else $D000 then  u> if E_NOMEM ret! exit then      \ the console's page C is the RX ring
    sb-new @ $FFF + 12 rshift  sb-old @ $FFF + 12 rshift         ( endpage startpage )
    2dup > if
        do
            alloc-page dup 0= if drop E_NOMEM ret! unloop exit then
            me data-pe or  i me umap-entry!
        loop
    else 2drop then
    sb-new @ me TCB_BRK + !
    me hal-load-umap                         \ the running task keeps its hardware map: refresh it
    sb-old @ ret! ;
