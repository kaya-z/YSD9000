; ============================================================
; YSD9000_poc  fpga/hwtest/hwstart.s
; Version : 0.1.0
; Date    : 2026-11-28
; History :
;   0.1.0  2026-11-28  Initial release.
; ============================================================
; Start-up of a C test program that runs as a "kernel" for the boot loader (like bramtest.s): a stack in the boot RAM, .data copied from its load image,
; .bss cleared, then _main; the exit code goes to the exit port (YSD8F00 FF00: the CPU stops, LED5).  Linked with os/ld/kernel.ld; built by fpga/hwtest/npu.sh.
        .section .vectors, "x"
        .rept 64
        .word hang
        .endr
        .text
        .align 2
hang:   halt
        .global __kstart
        .global __reset
__reset:
__kstart:
        mov   sp,#__stack_top
        mov   r1,#__data_load
        mov   r2,#__data_start
        mov   r3,#__data_end
1:      cmp   r2,r3
        bhs   2f
        mov   r0,[r1]+
        st    r0,[r2]+
        bra   1b
2:      mov   r2,#__bss_start
        mov   r3,#__bss_end
        clr   r0
3:      cmp   r2,r3
        bhs   4f
        st    r0,[r2]+
        bra   3b
4:      call  _main
        stb   r0,[0xFF00]
        halt
