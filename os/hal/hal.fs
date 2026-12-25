\ ============================================================
\ YSD9000_poc  os/hal/hal.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-03  IRQ1 fast path (UART receive ring), kernel runs with IRQ1 open (hal-kenter/kleave).
\   0.1.0  2026-10-25  y_resume entry for the scheduler.
\   0.1.0  2026-10-26  IRQ0 fast path (the timer tick counted in the stub).
\   0.1.0  2026-12-25  TRAP #0 goes to the code of the system call without the Forth kernel event.
\   0.1.0  2026-12-25  wmove and wfill: 8 words per turn.  TRAP #0 jumps through the Forth table systab.
\ ============================================================
\ ===========================================================================
\  HAL for YSD9000_poc: everything machine dependent in the microkernel.
\    - interrupt / trap vector table and entry stubs  (register save into the TCB frame)
\    - context restore (RETI), MMU map access, timer acknowledge, UART console for kernel messages
\  The portable kernel only uses the HAL words listed at the end of this file.
\ ===========================================================================

VARIABLE cur_tcb          \ currently running task (TCB address)
VARIABLE um_mask          \ IRQMASK while a task runs (bit0 timer, bit1 IRQ1 once a driver attached); in the kernel only IRQ1 is open
VARIABLE rx_flag          \ set by the IRQ1 fast path when it interrupted the kernel: the kernel turns it into a notification
VARIABLE k_cause          \ cause recorded by the entry stubs
VARIABLE k_epc            \ pc of the interrupted instruction (kernel-mode exceptions)

ASM:
        .section .vectors, "x"
        .word __reset                 ; 0  reset
        .word xs_illegal              ; 1
        .word xs_priv                 ; 2
        .word xs_addr                 ; 3
        .word xs_pfault               ; 4
        .word xs_prot                 ; 5
        .word xs_div0                 ; 6
        .word xs_bus                  ; 7
        .word xs_brk                  ; 8
        .rept 7
        .word xs_bad                  ; 9..15
        .endr
        .word xs_trap0                ; 16
        .rept 15
        .word xs_bad                  ; 17..31
        .endr
        .word xs_irq0                 ; 32  YSD8002 timer
        .word xs_irq1                 ; 33  YSD8004 interrupt controller
        .rept 30
        .word xs_bad
        .endr
;ASM

ASM:
        .text
        .macro xstub name, cause
        .align 2
\name:  pushm #0x7FFF
        mov   r0,#\cause
        bra   kentry
        .endm
        xstub xs_illegal, 1
        xstub xs_priv, 2
        xstub xs_addr, 3
        xstub xs_pfault, 4
        xstub xs_prot, 5
        xstub xs_div0, 6
        xstub xs_bus, 7
        xstub xs_brk, 8
        xstub xs_irq0_full, 32
        xstub xs_irq1_full, 33

; ---- IRQ1 fast path: the UART receive interrupt is served here, in a few hundred clocks, so that the line rate of
; 9600 baud (one character per 4167 clocks, no FIFO in the YSD8001) never overruns.  The byte goes into a ring in
; the RX ring frame (kernel logical C000, mapped into the console server at the same address):
;   +0 head (kernel)  +2 tail (console)  +4 dropped bytes  +16.. data[256]
; The console server is only woken through the kernel (full path) when it is blocked waiting; otherwise the
; notification is left pending in its TCB.  Handshake order: clear the INTC latch first, then check RX_READY, so a
; character arriving in between is still seen (its pulse re-raises IRQ1).
        .align 2
xs_irq1:
        pushm #7                        ; r0, r1, r2
