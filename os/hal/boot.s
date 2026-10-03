; ============================================================
; YSD9000_poc  os/hal/boot.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
;   0.1.0  2026-10-03  Entry renamed __kstart; boot parameters r0-r4 handed to the kernel (boot loader in sdboot.s).
; ============================================================
; kernel cold start: entered from the boot loader (os/hal/sdboot.s) with the MMU in whatever state the loader left it.
; r0 = boot mode (0 ROMFS, 1 DOS), r1 = first kernel frame, r2 = kernel frames, r3 = first program frame, r4 = program
; frames.  Sets the stacks, copies .data, clears .bss, hands the boot parameters to the Forth variables and starts `main`.
        .include "forth.inc"
        .text
        .global __kstart
__kstart:
        mov   sp,#__stack_top
        mov   rp,#__rstack_top
        mov   r5,#__data_load
        mov   r6,#__data_start
        mov   r7,#__data_end
1:      cmp   r6,r7
        bhs   2f
        mov   r8,[r5]+
        st    r8,[r6]+
        bra   1b
2:      mov   r6,#__bss_start
        mov   r7,#__bss_end
        clr   r8
3:      cmp   r6,r7
        bhs   4f
        st    r8,[r6]+
        bra   3b
4:      st    r0,[v_boot_mode]
        st    r1,[v_kbase_ppn]
        st    r2,[v_kframes]
        st    r3,[v_prog_ppn]
        st    r4,[v_prog_frames]
        clr   tos
        mov   ip,#cold
        next
        .align 2
cold:   .word w_main, w_bye
