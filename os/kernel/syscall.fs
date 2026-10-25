\ ============================================================
\ YSD9000_poc  os/kernel/syscall.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-04  sbrk shrinks (negative request).
\   0.1.0  2026-10-04  sbrk limit from TCB_BRKLIM.
\   0.1.0  2026-10-04  Lazy sbrk (break overflow fixed), pager death handling.
\   0.1.0  2026-10-04  Exit events and SYS_SETPM/SYS_REAP for the process server.
\   0.1.0  2026-10-03  sbrk limit C000 for the IRQ owner (RX ring page).
\ ============================================================
\ ===========================================================================
\  SORA system calls, task lifecycle, timer
\ ===========================================================================
VARIABLE dead-tid

\ ---- exit events for the process server (SYS_SETPM / SYS_REAP) -------------------------------------------
VARIABLE pg_tcb                          \ the registered pager = memory server (0 = none)
VARIABLE pm_tcb                           \ the registered process server (0 = none)
VARIABLE exq_n  VARIABLE exq_h            \ queued records / index of the oldest
96 BYTES exqbuf                           \ 16 records of 3 words {tid, exit code, program tag}
: exq-slot ( i -- addr )  6 * exqbuf + ;
: exq-push ( tid code tag -- )
    exq_n @ 16 = if 2drop drop exit then                      \ full: the oldest records are kept
    exq_h @ exq_n @ + 15 and exq-slot >r
    r@ 4 + !  r@ 2+ !  r> !  1 exq_n +! ;
: pm-notify ( -- )                        \ records are waiting: wake the server if it sleeps in receive, else leave a pending bit
    pm_tcb @ >r
    r@ state@ S_RECV = if
        r@ TCB_WANT + @ dup ANY = swap HW_TID = or if
            HW_TID r@ 0 reg!  TAG_EXIT r@ 2 reg!  0 r@ 3 reg!  0 r@ 4 reg!  0 r@ 5 reg!
            r> enq exit
        then
    then
    r@ TCB_IRQP + @ 2 or  r> TCB_IRQP + ! ;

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

: post-exit ( tcb code -- )                 \ queue an exit record for the process server and tell it
    pm_tcb @ 0= if 2drop exit then
    over pm_tcb @ = if 0 pm_tcb ! 2drop exit then             \ the process server itself died
    over tid swap  rot TCB_NAME + @  exq-push  pm-notify ;

: kill-task ( tcb code -- )
    2dup post-exit
    over pg_tcb @ = if                                    \ the pager died: nobody can serve the faults any more
        0 pg_tcb !
        NTASKS 1 do  i tcb state@ S_FAULT = if  i tcb -4 recurse  then  loop
    then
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
: brk-shrink ( n -- )                    \ n < 0: the pages above the new break go back to the pool (zeroed again when reused)
    sb-old @ + sb-new !
    sb-new @ me TCB_HEAPLO + @ u< if E_NOMEM ret! exit then      \ not below the start of the heap (also catches wrapping)
    sb-new @ sb-old @ u> if E_NOMEM ret! exit then
    sb-old @ $FFF + 12 rshift  sb-new @ $FFF + 12 rshift         ( endpage startpage )   \ the pages wholly above the new break
    2dup > if
        do
            me TCB_UMAP + i 2* + @ dup PE_V and if
                $FF and dup NPAGES u< if free-page else drop then      \ only frames that came from the pool (state 1)
                0 i me umap-entry!
            else drop then
        loop
    else 2drop then
    sb-new @ me TCB_BRK + !
    me hal-load-umap
    sb-old @ ret! ;

: sys-sbrk ( -- )                        \ r1 = bytes (negative: shrink); returns the old break
    me TCB_BRK + @ sb-old !
    me 1 reg@ dup 0< if brk-shrink exit then
    sb-old @ + sb-new !
    sb-new @ sb-old @ u< if E_NOMEM ret! exit then              \ wrapped around 64 KB
    sb-new @  me TCB_BRKLIM + @  u> if E_NOMEM ret! exit then          \ D000, C000 for the console (its page C is the RX ring), lower with shared memory
    pg_tcb @  me TCB_FLAGS + @ F_MEM and 0=  and if              \ lazy heap: only the break moves, the pager hands out frames on touch
        sb-new @ me TCB_BRK + !  sb-old @ ret! exit
    then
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

: sys-setpm ( -- )                         \ the caller becomes the process server
    me TCB_FLAGS + @ F_SPAWN and 0= if E_PERM ret! exit then
    me pm_tcb !  exq_n @ if pm-notify then  0 ret! ;
: sys-reap ( -- )                          \ r0 = tid of an exited task (0 = none), r2 = exit code, r3 = program tag
    me pm_tcb @ <> if E_PERM ret! exit then
    exq_n @ 0= if 0 ret! exit then
    exq_h @ exq-slot  dup @ ret!  dup 2+ @ me 2 reg!  4 + @ me 3 reg!
    exq_h @ 1+ 15 and exq_h !  -1 exq_n +! ;
