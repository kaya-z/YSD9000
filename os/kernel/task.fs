\ ============================================================
\ YSD9000_poc  os/kernel/task.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-04  TCB serial numbers.
\   0.1.0  2026-10-04  svc_table for 8 services, new-tcb hands out slots round-robin.
\   0.1.0  2026-10-03  tcbs for 16 tasks.
\   0.1.0  2026-10-25  Ready queues and the scheduler (enq, schedule) in assembler.
\   0.1.0  2026-12-25  schedule: the loop over the 16 page map entries unrolled.
\ ============================================================
\ ===========================================================================
\  SORA tasks: TCB table, ready queues, scheduler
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
VARIABLE ul-tcb
VARIABLE ul-prev
VARIABLE ul-cur

\ The ready queues and the scheduler are in assembler (the registers of the Forth machine are not touched: r0..r9 are free).
\   y_enq   r5 = tcb (clobbers r0, r6, r7)      put the task at the end of the ready queue of its priority class
\   y_pick  -> r1 = the first task of the best class taken out of its queue, or 0 (clobbers r0, r2, r3)
ASM:
        .text
        .align 2
y_enq:  mov   r0,#k_s_ready
        st    r0,[r5+k_tcb_state]
        clr   r0
        st    r0,[r5+k_tcb_next]
        mov   r6,[r5+k_tcb_prio]
        mov   r7,r6
        shl   r7,#1                     ; byte offset in rq_head / rq_tail
        mov   r0,[r7+v_rq_tail]
        tst   r0,r0
        jeq   1f
        st    r5,[r0+k_tcb_next]        ; behind the last one
        bra   2f
1:      st    r5,[r7+v_rq_head]         ; the queue was empty
2:      st    r5,[r7+v_rq_tail]
        mov   r0,#1
        shl   r0,r6
        or    r0,[v_ready_mask]
        st    r0,[v_ready_mask]
        ret

y_pick: mov   r3,[v_ready_mask]
        ldb   r3,[r3+v_prio_of_mask]    ; best class (99: none)
        clr   r1
        cmp   r3,#4
        jhs   2f
        shl   r3,#1
        mov   r1,[r3+v_rq_head]
        mov   r0,[r1+k_tcb_next]
        st    r0,[r3+v_rq_head]
        tst   r0,r0
        jne   2f
        st    r0,[r3+v_rq_tail]         ; the queue is empty now: clear its bit in ready_mask
        shr   r3,#1
        mov   r2,#1
        shl   r2,r3
        not   r2
        and   r2,[v_ready_mask]
        st    r2,[v_ready_mask]
2:      ret
;ASM

CODE enq  ( tcb -- )
        mov   r5,tos
        mov   tos,[sp]+
        call  y_enq
        next
END-CODE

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

: no-runnable-task ( -- )  1 abort" no runnable task" ;

\ schedule ( -- )   choose the next task to run (never returns).  The task that was running goes to the end of its ready queue
\ when its time slice is used up and a task of the same class is waiting, or when a task of a better class is ready.
CODE schedule
        mov   r1,[v_cur_tcb]
        tst   r1,r1
        jeq   5f                        ; nobody runs (the first call)
        mov   r0,[r1+k_tcb_state]
        cmp   r0,#k_s_run
        jne   5f                        ; it has blocked or died
        mov   r2,[r1+k_tcb_prio]        ; its class
        mov   r3,[v_ready_mask]
        ldb   r3,[r3+v_prio_of_mask]    ; the best waiting class (99: none)
        cmp   r3,r2
        jlo   4f                        ; a better class: preempt
        mov   r0,[r1+k_tcb_slice]
        jhi   3f                        ; (worse class: keep running)
        tst   r0,r0
        jeq   4f                        ; same class and the slice is used up
3:      tst   r0,r0
        jne   2f
        mov   r0,#k_slice_ticks
        st    r0,[r1+k_tcb_slice]
2:      mov   r0,r1
        bra   y_resume
4:      mov   r5,r1
        call  y_enq
5:      call  y_pick
        tst   r1,r1
        jne   6f
        mov   ip,#y_nort
        next
6:      st    r1,[v_cur_tcb]            ; run it
        mov   r0,#k_s_run
        st    r0,[r1+k_tcb_state]
        mov   r0,#k_slice_ticks
        st    r0,[r1+k_tcb_slice]
        lea   r4,[r1+k_tcb_umap]        ; its page map into the hardware
        clr   r2
        .rept 16
        mov   r0,[r4]+
        mapw  r2,r0
        inc   r2
        .endr
        mov   r0,r1
        bra   y_resume
END-CODE
ASM:
        .align 2
y_nort: .word {no-runnable-task}, {halt}
;ASM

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
