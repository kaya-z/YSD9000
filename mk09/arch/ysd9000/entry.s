; SPDX-License-Identifier: MIT
; entry.s - YSD9000_poc part of the MK09 kernel: vectors, start, trap entries, return to a task, idle loop
;
; A task is suspended with its registers in a frame in kernel memory (ctx[tid], arch.h).  The CPU's kernel stack
; pointer is at the end of the frame of the task that runs, so the exception entry (psw, pc) and the code below
; (usp, r0-r14) build the frame in place.  The handlers run on kstack; the scheduler returns the frame of the
; task to run and the exit code points the stack at it, restores usp and the registers and executes RETI.
        .include "memmap.inc"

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
        .word xs_irq1                    ; 33 interrupt controller: the UART receiver has data
        .rept 30
        .word xs_bad
        .endr

        .text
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
        st    r1,-[sp]
        call  _k_swi                     ; void k_swi(struct frame *)
        bra   dispatch

        .align 2
xs_irq0:
        pushm #0x7FFF
        mfsr  r1,usp
        st    r1,-[sp]
        mov   r1,sp
        mov   sp,#_kstack+512
        st    r1,-[sp]
        call  _k_irq                     ; void k_irq(struct frame *)
dispatch:
        call  _k_schedule                ; u16 k_schedule(void): the frame of the task to run
enter:
        mov   sp,r0
        mov   r1,[sp]+                   ; usp
        mtsr  usp,r1
        popm  #0x7FFF
        reti

        .align 2
xs_irq1:
        pushm #0x7FFF
        mfsr  r1,usp
        st    r1,-[sp]
        mov   r1,sp
        mov   sp,#_kstack+512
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