rx_loop:
        mov   r0,#1
        stb   r0,[0xFCB2]               ; YSD8004 IRQ_STAT: clear the RX pulse
        ldb   r0,[0xFC84]               ; YSD8001 STAT
        and   r0,#2
        jeq   rx_done                   ; RX_READY = 0: nothing (more) to read
        ldb   r0,[0xFC82]               ; the byte
        mov   r1,#2
        stb   r1,[0xFC84]               ; W2C RX_READY: the next character is accepted again
        mov   r1,[0xC000]               ; head
        mov   r2,r1
        add   r2,#1
        and   r2,#0xFF
        cmp   r2,[0xC002]               ; head+1 == tail: ring full
        jeq   rx_full
        add   r1,#0xC010
        stb   r0,[r1]
        st    r2,[0xC000]               ; publish
        bra   rx_loop
rx_full:mov   r1,[0xC004]
        add   r1,#1
        st    r1,[0xC004]
        bra   rx_loop
rx_done:mov   r0,[0xC000]
        cmp   r0,[0xC002]
        jeq   rx_ret                    ; ring empty
        mov   r0,[sp+8]                 ; saved PSW: where did the interrupt come from?
        and   r0,#0x100
        jne   rx_user
        mov   r0,#1                     ; the kernel was running (IRQ1 is open there): do not touch any TCB, leave a flag;
        st    r0,[v_rx_flag]            ; the kernel checks it with interrupts off before it resumes a task
        bra   rx_ret
rx_user:mov   r1,[v_irq1_owner]
        tst   r1,r1
        jeq   rx_ret                    ; nobody attached
        mov   r2,[r1+k_tcb_state]
        cmp   r2,#k_s_recv
        jeq   rx_wake                   ; the owner sleeps in receive: wake it through the kernel
        mov   r2,#1
        st    r2,[r1+k_tcb_irqp]        ; busy: leave the notification pending
rx_ret: popm  #7
        reti
rx_wake:popm  #7
        bra   xs_irq1_full

; ---- IRQ0 fast path: the timer tick.  Most ticks only count: the running task is a user task (the timer is closed in the kernel), nobody sleeps (no
; wake-up to look for), and its time slice goes on (or is used up with nobody of its class or a better one waiting: it gets a new slice).  The tick is then
; counted here in a few dozen clocks, and the task goes on with the RETI; everything else (a sleeper to wake, a task to preempt) takes the full path
; (the Forth kernel event).  Nothing is changed before the decision, so the full path counts the tick itself.
        .align 2
xs_irq0:
        pushm #7                        ; r0, r1, r2
        mov   r0,[sp+8]                 ; saved PSW: from user mode?
        and   r0,#0x100
        jeq   t_slow
        mov   r1,[v_cur_tcb]
        tst   r1,r1
        jeq   t_slow
        mov   r0,[r1+k_tcb_state]
        cmp   r0,#k_s_run
        jne   t_slow
        mov   r0,[v_nsleepers]
        tst   r0,r0
        jne   t_slow                    ; wake-sleepers has to look at the sleepers
        mov   r2,[r1+k_tcb_slice]
        tst   r2,r2
        jeq   t_slow                    ; (a slice of 0 is the business of the scheduler)
        dec   r2
        jeq   t_last                    ; the slice is used up now
        st    r2,[r1+k_tcb_slice]
t_tick: mov   r0,#0x23
        stb   r0,[0xFC90]               ; YSD8002: acknowledge and re-arm (hal-timer-ack)
        mov   r0,[v_ticks]
        add   r0,#1
        st    r0,[v_ticks]
        jne   t_done
        mov   r0,[v_ticks_hi]
        add   r0,#1
        st    r0,[v_ticks_hi]
t_done: popm  #7
        reti
t_last: mov   r0,[v_ready_mask]         ; used up: a task of the same class or a better one waits? then the scheduler decides
        ldb   r0,[r0+v_prio_of_mask]
        cmp   r0,[r1+k_tcb_prio]
        jls   t_slow                    ; (best waiting class <= its class)
        mov   r2,#k_slice_ticks         ; nobody: a new slice
        st    r2,[r1+k_tcb_slice]
        bra   t_tick
t_slow: popm  #7
        bra   xs_irq0_full
        xstub xs_bad, 63

