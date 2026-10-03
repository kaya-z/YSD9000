\ ============================================================
\ YSD9000_poc  os/hal/hal.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ ===========================================================================
\  HAL for YSD9000_poc: everything machine dependent in the microkernel.
\    - interrupt / trap vector table and entry stubs  (register save into the TCB frame)
\    - context restore (RETI), MMU map access, timer acknowledge, UART console for kernel messages
\  The portable kernel only uses the HAL words listed at the end of this file.
\ ===========================================================================

VARIABLE cur_tcb          \ currently running task (TCB address)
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
        xstub xs_trap0, 16
        xstub xs_irq0, 32
        xstub xs_irq1, 33
        xstub xs_bad, 63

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
        mov   r1,[r0+k_tcb_usp]
        mtsr  usp,r1
        lea   sp,[r0+k_tcb_ctx]
        popm  #0x7FFF
        reti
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
CODE kemit        mov r0,tos              \ kernel console: polled YSD8001
                  mov tos,[sp]+
1:                mov r1,[0xFC84]
                  and r1,#1
                  jeq 1b
                  stb r0,[0xFC80]
                  next
END-CODE
CODE wmove        mov r1,[sp]+            \ ( src dst nwords -- )  word copy
                  mov r2,[sp]+
                  tst tos,tos
                  jeq 2f
1:                mov r0,[r2]+
                  st r0,[r1]+
                  dec tos
                  jne 1b
2:                mov tos,[sp]+
                  next
END-CODE
CODE wfill        mov r1,[sp]+            \ ( addr nwords val -- )
                  mov r2,[sp]+
                  tst r1,r1
                  jeq 2f
1:                st tos,[r2]+
                  dec r1
                  jne 1b
2:                mov tos,[sp]+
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
