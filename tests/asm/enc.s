; ============================================================
; YSD9000_poc  tests/asm/enc.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
; encoding regression: every addressing mode / instruction class
        .text
        mov   r0, r1
        mov   r2, #5
        mov   r2, #-8
        mov   r2, #8
        mov   r3, #0x1234
        mov   r4, [r5]
        mov   r4, [r5+2]
        mov   r4, [r5-2]
        mov   r4, [r5]+
        mov   r4, -[r5]
        mov   r4, [0x4000]
        mov   [r6], r7
        mov   [r6+4], r7
        st    r8, -[sp]
        stb   r9, [r10+1]
        ldb   r1, [r2]+
        ldbs  r1, [0x100]
        add   r1, r2
        adc   r1, #1
        sub   r1, [r2]
        sbc   r1, [r2+6]
        and   r1, #0xFF
        or    r1, #3
        xor   r1, r1
        cmp   r1, #0
        tst   r1, r1
        shl   r1, #4
        shr   r1, r2
        sar   r1, #15
        mul   r1, r2
        mulhu r1, r2
        div   r1, r2
        modu  r1, r2
        not   r1
        neg   r2
        sxt   r3
        swab  r4
        inc   r5
        dec   r6
        rcl   r7
        jmp   l1
        jmp   r1
        jmp   [r13]+
        call  l1
        callr l1
        call  r5
        jeq   l1
        jne   l1
        jlt   [r1+8]
        lea   r1, [sp+4]
l1:     beq   l1
        bra   l1
        bhs   l2
        setne r2
        setlo r3
        xchg  r1, r2
        xchg  r1, [r3]
        pushm {r4-r11}
        popm  {r4-r11}
        push  r1
        pop   r1
        nop
        ret
        reti
        halt
        wait
        trap  #7
        mfsr  r1, cyclo
        mtsr  vbr, r2
        mapw  r1, r2
        ldu   r1, [r2]
        stu   r1, [r2]
        tstz  r1
l2:     .word 0x1234, l1
        .byte 1, 2, 3
