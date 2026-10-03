\ ============================================================
\ YSD9000_poc  os/kernel/ipc.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-04  TAG_FAULT notification (take-irq bit 2).
\   0.1.0  2026-10-04  TAG_EXIT notification (take-irq bit 1).
\   0.1.0  2026-10-03  irq-dev no longer masks the line.
\ ============================================================
\ ===========================================================================
\  YMK IPC: synchronous rendezvous messages (tag + 3 words in r2..r5), call/reply, IRQ notification
\    r0 = syscall number / (on return) status or sender,  r1 = peer
\ ===========================================================================
$F000 CONSTANT TAG_IRQ                   \ notification tag: TAG_IRQ + irq number
$F200 CONSTANT TAG_FAULT                 \ notification to the pager: page faults are waiting (see SYS_NEXTFAULT)
$F100 CONSTANT TAG_EXIT                  \ notification to the process server: a task exited (see SYS_REAP)

VARIABLE tw
VARIABLE td

: sendq-append ( who dest -- )
    td ! tw !
    0 tw @ >next !
    td @ TCB_SENDQT + @ ?dup
    if   tw @ swap >next !
    else tw @ td @ TCB_SENDQ + !
    then
    tw @ td @ TCB_SENDQT + ! ;

VARIABLE sq-prev
VARIABLE sq-cur
VARIABLE sq-want
VARIABLE sq-dest
: sendq-take ( dest want -- who | 0 )    \ remove the first queued sender matching `want` (ANY or a tid)
    sq-want !  dup sq-dest !
    0 sq-prev !
    TCB_SENDQ + @ sq-cur !
    begin sq-cur @ while
        sq-want @ ANY =  sq-cur @ tid sq-want @ =  or
        if
            sq-cur @ >next @
            sq-prev @ if  dup sq-prev @ >next !  else  dup sq-dest @ TCB_SENDQ + !  then
            drop
            sq-dest @ TCB_SENDQT + @ sq-cur @ = if  sq-prev @ sq-dest @ TCB_SENDQT + !  then
            sq-cur @ exit
        then
        sq-cur @ sq-prev !  sq-cur @ >next @ sq-cur !
    repeat 0 ;

: deliver ( from to -- )                 \ copy message, receiver's r0 := sender tid
    2dup msg-copy  swap tid swap 0 reg! ;

: receiver-ready? ( dest me-tid -- f )
    over state@ S_RECV <> if 2drop false exit then
    swap TCB_WANT + @
    dup ANY = if 2drop true exit then
    = ;

: block-send ( dest-tcb -- )
    dup tid me TCB_PEER + !
    S_SEND me >state !
    me swap sendq-append ;

: sys-send ( -- )
    me 1 reg@ dup tid-ok? 0= if drop E_NOTASK ret! exit then
    tcb dup alive? 0= if drop E_DEAD ret! exit then
    dup me tid receiver-ready? if
        me over deliver  enq  0 ret!
    else block-send then ;

: sys-call ( -- )
    me 1 reg@ dup tid-ok? 0= if drop E_NOTASK ret! exit then
    tcb dup alive? 0= if drop E_DEAD ret! exit then
    dup me tid receiver-ready? if
        me over deliver  enq
        S_REPLY me >state !
        me 1 reg@ me TCB_PEER + !
    else block-send then ;

: sys-reply ( -- )
    me 1 reg@ dup tid-ok? 0= if drop E_NOTASK ret! exit then
    tcb dup state@ S_REPLY =  over TCB_PEER + @ me tid =  and 0= if drop E_PERM ret! exit then
    me over msg-copy  0 over 0 reg!  enq  0 ret! ;

: take-irq ( -- f )                      \ complete a receive with a pending notification (interrupt, or exit event)
    me TCB_IRQP + @ ?dup 0= if false exit then
    dup 2 and if                                          \ bit 1: a process exited (only the process server has it)
        2 - me TCB_IRQP + !
        HW_TID me 0 reg!  TAG_EXIT me 2 reg!  0 me 3 reg!  0 me 4 reg!  0 me 5 reg!
        true exit
    then
    dup 4 and if                                          \ bit 2: page faults for the pager
        4 - me TCB_IRQP + !
        HW_TID me 0 reg!  TAG_FAULT me 2 reg!  0 me 3 reg!  0 me 4 reg!  0 me 5 reg!
        true exit
    then
    drop  0 me TCB_IRQP + !
    HW_TID me 0 reg!  TAG_IRQ 1+ me 2 reg!  0 me 3 reg!  0 me 4 reg!  0 me 5 reg!
    true ;

: complete-from-sender ( who -- )
    dup me deliver
    dup 0 reg@ SYS_CALL = if  S_REPLY swap >state !
    else  0 over 0 reg!  enq  then ;

: do-recv ( want -- )
    dup ANY =  over HW_TID =  or if  take-irq if drop exit then  then
    me over sendq-take ?dup if  nip complete-from-sender exit  then
    me TCB_WANT + !
    S_RECV me >state ! ;

: sys-recv ( -- )       me 1 reg@ do-recv ;
: sys-replyrecv ( -- )  me 1 reg@ -1 <> if sys-reply then  ANY do-recv ;

\ ---- interrupt notification --------------------------------------------------------
: notify-now ( tcb -- )
    HW_TID over 0 reg!  TAG_IRQ 1+ over 2 reg!
    0 over 3 reg!  0 over 4 reg!  0 over 5 reg!
    enq ;

: irq-dev ( -- )                         \ IRQ1 (YSD8004): forward to the attached driver task
    irq1_owner @ ?dup 0= if exit then
    dup state@ S_RECV = if
        dup TCB_WANT + @ dup ANY = swap HW_TID = or if  notify-now exit  then
    then
    1 swap TCB_IRQP + ! ;
