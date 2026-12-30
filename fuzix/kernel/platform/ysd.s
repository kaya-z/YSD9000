; SPDX-License-Identifier: GPL-2.0-only
; ============================================================
; YSD9000_poc  fuzix/kernel/platform/ysd.s
; Version : 0.1.0
; Date    : 2026-10-09
; History :
;   0.1.0  2026-10-09  Initial release (FUZIX port).
; ============================================================
; FUZIX on YSD9000_poc: vectors, boot entry, exception/interrupt stubs, context switch, user memory access.
;
; Memory model (see docs/FUZIX.md):
;   kernel map  pages 0-B  kernel image + data + bss (12 consecutive RAM frames)
;               page  C    u_data + kernel stack of the *current process* (one RAM frame per process, remapped on a switch)
;               page  D,E  windows (copying between frames)
;               page  F    I/O
;   user map    pages 0-E  the frames of the process (pmap[][]), page F invalid
; The kernel stack of a process is empty (sp = D000) whenever it runs in user mode.

        .equ  PSW_U,   0x0100

; ---- vector table (VBR = 0) ----------------------------------------------------------------------------
        .section .vectors, "x"
        .word 0                          ; 0 reset (not used: the boot loader starts __kstart)
        .word xs_illegal, xs_priv, xs_addr, xs_pfault, xs_prot, xs_div0, xs_bus, xs_brk
        .rept 7
        .word xs_bad                     ; 9..15
        .endr
        .word xs_trap0                   ; 16 TRAP #0: system call
        .word xs_trap1                   ; 17 TRAP #1: signal return
        .rept 14
        .word xs_bad                     ; 18..31
        .endr
        .word xs_irq0                    ; 32 timer
        .word xs_irq1                    ; 33 interrupt controller
        .rept 30
        .word xs_bad
        .endr

        .text
; ---- boot entry (the boot loader jumps here with r0=mode r1=kernel PPN r2=kernel frames r3=RAM-disk PPN r4=RAM-disk frames)
;      Only the first 7 pages are mapped.  Make the final kernel map, take the boot udata frame behind the kernel, clear bss.
        .global __kstart
        .align 2
__kstart:
        mov   r8,r1                      ; kernel PPN
        mov   r9,r2
        mov   r10,r3
        mov   r11,r4
        clr   r5                         ; page counter
1:      mov   r6,r5
        or    r6,#16                     ; kernel map index
        mov   r7,r8
        add   r7,r5                      ; frame
        or    r7,#0xE000                 ; V W X
        mapw  r6,r7
        inc   r5
        cmp   r5,#12
        jne   1b
        mov   r6,#28                     ; page C: boot u_data frame = kernel PPN + 12
        mov   r7,r8
        add   r7,#12
        or    r7,#0xC000
        mapw  r6,r7
        mov   r6,#29                     ; D, E: invalid until used as windows
        clr   r7
        mapw  r6,r7
        mov   r6,#30
        mapw  r6,r7
        mov   sp,#0xD000
        ; clear the boot u_data page (C000-CFFF; the stack is at its top and still empty): FUZIX expects udata to be zero at start
        ; (udata.u_ptab is tested in ptab_alloc), and the RAM of the board holds whatever was there before
        mov   r5,#0xC000
        mov   r6,#0xD000
4:      cmp   r5,r6
        jhs   5f
        clr   r7
        st    r7,[r5]+
        bra   4b
5:
        ; clear .bss
        mov   r5,#___bss_start
        mov   r6,#___bss_end
2:      cmp   r5,r6
        jhs   3f
        clr   r7
        st    r7,[r5]+
        bra   2b
3:      st    r8,[_boot_kppn]
        st    r9,[_boot_kframes]
        st    r10,[_boot_rdppn]
        st    r11,[_boot_rdframes]
        call  _ysd_early
        call  _fuzix_main
        halt

; ---- exception / interrupt entry ------------------------------------------------------------------------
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
        xstub xs_trap1, 17
        xstub xs_irq0, 32
        xstub xs_irq1, 33
        xstub xs_bad, 63

        .align 2
kentry:                                  ; r0 = cause, frame (r0..r14, pc, psw) at sp, on the current kernel stack
        mov   r1,sp
        st    r1,-[sp]                   ; arg1: frame
        st    r0,-[sp]                   ; arg0: cause
        call  _ysd_event
        add   sp,#4
        popm  #0x7FFF
        reti

; ---- uint16_t ysd_rd_usp(void) / void ysd_wr_usp(uint16_t) -------------------------------------------------
        .global _ysd_rd_usp
        .global _ysd_wr_usp
_ysd_rd_usp:
        mfsr  r0,usp
        ret
_ysd_wr_usp:
        mov   r0,[sp+2]
        mtsr  usp,r0
        ret

; ---- void ysd_mapw(uint16_t index, uint16_t entry) --------------------------------------------------------
        .global _ysd_mapw
_ysd_mapw:
        mov   r0,[sp+2]
        mov   r1,[sp+4]
        mapw  r0,r1
        ret

; ---- interrupt flag helpers (irqflags_t = PSW) ---------------------------------------------------------------
        .global ___hard_di
        .global ___hard_ei
        .global ___hard_irqrestore
___hard_di:
        mfsr  r0,psw
        di
        ret
___hard_ei:
        ei
        ret
