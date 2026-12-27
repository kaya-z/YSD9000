; YSD9000_poc  tests/asm/all.s  Version : 0.1.0  Date : 2026-12-27
; every instruction and operand form of "as": the output must be that of ysd-as + ysd-ld (tests/run_tests.sh)
        .equ  EIGHT, 8
        .text
        .global _start
_start:
        mov   r1,r2
        mov   r1,#0
        mov   r1,#7
        mov   r1,#-8
        mov   r1,#8
        mov   r1,#-9
        mov   r1,##1
        mov   r1,#$7f
        mov   r1,#0b101
        mov   r1,#'A'
        mov   r1,#EIGHT-1
        mov   r1,#(1<<4)|3
        mov   r1,#later
        mov   r1,#val
        mov   r1,[r3]
        mov   r1,[r3+4]
        mov   r1,[r3-4]
        mov   r1,[r15+EIGHT]
        mov   r1,[r3]+
        mov   r1,-[r3]
        mov   r1,[val]
        mov   r1,[$1234]
        ld    r1,r2
        ld    r1,#0
        ld    r1,#7
        ld    r1,#-8
        ld    r1,#8
        ld    r1,#-9
        ld    r1,##1
        ld    r1,#$7f
        ld    r1,#0b101
        ld    r1,#'A'
        ld    r1,#EIGHT-1
        ld    r1,#(1<<4)|3
        ld    r1,#later
        ld    r1,#val
        ld    r1,[r3]
        ld    r1,[r3+4]
        ld    r1,[r3-4]
        ld    r1,[r15+EIGHT]
        ld    r1,[r3]+
        ld    r1,-[r3]
        ld    r1,[val]
        ld    r1,[$1234]
        add   r1,r2
        add   r1,#0
        add   r1,#7
        add   r1,#-8
        add   r1,#8
        add   r1,#-9
        add   r1,##1
        add   r1,#$7f
        add   r1,#0b101
        add   r1,#'A'
        add   r1,#EIGHT-1
        add   r1,#(1<<4)|3
        add   r1,#later
        add   r1,#val
        add   r1,[r3]
        add   r1,[r3+4]
        add   r1,[r3-4]
        add   r1,[r15+EIGHT]
        add   r1,[r3]+
        add   r1,-[r3]
        add   r1,[val]
        add   r1,[$1234]
        adc   r1,r2
        adc   r1,#0
        adc   r1,#7
        adc   r1,#-8
        adc   r1,#8
        adc   r1,#-9
        adc   r1,##1
        adc   r1,#$7f
        adc   r1,#0b101
        adc   r1,#'A'
        adc   r1,#EIGHT-1
        adc   r1,#(1<<4)|3
        adc   r1,#later
        adc   r1,#val
        adc   r1,[r3]
        adc   r1,[r3+4]
        adc   r1,[r3-4]
        adc   r1,[r15+EIGHT]
        adc   r1,[r3]+
        adc   r1,-[r3]
        adc   r1,[val]
        adc   r1,[$1234]
        sub   r1,r2
        sub   r1,#0
        sub   r1,#7
        sub   r1,#-8
        sub   r1,#8
        sub   r1,#-9
        sub   r1,##1
        sub   r1,#$7f
        sub   r1,#0b101
        sub   r1,#'A'
        sub   r1,#EIGHT-1
        sub   r1,#(1<<4)|3
        sub   r1,#later
        sub   r1,#val
        sub   r1,[r3]
        sub   r1,[r3+4]
        sub   r1,[r3-4]
        sub   r1,[r15+EIGHT]
        sub   r1,[r3]+
        sub   r1,-[r3]
        sub   r1,[val]
        sub   r1,[$1234]
        sbc   r1,r2
        sbc   r1,#0
        sbc   r1,#7
        sbc   r1,#-8
        sbc   r1,#8
        sbc   r1,#-9
        sbc   r1,##1
        sbc   r1,#$7f
        sbc   r1,#0b101
        sbc   r1,#'A'
        sbc   r1,#EIGHT-1
        sbc   r1,#(1<<4)|3
        sbc   r1,#later
        sbc   r1,#val
        sbc   r1,[r3]
        sbc   r1,[r3+4]
        sbc   r1,[r3-4]
        sbc   r1,[r15+EIGHT]
        sbc   r1,[r3]+
        sbc   r1,-[r3]
        sbc   r1,[val]
        sbc   r1,[$1234]
        and   r1,r2
        and   r1,#0
        and   r1,#7
        and   r1,#-8
        and   r1,#8
        and   r1,#-9
        and   r1,##1
        and   r1,#$7f
        and   r1,#0b101
        and   r1,#'A'
        and   r1,#EIGHT-1
        and   r1,#(1<<4)|3
        and   r1,#later
        and   r1,#val
        and   r1,[r3]
        and   r1,[r3+4]
        and   r1,[r3-4]
        and   r1,[r15+EIGHT]
        and   r1,[r3]+
        and   r1,-[r3]
        and   r1,[val]
        and   r1,[$1234]
        or    r1,r2
        or    r1,#0
        or    r1,#7
        or    r1,#-8
        or    r1,#8
        or    r1,#-9
        or    r1,##1
        or    r1,#$7f
        or    r1,#0b101
        or    r1,#'A'
        or    r1,#EIGHT-1
        or    r1,#(1<<4)|3
        or    r1,#later
        or    r1,#val
        or    r1,[r3]
        or    r1,[r3+4]
        or    r1,[r3-4]
        or    r1,[r15+EIGHT]
        or    r1,[r3]+
        or    r1,-[r3]
        or    r1,[val]
        or    r1,[$1234]
        xor   r1,r2
        xor   r1,#0
        xor   r1,#7
        xor   r1,#-8
        xor   r1,#8
        xor   r1,#-9
        xor   r1,##1
        xor   r1,#$7f
        xor   r1,#0b101
        xor   r1,#'A'
        xor   r1,#EIGHT-1
        xor   r1,#(1<<4)|3
        xor   r1,#later
        xor   r1,#val
        xor   r1,[r3]
        xor   r1,[r3+4]
        xor   r1,[r3-4]
        xor   r1,[r15+EIGHT]
        xor   r1,[r3]+
        xor   r1,-[r3]
        xor   r1,[val]
        xor   r1,[$1234]
        cmp   r1,r2
        cmp   r1,#0
        cmp   r1,#7
        cmp   r1,#-8
        cmp   r1,#8
        cmp   r1,#-9
        cmp   r1,##1
        cmp   r1,#$7f
        cmp   r1,#0b101
        cmp   r1,#'A'
        cmp   r1,#EIGHT-1
        cmp   r1,#(1<<4)|3
        cmp   r1,#later
        cmp   r1,#val
        cmp   r1,[r3]
        cmp   r1,[r3+4]
        cmp   r1,[r3-4]
        cmp   r1,[r15+EIGHT]
        cmp   r1,[r3]+
        cmp   r1,-[r3]
        cmp   r1,[val]
        cmp   r1,[$1234]
        tst   r1,r2
        tst   r1,#0
        tst   r1,#7
        tst   r1,#-8
        tst   r1,#8
        tst   r1,#-9
        tst   r1,##1
        tst   r1,#$7f
        tst   r1,#0b101
        tst   r1,#'A'
        tst   r1,#EIGHT-1
        tst   r1,#(1<<4)|3
        tst   r1,#later
        tst   r1,#val
        tst   r1,[r3]
        tst   r1,[r3+4]
        tst   r1,[r3-4]
        tst   r1,[r15+EIGHT]
        tst   r1,[r3]+
        tst   r1,-[r3]
        tst   r1,[val]
        tst   r1,[$1234]
        ldb   r1,r2
        ldb   r1,#0
        ldb   r1,#7
        ldb   r1,#-8
        ldb   r1,#8
        ldb   r1,#-9
        ldb   r1,##1
        ldb   r1,#$7f
        ldb   r1,#0b101
        ldb   r1,#'A'
        ldb   r1,#EIGHT-1
        ldb   r1,#(1<<4)|3
        ldb   r1,#later
        ldb   r1,#val
        ldb   r1,[r3]
        ldb   r1,[r3+4]
        ldb   r1,[r3-4]
        ldb   r1,[r15+EIGHT]
        ldb   r1,[r3]+
        ldb   r1,-[r3]
        ldb   r1,[val]
        ldb   r1,[$1234]
        ldbs  r1,r2
        ldbs  r1,#0
        ldbs  r1,#7
        ldbs  r1,#-8
        ldbs  r1,#8
        ldbs  r1,#-9
        ldbs  r1,##1
        ldbs  r1,#$7f
        ldbs  r1,#0b101
        ldbs  r1,#'A'
        ldbs  r1,#EIGHT-1
        ldbs  r1,#(1<<4)|3
        ldbs  r1,#later
        ldbs  r1,#val
        ldbs  r1,[r3]
        ldbs  r1,[r3+4]
        ldbs  r1,[r3-4]
        ldbs  r1,[r15+EIGHT]
        ldbs  r1,[r3]+
        ldbs  r1,-[r3]
        ldbs  r1,[val]
        ldbs  r1,[$1234]
        xchg  r1,r2
        xchg  r1,[r3]
        xchg  r1,[r3+4]
        xchg  r1,[r3-4]
        xchg  r1,[r15+EIGHT]
        xchg  r1,[r3]+
        xchg  r1,-[r3]
        xchg  r1,[val]
        xchg  r1,[$1234]
        shl r5,#0
        shl r5,#1
        shl r5,#15
        shl r5,r4
        shr r5,#0
        shr r5,#1
        shr r5,#15
        shr r5,r4
        sar r5,#0
        sar r5,#1
        sar r5,#15
        sar r5,r4
        st r6,[r3]
        st r6,[r3+6]
        st r6,[r3]+
        st r6,-[sp]
        st r6,[val]
        stb r6,[r3]
        stb r6,[r3+6]
        stb r6,[r3]+
        stb r6,-[sp]
        stb r6,[val]
        mov [r3+2],r4
        mov [val],r10
        mov -[sp],r14
        tst r7
        mul r1,r2
        mulh r1,r2
        mulhu r1,r2
        div r1,r2
        divu r1,r2
        mod r1,r2
        modu r1,r2
        not r12
        neg r12
        sxt r12
        zxt r12
        swab r12
        rol r12
        ror r12
        rcl r12
        rcr r12
        inc r12
        dec r12
        tstz r12
        push r12
        pop r12
        clr r12
        nop
        ret
        reti
        ei
        di
        brk
        wait
        clc
        sec
        clv
        halt
        trap #0
        trap #15
        mfsr r1,psw
        mfsr r2,irqstat
        mtsr vbr,r3
        mtsr 1,r4
        mapw r1,r2
        mapr r3,r4
        ldu r1,[r2]
        stu r3,[r4]
        pushm {r8-r10,r12}
        popm {r8-r10,r12}
        pushm #$0300