; ---- TRAP #0: a system call, the most frequent way into the kernel.  From the stub to its code without the Forth kernel event: the kernel
; stacks, the interrupt mask (as hal-kenter), the table of the calls (kernel.fs).  The code of the call ends with NEXT, which goes to y_kdone:
; the end of a kernel event (as hal-kleave, rx-check, schedule).
        .align 2
xs_trap0:
        pushm #0x7FFF
        mov   r0,[sp+32]                ; saved PSW
        and   r0,#0x100
        jeq   y_trapk                   ; a TRAP inside the kernel: fatal
        mfsr  r0,usp
        mov   r1,[v_cur_tcb]
        st    r0,[r1+k_tcb_usp]
        mov   sp,#__stack_top
        mov   rp,#__rstack_top
        clr   tos
        mov   r0,[v_um_mask]
        and   r0,#2
        mtsr  irqmask,r0
        ei
        mov   ip,#y_sysend
        mov   r0,[r1+k_tcb_ctx]         ; the number
        cmp   r0,#k_nsyscalls
        jhs   {sys-inval}
        shl   r0,#1
        jmp   [r0+k_systab]             ; (r1 = the calling task)
y_trapk:mov   r0,#k_x_trap0
        bra   kentry
y_kdone:di
        mov   r0,[v_rx_flag]
        tst   r0,r0
        jeq   {schedule}
        mov   ip,#y_rxend               ; a character came while the kernel was running
        next
        .align 2
y_sysend: .word y_kdone
y_rxend: .word {rx-check}, {schedule}

        .align 2
kentry:                                 ; r0 = cause, frame (r0..r14, pc, psw) is at sp
        st    r0,[v_k_cause]
        mov   r0,[sp+32]                ; saved PSW
        and   r0,#0x100                 ; came from user mode?
        jeq   kentry_kernel
        mfsr  r0,usp
        mov   r1,[v_cur_tcb]
        st    r0,[r1+k_tcb_usp]
        mov   sp,#__stack_top           ; kernel work stacks restart on every entry (event driven kernel)
        mov   rp,#__rstack_top
        clr   tos
        mov   ip,#kthread
        next
        .align 2
kthread:.word {kernel-event}, {halt}
kentry_kernel:                          ; exception inside the kernel: fatal
        mov   r0,[sp+30]
        st    r0,[v_k_epc]
        mov   sp,#__stack_top
        mov   rp,#__rstack_top
        clr   tos
        mov   ip,#kpthread
        next
        .align 2
kpthread: .word {kpanic}, {halt}
;ASM

\ ---- context restore --------------------------------------------------------------
CODE hal-resume   ( tcb -- )             \ never returns: enter user mode with the saved frame
        mov   r0,tos
y_resume:                                \ (also entered by the scheduler with r0 = tcb)
        di                               \ nothing may interrupt from here to the RETI (SP is about to change)
        mov   r1,[v_um_mask]
        mtsr  irqmask,r1                 \ user-mode interrupt mask (the kernel ran with only IRQ1 open)
        mov   r1,[r0+k_tcb_usp]
        mtsr  usp,r1
        lea   sp,[r0+k_tcb_ctx]
        popm  #0x7FFF
        reti
END-CODE

CODE hal-kenter  ( -- )                  \ start of a kernel event: only IRQ1 (the UART fast path) may interrupt the kernel
        mov   r0,[v_um_mask]
        and   r0,#2
        mtsr  irqmask,r0
        ei
        next
END-CODE
CODE hal-kleave  ( -- )                  \ end of the event's work: interrupts off until the next RETI
        di
        next
END-CODE

CODE hal-load-umap  ( tcb -- )           \ copy the task's 16 page entries into the hardware user map
        mov   r1,tos
        add   r1,#k_tcb_umap
        clr   r2
1:      mov   r0,[r1]+
        mapw  r2,r0
        inc   r2
        cmp   r2,#16
        jne   1b
        mov   tos,[sp]+
        next
END-CODE

CODE hal-kmap!    ( entry page -- )      \ write a kernel-map entry
        mov   r0,tos
        or    r0,#16
        mov   r1,[sp]+
        mapw  r0,r1
        mov   tos,[sp]+
        next
