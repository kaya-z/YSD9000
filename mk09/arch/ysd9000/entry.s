; SPDX-License-Identifier: MIT
; entry.s - YSD9000_poc part of the MK09 kernel: vectors, start, trap entries, return to a task, idle loop
;
; A task is suspended with its registers in a frame in kernel memory (ctx[tid], arch.h).  The CPU's kernel stack
; pointer is at the end of the frame of the task that runs, so the exception entry (psw, pc) and the code below
; (usp, r0-r14) build the frame in place.  The handlers run on kstack; the scheduler returns the frame of the
; task to run and the exit code points the stack at it, restores usp and the registers and executes RETI.
        .include "memmap.inc"
        .equ  QUANTUM, 2                 ; the time slice in ticks (kernel.c)

; ---- the vector table (VBR = 0) ----
        .section .vectors, "x"
        .word 0                          ; 0  reset (the boot loader starts __kstart)
        .word xs_illegal, xs_priv, xs_addr, xs_pfault, xs_prot, xs_div0, xs_bus, xs_brk
        .rept 7
        .word xs_bad                     ; 9..15
        .endr
        .word xs_swi                     ; 16 TRAP #0: system calls
        .rept 15
        .word xs_bad                     ; 17..31
        .endr
        .word xs_irq0                    ; 32 timer
        .word xs_irq1                    ; 33 interrupt controller: the UART receiver has data (fast path)
        .rept 30
        .word xs_bad
        .endr

        .text
; While a kernel event runs (everything below the entry stubs, up to `dispatch`) only IRQ1 is open: the receiver interrupt moves the
; characters out of the 16 character FIFO into the kernel's ring (xs_irq1) even during a long system call (a page copy, a program
; load), when 9600 baud would otherwise overrun the FIFO.  The timer interrupt waits until the event is over.
        .macro kopen
        mov   r0,#2
        mtsr  irqmask,r0
        ei
        .endm

; ---- start (the boot loader jumps here: r1 = kernel PPN; MMU on; only the first pages are mapped, read/execute) ----
        .global __kstart
        .align 2
__kstart:
        mov   r8,r1                      ; first frame of the image
        clr   r5
1:      mov   r6,r5
        or    r6,#16                     ; kernel map index
        mov   r7,r8
        add   r7,r5
        or    r7,#0xE000                 ; V W X
        mapw  r6,r7
        inc   r5
        cmp   r5,#K_PAGES
        jne   1b
2:      mov   r6,r5                      ; the pages above the kernel: not mapped (the window is set up when needed)
        or    r6,#16
        clr   r7
        mapw  r6,r7
        inc   r5
        cmp   r5,#15
        jne   2b
        mov   r6,#31                     ; page F: the I/O frame
        mov   r7,#0xC0FF
        mapw  r6,r7
        mov   sp,#_kstack+512
        mov   r5,#___bss_start           ; clear the kernel's bss
        mov   r6,#___bss_end
3:      cmp   r5,r6
        jhs   4f
        clr   r7
        st    r7,[r5]+
        bra   3b
4:      mov   r0,#3
        mtsr  irqmask,r0                 ; IRQ0 (timer) and IRQ1 (UART receiver)
        call  _kmain                     ; returns the frame of the first task
        bra   enter

; ---- trap entries ----
        .macro xstub name, cause
        .align 2
\name:  pushm #0x7FFF
        mfsr  r1,usp
        st    r1,-[sp]
        mov   r1,sp                      ; the frame
        mov   sp,#_kstack+512
        kopen
        mov   r0,#\cause
        st    r0,-[sp]
        st    r1,-[sp]
        call  _k_fault
        bra   dispatch
        .endm
        xstub xs_illegal, 1
        xstub xs_priv, 2
        xstub xs_addr, 3
        xstub xs_pfault, 4
        xstub xs_prot, 5
        xstub xs_div0, 6
        xstub xs_bus, 7
        xstub xs_brk, 8
        xstub xs_bad, 63

        .align 2
xs_swi:
        pushm #0x7FFF
        mfsr  r1,usp
        st    r1,-[sp]
        mov   r1,sp
        mov   sp,#_kstack+512
        kopen
        st    r1,-[sp]
        call  _k_swi                     ; void k_swi(struct frame *)
        bra   dispatch

        .align 2
xs_irq0_full:
        pushm #0x7FFF
        mfsr  r1,usp
        st    r1,-[sp]
        mov   r1,sp
        mov   sp,#_kstack+512
        kopen
        st    r1,-[sp]
        call  _k_irq                     ; void k_irq(struct frame *)
dispatch:
        di                               ; the event is over: nothing may interrupt the scheduler
        mov   r0,#3
        mtsr  irqmask,r0                 ; both interrupts are open again for the task (taken at RETI)
        call  _k_rxcheck                 ; characters that came in during the event: wake the console server
        call  _k_schedule                ; u16 k_schedule(void): the frame of the task to run
enter:
        mov   sp,r0
        mov   r1,[sp]+                   ; usp
        mtsr  usp,r1
        popm  #0x7FFF
        reti


; ---- IRQ0: the timer.  Fast path: most ticks only count.  The state is prepared by k_schedule (kernel.c: fp_ok ...): the running task is a user task
; that stays, nobody sleeps, there is no hook, and its time slice goes on (or is used up and nobody else is READY: it gets a new one).  The tick is
; counted here in a few dozen clocks (ticks, the task's cpu count, slice) and the task goes on with the RETI.  Anything else (a sleeper to wake,
; another task READY at the end of the slice, the stack pointer out of its region ...) takes the full path (k_irq).  Nothing is changed before the
; decision, so the full path counts the tick itself.
        .align 2