___hard_irqrestore:
        mov   r1,[sp+2]
        and   r1,#0x10                   ; IE
        jeq   1f
        ei
        ret
1:      di
        ret

; ---- context switch ------------------------------------------------------------------------------------------
;  A saved kernel context is  [sp+0]=r0 (return value), r8..r14 above it (16 bytes), then the return address.
;  The frame is always popped with  popm #0x7F01 ; ret.
;  void plt_switchout(void): IRQs are off.  Save the context, pick a process, switch to it (never returns here).
        .global _plt_switchout
_plt_switchout:
        clr   r0
        pushm #0x7F01                    ; r0, r8..r14
        mov   r0,sp
        st    r0,-[sp]
        call  _ysd_switchout             ; remembers sp, getproc(), switchin()
        halt

;  void switchin(ptptr p): switch to the process p and resume its saved context.  Never returns to the caller.
;  The user map is loaded and the new u_data frame is found in C; the kernel stack lives in the frame that page C maps,
;  so the remap itself is done here, with no stack use between the MAPW and the load of sp.
        .global _switchin
_switchin:
        di
        mov   r0,[sp+2]
        st    r0,-[sp]
        call  _ysd_prepare_switch        ; r0 = kernel map entry for page C of the new process; _sw_sp = its saved sp
        mov   r1,[_sw_sp]
        mov   r2,#28                     ; kernel map index of page C
        mapw  r2,r0
        mov   sp,r1
        popm  #0x7F01                    ; r0 = return value, r8..r14
        ret

;  int16_t dofork(ptptr child): returns the child's pid in the parent (when it is switched in again), 0 in the child,
;  which continues at once as the running process.
        .global _dofork
_dofork:
        clr   r0
        pushm #0x7F01                    ; r0 slot = child pid for the parent (filled in by C)
        mov   r2,[sp+18]                 ; child (return address at [sp+16], argument at [sp+18])
        mov   r1,sp
        st    r2,-[sp]                   ; arg1: child
        st    r1,-[sp]                   ; arg0: sp of the saved frame
        call  _ysd_fork_copy             ; copies the frames; r0 = kernel map entry for page C of the child
        mov   r2,#28
        mapw  r2,r0                      ; from here on page C is the child's copy (same stack contents)
        call  _ysd_fork_finish           ; makeproc(child, &udata)
        add   sp,#4
        popm  #0x7F01
        clr   r0                         ; the child gets 0
        ret

;  void doexec(uaddr_t start): enter user mode at `start`; the user stack pointer is udata.u_isp
        .global _doexec
_doexec:
        mov   r0,[sp+2]
        st    r0,-[sp]
        call  _ysd_doexec                ; reloads the user map, sets USP; returns the entry address
        mov   r1,r0
        mov   sp,#0xD000
        mov   r0,#0x110                  ; PSW: U | IE
        st    r0,-[sp]
        st    r1,-[sp]
        clr   r0
        clr   r1
        clr   r2
        clr   r3
        clr   r4
        clr   r5
        clr   r6
        clr   r7
        clr   r8
        clr   r9
        clr   r10
        clr   r11
        clr   r12
        clr   r13
        clr   r14
        reti

; ---- uint16_t ysd_ldu(uint16_t addr) / void ysd_stu(uint16_t addr, uint16_t value)  (even addresses)
        .global _ysd_ldu
        .global _ysd_stu
_ysd_ldu:
        mov   r1,[sp+2]
        ldu   r0,[r1]
        ret
_ysd_stu:
        mov   r1,[sp+2]
        mov   r0,[sp+4]
        stu   r0,[r1]
        ret

; ---- small CPU helpers ------------------------------------------------------------------------------------------
        .global _ysd_faddr
        .global _ysd_wait
        .global _ysd_halt
_ysd_faddr:
        mfsr  r0,faddr
        ret
_ysd_wait:
        wait
        ret
        .global _ysd_reset
_ysd_reset:                              ; void ysd_reset(void): YSD8F00 RESET (the system restarts when the UART has sent its characters)
        mov   r0,#0xA5
        stb   r0,[0xFF06]
1:      bra   1b
_ysd_halt:
        mov   r0,[sp+2]
        stb   r0,[0xFF00]                ; YSD8F00 exit port
        halt
        ret

; ---- void ysd_copy1k(uint16_t q): copy the quarter q (1 KB) of the frame in window D to the frame in window E -------
;      (a whole frame in one go keeps the kernel from looking at the UART for 40000 clocks)
        .global _ysd_copy1k
_ysd_copy1k:
        mov   r0,[sp+2]
        shl   r0,#10
        mov   r1,#0xD000
        add   r1,r0
        mov   r2,#0xE000
        add   r2,r0
        mov   r3,#512
1:      mov   r0,[r1]+
        st    r0,[r2]+
        dec   r3
        jne   1b
        ret

; ---- CPU identity and the 16-byte stub area copied to the start of every program (signal return trampoline) ----
        .global _sys_cpu
        .global _sys_cpu_feat
        .global _sys_stubs
        .global _set_cpu_type
        .rodata
_sys_cpu:
        .byte 14                         ; A_YSD9000
_sys_cpu_feat:
        .byte 0
        .align 2
_sys_stubs:
        trap  #1                         ; signal return
        .fill 14,1,0
        .text
_set_cpu_type:
        ret
