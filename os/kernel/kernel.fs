\ ============================================================
\ YSD9000_poc  os/kernel/kernel.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ ===========================================================================
\  YMK: kernel main.  Image = HAL (asm) + portable Forth kernel.
\ ===========================================================================
include core.fs
0 CONSTANT DEBUG
include defs.fs
include hal.fs
include mem.fs
include task.fs
include ipc.fs
include syscall.fs
include loader.fs

: bye ( code -- )  hal-halt ;

\ ---- kernel console / diagnostics ---------------------------------------------------------
: kinit-console ['] kemit 'emit !  10 base ! ;
: .tid ( tcb -- )  tid . ;
: k-fault-report ( -- )
    ." ** task " me tid . ." faulted: cause " k_cause @ . ." pc=" me TCB_PC + @ h.
    ." addr=" hal-faddr@ h. cr ;
: kpanic ( -- )
    kinit-console
    ." KERNEL PANIC: exception " k_cause @ . ." at pc=" k_epc @ h. ." addr=" hal-faddr@ h. cr
    99 bye ;

\ ---- remaining system calls ------------------------------------------------------------------
: sys-getsvc ( -- )   me 1 reg@ 7 and 2* svc_table + @ ret! ;
: sys-setsvc ( -- )   me tid  me 1 reg@ 7 and 2* svc_table + !  0 ret! ;
: sys-irq-attach ( -- )
    me TCB_FLAGS + @ F_IRQ and 0= if E_PERM ret! exit then
    me irq1_owner !
    hal-irqmask@ 2 or hal-irqmask!  0 ret! ;
: sys-irq-done ( -- )    hal-irqmask@ 2 or hal-irqmask!  0 ret! ;
: sys-debug ( -- )       me 1 reg@ ksim-emit  0 ret! ;
: sys-kill ( -- )
    me TCB_FLAGS + @ F_SPAWN and 0= if E_PERM ret! exit then
    me 1 reg@ dup tid-ok? 0= if drop E_NOTASK ret! exit then
    tcb dup alive? 0= if drop E_DEAD ret! exit then
    dup me = if drop E_INVAL ret! exit then
    -2 kill-task  0 ret! ;
: sys-ps ( -- )                           \ r1 = slot; returns state+256*prio in r0, name in r2..r5 (program id in r2)
    me 1 reg@ dup tid-ok? 0= if drop E_NOTASK ret! exit then
    tcb dup state@ over >prio @ 8 lshift + ret!
    dup TCB_NAME + @ me 2 reg!
    TCB_FLAGS + @ me 3 reg! ;

: sys-progname ( -- )                     \ r1 = program id -> name (8 chars) in r2..r5
    me 1 reg@ dup rom-count u< 0= if drop E_NOTASK ret! exit then
    rom-entry
    [ DEBUG ] [IF] ['] ksim-emit 'emit @ >r 'emit ! ." <pn " dup . dup @ h. dup 2+ @ h. dup 4 + @ h. ." >" r> 'emit ! [THEN]
    dup @ me 2 reg!  dup 2+ @ me 3 reg!  dup 4 + @ me 4 reg!  6 + @ me 5 reg!
    0 ret! ;

: sys-shutdown ( -- )   me TCB_FLAGS + @ F_SPAWN and 0= if E_PERM ret! exit then  me 1 reg@ bye ;

: dbg-hex ( n -- )  ['] ksim-emit 'emit @ >r 'emit ! h2. r> 'emit ! ;
: syscall ( -- )
    [ DEBUG ] [IF]
      ['] ksim-emit 'emit @ >r 'emit !  ." [" me tid . me 0 reg@ . me 1 reg@ . me 2 reg@ . me 3 reg@ . me 4 reg@ . me 5 reg@ . ." ]" r> 'emit !
    [THEN]
    me 0 reg@ case
        SYS_REPLYRECV  of sys-replyrecv endof
        SYS_CALL       of sys-call      endof
        SYS_SEND       of sys-send      endof
        SYS_RECV       of sys-recv      endof
        SYS_REPLY      of sys-reply     endof
        SYS_YIELD      of sys-yield     endof
        SYS_EXIT       of sys-exit      endof
        SYS_SLEEP      of sys-sleep     endof
        SYS_TICKS      of sys-ticks     endof
        SYS_SPAWN      of sys-spawn     endof
        SYS_IRQ_ATTACH of sys-irq-attach endof
        SYS_IRQ_DONE   of sys-irq-done  endof
        SYS_SBRK       of sys-sbrk      endof
        SYS_SETSVC     of sys-setsvc    endof
        SYS_GETSVC     of sys-getsvc    endof
        SYS_GETTID     of me tid ret!   endof
        SYS_DEBUG      of sys-debug     endof
        SYS_KILL       of sys-kill      endof
        SYS_PS         of sys-ps        endof
        SYS_PROGNAME   of sys-progname  endof
        SYS_SHUTDOWN   of sys-shutdown  endof
        E_INVAL ret!
    endcase ;

: user-fault ( -- )                       \ exception in user mode: report and terminate the task
    k-fault-report
    me -1 kill-task ;

: kernel-event ( -- )
    k_cause @ case
        X_TRAP0 of syscall    endof
        X_IRQ0  of irq-timer  endof
        X_IRQ1  of  [ DEBUG ] [IF] ['] ksim-emit 'emit @ >r 'emit ! ." <I" irq1_owner @ ?dup if state@ . then ." >" r> 'emit ! [THEN]  irq-dev    endof
        user-fault
    endcase
    schedule ;

\ ---- boot -----------------------------------------------------------------------------------------
: make-idle ( -- )
    new-tcb >r
    $F0 idle-addr 12 rshift +  PE_RX or  idle-addr 12 rshift  r@ umap-entry!
    P_IDLE r@ >prio !
    idle-addr 0 r@ init-frame
    r@ enq  r> drop ;

: boot ( -- )
    kinit-console
    ." YMK microkernel, YSD9000_poc" cr
    init-kmap  hal-mmu-on
    init-pages  init-tasks
    make-idle
    0  F_SPAWN F_IO or F_IRQ or F_EXEC or  P_NORMAL  spawn-task
    dup 0< abort" cannot start init"
    drop
    1 hal-irqmask!                       \ IRQ0 (timer) only; IRQ1 is enabled by the driver that attaches to it
    schedule ;

CODE main-entry   next
END-CODE
: main  boot ;