END-CODE
CODE hal-mmu-on   mov r0,#1
                  mtsr mmuctl,r0
                  next
END-CODE
CODE hal-irqmask! ( mask -- )  mtsr irqmask,tos
                  mov tos,[sp]+
                  next
END-CODE
CODE hal-irqmask@ ( -- mask )  st tos,-[sp]
                  mfsr tos,irqmask
                  next
END-CODE
CODE hal-cycles@  ( -- lo hi )  st tos,-[sp]
                  mfsr r0,cyclo
                  mfsr tos,cychi
                  st r0,-[sp]
                  xchg tos,[sp]
                  next
END-CODE
CODE hal-timer-ack  ( -- )               \ YSD8002: acknowledge + re-arm (TCR = TIMER_EN|IRQ_EN|IRQ_ACK)
        mov   r0,#0x23
        stb   r0,[0xFC90]
        next
END-CODE
CODE hal-wait     wait
                  next
END-CODE
CODE hal-halt     mov r0,tos
                  mov tos,[sp]+
                  stb r0,[0xFF00]         \ simulator exit port
                  halt
END-CODE
CODE halt         halt
END-CODE
CODE hal-reset    mov r0,#0xA5            \ YSD8F00 RESET: the system resets itself when the UART has sent what it holds
                  stb r0,[0xFF06]
1:                bra 1b
END-CODE
CODE kemit        mov r0,tos              \ kernel console: polled YSD8001, LF -> CR LF
                  mov tos,[sp]+
                  cmp r0,#10
                  jne 1f
3:                mov r1,[0xFC84]
                  and r1,#1
                  jeq 3b
                  mov r1,#13
                  stb r1,[0xFC80]
1:                mov r1,[0xFC84]
                  and r1,#1
                  jeq 1b
                  stb r0,[0xFC80]
                  next
END-CODE
CODE wmove        mov r1,[sp]+            \ ( src dst nwords -- )  word copy, 8 words per turn
                mov r2,[sp]+
                mov r3,tos
                shr r3,#3
                jeq 2f
1:              .rept 8
                mov r0,[r2]+
                st r0,[r1]+
                .endr
                dec r3
                jne 1b
2:              and tos,#7
                jeq 4f
3:              mov r0,[r2]+
                st r0,[r1]+
                dec tos
                jne 3b
4:              mov tos,[sp]+
                next
END-CODE
CODE wfill        mov r1,[sp]+            \ ( addr nwords val -- )  8 words per turn
                mov r2,[sp]+
                mov r3,r1
                shr r3,#3
                jeq 2f
1:              .rept 8
                st tos,[r2]+
                .endr
                dec r3
                jne 1b
2:              and r1,#7
                jeq 4f
3:              st tos,[r2]+
                dec r1
                jne 3b
4:              mov tos,[sp]+
                next
END-CODE
CODE ldu@         ldu r0,[tos]           \ ( uaddr -- v )  read through the user map
                  mov tos,r0
                  next
END-CODE
CODE stu!         mov r0,[sp]+           \ ( v uaddr -- )
                  stu r0,[tos]
                  mov tos,[sp]+
                  next
END-CODE

\ ---- exported addresses of idle code (kept in the kernel ROM, executed by the idle task in user mode) ----
ASM:
        .text
        .align 2
        .global idle_code
idle_code:
        wait
        bra   idle_code
;ASM

CODE hal-faddr@  ( -- addr )  st tos,-[sp]
                  mfsr tos,faddr
                  next
END-CODE
CODE hal-fcause@ ( -- bits )  st tos,-[sp]
                  mfsr tos,fcause
                  next
END-CODE
CODE idle-addr   ( -- addr )  st tos,-[sp]
                  mov tos,#idle_code
                  next
END-CODE

CODE ksim-emit    mov r0,tos              \ debug console: simulator port (not a UART)
                  mov tos,[sp]+
                  stb r0,[0xFF02]
                  next
END-CODE