near:
        bal near
        beq near
        bne near
        bcs near
        bcc near
        bmi near
        bpl near
        bvs near
        bvc near
        bhi near
        bls near
        bge near
        blt near
        bgt near
        ble near
        bnv near
        bhs near
        blo near
        bz near
        bnz near
        bc near
        bnc near
        bra near
        bmp near
        beq far
        bne fwd
fwd:    bra 1f
1:      bra 1b
1:      bra 1b
        jmp near
        jeq near
        jne near
        jlt near
        jmp near
        jmp r3
        jmp [r3]
        jmp [val]
        jmp #near
        call sub1
        calleq sub1
        call r5
        call [r5+2]
        jmpr sub1
        callr sub1
        lea r1,near
        lea r2,[r3]
        lea r3,[r3+10]
        lea r4,msg
        seteq r1
        setlt r2
edge:
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        beq edge
        beq edge
        beq edge
        bra far2
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop
far2:   nop
        bra edge
        .space 600
far:    ret
sub1:   ret
later = 3
        .rodata
msg:    .ascii "a\tb\n\x41\101\\\"";
        .asciz "z", "yy"
        .even
        .word msg, sub1, sub1+2, $ffff, -1, far-near
        .byte 1, 255, -128, 'q', "st"
        .align 4
        .space 3, 9
        .data
val:    .word 7, val
        .bss
buf:    .space 40
        .data
        .word buf, . 