xs_irq0:
        pushm #7                         ; r0, r1, r2
        ldb   r0,[_fp_ok]
        tst   r0,r0
        jeq   t_slow
        mov   r0,[sp+8]                  ; the PSW the interrupt saved: from a task?
        and   r0,#0x100
        jeq   t_slow
        mfsr  r0,usp
        cmp   r0,[_fp_lo]
        jlo   t_slow
        cmp   r0,[_fp_hi]
        jhi   t_slow
        ldb   r0,[_fp_hook]
        tst   r0,r0
        jeq   t_nohook
        ldb   r0,[_fp_hcnt]              ; a task hooked the tick: it gets it every HOOKDIV-th tick (the full path)
        dec   r0
        jeq   t_slow
        stb   r0,[_fp_hcnt]
t_nohook:
        ldb   r1,[_slice]
        cmp   r1,#1
        jlo   t_slow                     ; 0: the scheduler's business
        jne   t_dec                      ; > 1: the slice goes on
        ldb   r0,[_fp_alone]             ; 1: used up now; nobody else READY: a new slice
        tst   r0,r0
        jeq   t_slow
        mov   r1,#QUANTUM+1
t_dec:  dec   r1
        stb   r1,[_slice]
        mov   r0,#0x23
        stb   r0,[0xFC90]                ; the timer: acknowledge and arm (bsp_timer_fired)
        mov   r0,[_ticks]
        add   r0,#1
        st    r0,[_ticks]
        mov   r1,[_tickhi]               ; the carry of the 16 bit tick count goes to the high word (the clock of the system, SYS_TICKHI)
        adc   r1,#0
        st    r1,[_tickhi]
        mov   r1,[_fp_cpu]               ; tasks[cur].cpu++
        mov   r0,[r1]
        add   r0,#1
        st    r0,[r1]
        popm  #7
        reti
t_slow: popm  #7
        bra   xs_irq0_full

        ; ---- IRQ1: the UART receiver.  Fast path: every character in the FIFO goes into the ring (rx_ring, kernel.c) in a few hundred clocks.
;      From a task: the full path (k_irq1) wakes the console server.  From the kernel (IRQ1 is open there): only rx_flag is set,
;      k_rxcheck looks at it at the end of the event.  Order: clear the INTC latch first, then look at RX_READY, so a character that
;      arrives in between is seen (its pulse raises IRQ1 again).
        .align 2
xs_irq1:
        pushm #7                         ; r0, r1, r2
        ldb   r0,[0xFCB2]                ; YSD8004 IRQ_STAT bit 1: the storage controller finished a command
        and   r0,#2
        jeq   rx_loop
        stb   r0,[0xFCB2]                ; (r0 = 2) clear the latch of the storage pulse
        mov   r0,#1
        st    r0,[_sd_flag]              ; the disk server is told (from a task: k_irq1, from the kernel: k_rxcheck)
rx_loop:
        mov   r0,#1
        stb   r0,[0xFCB2]                ; YSD8004 IRQ_STAT: clear the RX pulse
        ldb   r0,[0xFC84]                ; YSD8001 STAT
        and   r0,#2
        jeq   rx_done                    ; RX_READY = 0: nothing (more) to read
        ldb   r0,[0xFC82]                ; the byte
        mov   r1,#2
        stb   r1,[0xFC84]                ; W2C RX_READY: pop the FIFO
        mov   r1,[_rx_head]
        mov   r2,r1
        add   r2,#1
        and   r2,#0xFF
        cmp   r2,[_rx_tail]
        jeq   rx_full                    ; head + 1 == tail: the ring is full
        add   r1,#_rx_ring
        stb   r0,[r1]
        st    r2,[_rx_head]              ; publish
        bra   rx_loop
rx_full:mov   r1,[_rx_drop]
        add   r1,#1
        st    r1,[_rx_drop]
        bra   rx_loop
rx_done:mov   r0,[_rx_head]
        cmp   r0,[_rx_tail]
        jeq   sd_chk                     ; the ring is empty
        mov   r0,[sp+8]                  ; the PSW the interrupt saved: from a task or from the kernel?
        and   r0,#0x100
        jne   rx_user
        mov   r0,#1
        st    r0,[_rx_flag]              ; from the kernel: the end of the event takes care of it
rx_ret: popm  #7
        reti
sd_chk: mov   r0,[_sd_flag]               ; a storage interrupt to pass on?
        tst   r0,r0
        jeq   rx_ret
        mov   r0,[sp+8]
        and   r0,#0x100
        jeq   rx_ret                     ; from the kernel: k_rxcheck at the end of the event
        popm  #7
        bra   xs_irq1_full               ; from a task: k_irq1 tells the disk server
rx_user:mov   r0,[_rx_notified]            ; from a task: the console server is told once, until it has taken the characters
        tst   r0,r0
        jne   sd_chk
        mov   r0,#1
        st    r0,[_rx_notified]
        popm  #7                         ; the full entry (k_irq1)
        bra   xs_irq1_full

        .align 2
xs_irq1_full:
        pushm #0x7FFF
        mfsr  r1,usp
        st    r1,-[sp]
        mov   r1,sp
        mov   sp,#_kstack+512
        kopen
        st    r1,-[sp]
        call  _k_irq1                    ; void k_irq1(struct frame *)
        bra   dispatch

; ---- void arch_mapw(u16 index, u16 entry) ----
        .global _arch_mapw
_arch_mapw:
        mov   r0,[sp+2]
        mov   r1,[sp+4]
        mapw  r0,r1
        ret

; ---- the code of the idle task (copied into its page by arch_space_idle) ----
        .global _idle_code
        .global _idle_code_end
        .align 2
_idle_code:
        wait
        bra   _idle_code
_idle_code_end:
