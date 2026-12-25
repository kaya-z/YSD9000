\ ============================================================
\ YSD9000_poc  os/kernel/kernel.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-04  SYS_PROGNAME removed, SYS_ROMREAD dispatched.
\   0.1.0  2026-10-04  Dispatch of the shared-memory calls.
\   0.1.0  2026-10-04  Page faults of the lazy heap go to the pager; dispatch of the pager calls.
\   0.1.0  2026-10-04  Dispatch of SETPM/REAP.
\   0.1.0  2026-10-03  Boot banner (logo, version, mode, memory).
\   0.1.0  2026-10-03  rx_flag check, um_mask.
\   0.1.0  2026-10-03  Dispatch of the new system calls.
\   0.1.0  2026-10-03  Boot mode banner (ROMFS / DOS).
\   0.1.0  2026-10-25  syscall in assembler for the message calls and SYS_YIELD.
\   0.1.0  2026-10-26  SORA has its own version (.sora-ver, 0.2.0), not the version of the project (version.fs).
\   0.1.0  2026-10-26  Banner lines of at most 80 columns (the HDMI screen wrapped them); "SORA: system halted" at shutdown.
\   0.1.0  2026-12-02  The banner: the fourth row of the A of the logo is one column to the right (it was shifted left by one).
\   0.1.0  2026-12-25  The system calls through one table (they were compared one after the other); SYS_GETTID in assembler.
\   0.1.0  2026-12-25  SORA 0.3.0.
\   0.1.0  2026-12-25  SORA 0.3.1: the table of the system calls is a Forth table (CREATE systab), SYS_GETTID is Forth again.
\ ============================================================
\ ===========================================================================
\  SORA: kernel main.  Image = HAL (asm) + portable Forth kernel.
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
include pager.fs
include version.fs                 \ generated from src/common/version.h: : .ver ( -- ) prints the version

: bye ( code -- )  dup 256 = if drop hal-reset then  cr ." SORA: system halted" cr  hal-halt ;     \ code 256 (ysd_shutdown): reset the system instead of stopping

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
    um_mask @ 2 or um_mask !  0 ret! ;
: sys-irq-done ( -- )    um_mask @ 2 or um_mask !  0 ret! ;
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

: sys-shutdown ( -- )   me TCB_FLAGS + @ F_SPAWN and 0= if E_PERM ret! exit then  me 1 reg@ bye ;

: sys-inval ( -- )  E_INVAL ret! ;

: sys-gettid ( -- )  me tid ret! ;

\ The system calls: a table of execution tokens, indexed by the number (the TRAP #0 stub in hal.fs jumps through it).  The first six (messages and
\ SYS_YIELD) are in assembler (ipc.fs).
CREATE systab
    ' sys-send ,         ' sys-recv ,         ' sys-call ,         ' sys-reply ,            \ 0..3
    ' sys-replyrecv ,    ' sys-yield ,        ' sys-exit ,         ' sys-sleep ,            \ 4..7
    ' sys-ticks ,        ' sys-spawn ,        ' sys-irq-attach ,   ' sys-irq-done ,         \ 8..11
    ' sys-sbrk ,         ' sys-setsvc ,       ' sys-getsvc ,       ' sys-gettid ,           \ 12..15
    ' sys-debug ,        ' sys-kill ,         ' sys-ps ,           ' sys-inval ,            \ 16..19
    ' sys-shutdown ,     ' sys-exec ,         ' sys-putdata ,      ' sys-getdata ,          \ 20..23
    ' sys-setpm ,        ' sys-reap ,         ' sys-setpager ,     ' sys-nextfault ,        \ 24..27
    ' sys-mapnew ,       ' sys-resume ,       ' sys-meminfo ,      ' sys-framealloc ,       \ 28..31
    ' sys-framefree ,    ' sys-findva ,       ' sys-mapframe ,     ' sys-romread ,          \ 32..35

\ A not-present page in a task's lazy heap goes to the pager (memory server); any other fault kills the task.
: user-fault ( -- )
    pageable-fault? if forward-fault exit then
    k-fault-report
    me -1 kill-task ;

\ The kernel runs with interrupts on but only IRQ1 open: the UART receive fast path (hal.fs) must be able to run
\ within the 4167 clocks of a character even while a long kernel event is in progress.  It never touches kernel data
\ except rx_flag; the flag is turned into the notification here, with interrupts off, after the event's work.
: rx-check ( -- )  rx_flag @ if  0 rx_flag !  irq-dev  then ;
: kernel-event ( -- )                     \ interrupts and faults (the system calls: xs_trap0 in hal.fs)
    hal-kenter
    k_cause @ case
        X_IRQ0  of irq-timer  endof
        X_IRQ1  of  [ DEBUG ] [IF] ['] ksim-emit 'emit @ >r 'emit ! ." <I" irq1_owner @ ?dup if state@ . then ." >" r> 'emit ! [THEN]  irq-dev    endof
        user-fault
    endcase
    hal-kleave  rx-check
    schedule ;

\ ---- boot -----------------------------------------------------------------------------------------
: make-idle ( -- )
    new-tcb >r
    kbase_ppn @ idle-addr 12 rshift +  PE_RX or  idle-addr 12 rshift  r@ umap-entry!   \ the idle task runs the kernel image (RAM frames in DOS mode, the boot ROM in ROMFS mode)
    P_IDLE r@ >prio !
    idle-addr 0 r@ init-frame
    r@ enq  r> drop ;

: .sora-ver ( -- )  ." 0.3.1" ;          \ the version of SORA (docs/OS.md); the sources carry the version of the project (version.fs)
: banner ( -- )
    cr
    ."    ____    ___   ____      _    " cr
    ."   / ___|  / _ \ |  _ \    / \       SORA microkernel " .sora-ver cr
    ."   \___ \ | | | || |_) |  / _ \      Stack-Oriented Resource Arbiter" cr
    ."    ___) || |_| ||  _ <  / ___ \" cr
    ."   |____/  \___/ |_| \_\/_/   \_\" cr
    cr
    ."   YSD9000_poc: 16-bit CPU, 20-bit address space, 4 MHz" cr
    cr
    ."   boot mode : " boot_mode @ if ." DOS  (OS and programs loaded from the SD card)" else ." ROMFS  (kernel and programs in ROM)" then cr ;
: banner-memory ( -- )
    ."   memory    : " NPAGES 4 * . ." KB RAM, " free_pages @ 4 * . ." KB free" cr cr ;

: boot ( -- )
    kinit-console
    banner
    init-kmap  hal-mmu-on
    init-pages  init-rxring  init-tasks
    banner-memory
    make-idle
    0  F_SPAWN F_IO or F_IRQ or F_EXEC or F_MEM or F_NPU or F_GPU or  P_NORMAL  spawn-task
    dup 0< abort" cannot start init"
    drop
    1 um_mask !                          \ IRQ0 (timer) only; IRQ1 is enabled by the driver that attaches to it (applied by hal-resume)
    schedule ;

CODE main-entry   next
END-CODE
: main  boot ;
