\ ============================================================
\ YSD9000_poc  os/kernel/task.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-04  TCB serial numbers.
\   0.1.0  2026-10-04  svc_table for 8 services, new-tcb hands out slots round-robin.
\   0.1.0  2026-10-03  tcbs for 16 tasks.
\ ============================================================
\ ===========================================================================
\  YMK tasks: TCB table, ready queues, scheduler
\ ===========================================================================
2048 BYTES tcbs                       \ NTASKS * TCB_SIZE
8 BYTES rq_head                       \ ready queues, one per priority class (4)
8 BYTES rq_tail
VARIABLE serial_ctr                   \ source of TCB_SERIAL numbers
VARIABLE next_slot                     \ where new-tcb starts looking
VARIABLE ticks
VARIABLE ready_mask             \ bit p set <=> ready queue p is not empty
VARIABLE nsleepers              \ number of tasks in S_SLEEP
16 BYTES prio_of_mask           \ lowest set bit of a 4-bit mask -> priority (99 if none)
VARIABLE ticks_hi
VARIABLE irq1_owner
16 BYTES svc_table                    \ well known services -> tid

: tcb     ( tid -- addr )  7 lshift tcbs + ;
: tid     ( tcb -- tid )   tcbs - 7 rshift ;
: >state  TCB_STATE + ;
: >prio   TCB_PRIO + ;
: >next   TCB_NEXT + ;
: >slice  TCB_SLICE + ;
: state@  >state @ ;
: me      cur_tcb @ ;
: ctx     ( tcb n -- addr )  2* + TCB_CTX + ;
: reg@    ( tcb n -- v )     ctx @ ;
: reg!    ( v tcb n -- )     ctx ! ;
: ret!    ( v -- )           me 0 reg! ;
: tid-ok? ( tid -- f )       dup 0 > swap NTASKS < and ;
: alive?  ( tcb -- f )       state@ dup S_FREE <> swap S_DEAD <> and ;
: msg-copy ( from to -- )    4 0 do over i 2+ reg@ over i 2+ reg! loop 2drop ;

\ ---- ready queues -----------------------------------------------------------------
VARIABLE q-tcb
VARIABLE q-off
VARIABLE ul-tcb
VARIABLE ul-prev
VARIABLE ul-cur
: enq ( tcb -- )
    dup q-tcb !  S_READY over >state !  0 over >next !
    >prio @ 2* q-off !
    q-off @ rq_tail + @ ?dup
    if   q-tcb @ swap >next !
    else q-tcb @ q-off @ rq_head + !
    then
    q-tcb @ q-off @ rq_tail + !
    1 q-tcb @ >prio @ lshift ready_mask @ or ready_mask ! ;

: deq ( prio -- tcb | 0 )
    2* q-off !
    q-off @ rq_head + @ dup 0= if exit then
    dup >next @ dup q-off @ rq_head + !
    0= if  0 q-off @ rq_tail + !  1 q-off @ 2/ lshift invert ready_mask @ and ready_mask !  then ;

: unlink-ready ( tcb -- )                  \ remove from its ready queue (used when killing)
    ul-tcb !
    4 0 do
        0 ul-prev !
        i 2* rq_head + @ ul-cur !
        begin ul-cur @ while
            ul-cur @ ul-tcb @ = if
                ul-cur @ >next @
                ul-prev @ if  dup ul-prev @ >next !  else  dup i 2* rq_head + !  then
                drop
                i 2* rq_tail + @ ul-tcb @ = if  ul-prev @ i 2* rq_tail + !  then
                i 2* rq_head + @ 0= if  1 i lshift invert ready_mask @ and ready_mask !  then
                unloop exit
            then
            ul-cur @ ul-prev !  ul-cur @ >next @ ul-cur !
        repeat
    loop ;

: best-prio ( -- p )   ready_mask @ prio_of_mask + c@ ;
: pick-next ( -- tcb ) 4 0 do i deq ?dup if unloop exit then loop 0 ;

VARIABLE cp
VARIABLE bp
: preempt? ( cur -- f )
    dup >prio @ cp !  best-prio bp !
    >slice @ 0=  bp @ cp @ <= and
    bp @ cp @ < or ;

: run ( tcb -- )                           \ make `tcb` the current task and enter it (never returns)
    dup cur_tcb !  S_RUN over >state !
    SLICE_TICKS over >slice !
    dup hal-load-umap
    hal-resume ;

: schedule ( -- )                          \ choose the next task to run (never returns)
    me ?dup if
        dup state@ S_RUN = if
            dup preempt? 0= if
                dup >slice @ 0= if SLICE_TICKS over >slice ! then
                hal-resume
            then
            enq
        else drop then
    then
    pick-next dup 0= abort" no runnable task"
    run ;

\ ---- task slots ---------------------------------------------------------------------
: new-tcb ( -- tcb | 0 )                  \ next free slot after the last one handed out (tids are not reused at once)
    NTASKS 1 do
        next_slot @ i + 1-  dup NTASKS < 0= if NTASKS 1- - then      ( slot 1..NTASKS-1 )
        dup tcb state@ S_FREE = if
            dup 1+ dup NTASKS < 0= if drop 1 then  next_slot !
            dup tcb dup TCB_SIZE 2/ 0 wfill
            swap over TCB_TID + !
            serial_ctr @ 1+ dup serial_ctr !  over TCB_SERIAL + !
            unloop exit
        then drop
    loop 0 ;

: init-tasks ( -- )
    tcbs NTASKS TCB_SIZE * 2/ 0 wfill
    rq_head 8 0 fill  rq_tail 8 0 fill
    svc_table 16 0 fill
    1 next_slot !  0 ticks !  0 ticks_hi !  0 irq1_owner !  0 cur_tcb !  0 ready_mask !  0 nsleepers !
    16 1 do  i 1 and if 0 else i 2 and if 1 else i 4 and if 2 else 3 then then then  i prio_of_mask + c!  loop
    99 prio_of_mask c! ;

: init-frame ( entry usp tcb -- )          \ first-run context: user mode, interrupts enabled
    >r
    r@ TCB_USP + !
    r@ TCB_PC + !
    $0110 r@ TCB_PSW + !
    r> drop ;

: umap-entry! ( entry vpage tcb -- )  swap 2* + TCB_UMAP + ! ;

\ data pages are RW; programs with F_EXEC (self-compiling environments such as the shell) get RWX
: data-pe ( tcb -- bits )  TCB_FLAGS + @ F_EXEC and if PE_RW PE_X or else PE_RW then ;
