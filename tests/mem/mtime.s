; ============================================================
; YSD9000_poc  tests/mem/mtime.s  (made by gen_mtime.py: do not edit)
; Version : 0.1.0
; Date    : 2026-10-20
; ============================================================
        .text
        .global _main
_main:
        mov   r0,#0xA000
        clr   r2
.Lmap:  mov   r3,r2
        or    r3,#16
        mov   r4,r2
        add   r4,#0xF0
        cmp   r2,#8
        jhs   .Lm2
        or    r4,#0xA000
        bra   .Lm3
.Lm2:   or    r4,#0xC000
.Lm3:   mapw  r3,r4
        inc   r2
        cmp   r2,#12
        jne   .Lmap
        mov   r3,#0x1C
        mov   r4,#0xC010
        mapw  r3,r4              ; page C -> RAM frame 10 (RW)
        mov   r3,#0x1D
        mov   r4,#0xE020
        mapw  r3,r4              ; page D -> RAM frame 20 (RWX)
        mov   r3,#0x1F
        mov   r4,#0xC0FF
        mapw  r3,r4              ; page F: I/O
        mov   r0,#1
        mtsr  mmuctl,r0
        mov   sp,#0xBFFE
        mov   r2,#0xC000
        mov   r1,#0x1234
        st    r1,[0xC000]
; ---- 00 loop only
        mfsr  r6,cyclo
        mov   r7,#100
.L0:
        dec   r7
        bne   .L0
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#0
        call  report
; ---- 01 add r1,r2 (ROM code)
        mfsr  r6,cyclo
        mov   r7,#100
.L1:
        .rept 16
        add r1,r2
        .endr
        dec   r7
        bne   .L1
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#1
        call  report
; ---- 02 mov r1,[1000] ROM word
        mfsr  r6,cyclo
        mov   r7,#100
.L2:
        .rept 16
        mov r1,[0x1000]
        .endr
        dec   r7
        bne   .L2
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#2
        call  report
; ---- 03 mov r1,[8000] BRAM word
        mfsr  r6,cyclo
        mov   r7,#100
.L3:
        .rept 16
        mov r1,[0x8000]
        .endr
        dec   r7
        bne   .L3
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#3
        call  report
; ---- 04 st  r1,[8000] BRAM word
        mfsr  r6,cyclo
        mov   r7,#100
.L4:
        .rept 16
        st r1,[0x8000]
        .endr
        dec   r7
        bne   .L4
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#4
        call  report
; ---- 05 ldb r1,[8001] BRAM byte
        mfsr  r6,cyclo
        mov   r7,#100
.L5:
        .rept 16
        ldb r1,[0x8001]
        .endr
        dec   r7
        bne   .L5
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#5
        call  report
; ---- 06 stb r1,[8001] BRAM byte
        mfsr  r6,cyclo
        mov   r7,#100
.L6:
        .rept 16
        stb r1,[0x8001]
        .endr
        dec   r7
        bne   .L6
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#6
        call  report
; ---- 07 ldb r1,[FC84] I/O read
        mfsr  r6,cyclo
        mov   r7,#100
.L7:
        .rept 16
        ldb r1,[0xFC84]
        .endr
        dec   r7
        bne   .L7
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#7
        call  report
; ---- 08 stb r1,[FCC4] I/O write
        mov r1,#3
        mfsr  r6,cyclo
        mov   r7,#100
.L8:
        .rept 16
        stb r1,[0xFCC4]
        .endr
        dec   r7
        bne   .L8
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#8
        call  report
; ---- 09 mov r1,[C000] RAM word
        mfsr  r6,cyclo
        mov   r7,#100
.L9:
        .rept 16
        mov r1,[0xC000]
        .endr
        dec   r7
        bne   .L9
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#9
        call  report
; ---- 10 st  r1,[C000] RAM word
        mfsr  r6,cyclo
        mov   r7,#100
.L10:
        .rept 16
        st r1,[0xC000]
        .endr
        dec   r7
        bne   .L10
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#10
        call  report
; ---- 11 ldb r1,[C001] RAM byte
        mfsr  r6,cyclo
        mov   r7,#100
.L11:
        .rept 16
        ldb r1,[0xC001]
        .endr
        dec   r7
        bne   .L11
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#11
        call  report
; ---- 12 stb r1,[C001] RAM byte
        mfsr  r6,cyclo
        mov   r7,#100
.L12:
        .rept 16
        stb r1,[0xC001]
        .endr
        dec   r7
        bne   .L12
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#12
        call  report
; ---- 13 add r1,r2 (RAM code)
        mov   r1,#.Lrs13
        mov   r2,#0xD000
        mov   r3,#(.Lre13-.Lrs13)/2
.Lcp13: mov   r0,[r1]+
        st    r0,[r2]+
        dec   r3
        bne   .Lcp13
        mov   r5,#0xD000
        mov   r0,#13
        call  r5
        bra   .Lnx13
        .align 2
.Lrs13:
        mov   r4,r0
        mfsr  r6,cyclo
        mov   r7,#100
.R13:
        .rept 16
        add r1,r2
        .endr
        dec   r7
        bne   .R13
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,r4
        call  report
        ret
        .align 2
.Lre13:
.Lnx13:
; ---- 14 mov r1,[C000] (RAM code)
        mov   r1,#.Lrs14
        mov   r2,#0xD000
        mov   r3,#(.Lre14-.Lrs14)/2
.Lcp14: mov   r0,[r1]+
        st    r0,[r2]+
        dec   r3
        bne   .Lcp14
        mov   r5,#0xD000
        mov   r0,#14
        call  r5
        bra   .Lnx14
        .align 2
.Lrs14:
        mov   r4,r0
        mfsr  r6,cyclo
        mov   r7,#100
.R14:
        .rept 16
        mov r1,[0xC000]
        .endr
        dec   r7
        bne   .R14
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,r4
        call  report
        ret
        .align 2
.Lre14:
.Lnx14:
; ---- 15 add r1,[r2] (RAM code, RAM data)
        mov r2,#0xC000
        mov   r1,#.Lrs15
        mov   r2,#0xD000
        mov   r3,#(.Lre15-.Lrs15)/2
.Lcp15: mov   r0,[r1]+
        st    r0,[r2]+
        dec   r3
        bne   .Lcp15
        mov r2,#0xC000
        mov   r5,#0xD000
        mov   r0,#15
        call  r5
        bra   .Lnx15
        .align 2
.Lrs15:
        mov   r4,r0
        mfsr  r6,cyclo
        mov   r7,#100
.R15:
        .rept 16
        add r1,[r2]
        .endr
        dec   r7
        bne   .R15
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,r4
        call  report
        ret
        .align 2
.Lre15:
.Lnx15:
; ---- 16 beq not taken (short)
        mov r1,#1
        cmp r1,#2
        mfsr  r6,cyclo
        mov   r7,#100
.L16:
        .rept 16
        beq 1f
1:
        .endr
        dec   r7
        bne   .L16
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#16
        call  report
; ---- 17 bne taken (short)
        mov r1,#1
        cmp r1,#2
        mfsr  r6,cyclo
        mov   r7,#100
.L17:
        .rept 16
        bne 1f
1:
        .endr
        dec   r7
        bne   .L17
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#17
        call  report
; ---- 18 bra taken (short)
        mfsr  r6,cyclo
        mov   r7,#100
.L18:
        .rept 16
        bra 1f
1:
        .endr
        dec   r7
        bne   .L18
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#18
        call  report
; ---- 19 jmp taken (long)
        mfsr  r6,cyclo
        mov   r7,#100
.L19:
        .rept 16
        jmp 1f
1:
        .endr
        dec   r7
        bne   .L19
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#19
        call  report
; ---- 20 jeq not taken (long)
        mov r1,#1
        cmp r1,#2
        mfsr  r6,cyclo
        mov   r7,#100
.L20:
        .rept 16
        jeq 1f
1:
        .endr
        dec   r7
        bne   .L20
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#20
        call  report
; ---- 21 call + ret
        bra .Lj21
.Lsub21: ret
.Lj21:
        mfsr  r6,cyclo
        mov   r7,#100
.L21:
        .rept 16
        call .Lsub21
        .endr
        dec   r7
        bne   .L21
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#21
        call  report
; ---- 22 push + pop (st -[sp], mov [sp]+)
        mfsr  r6,cyclo
        mov   r7,#100
.L22:
        .rept 16
        st r1,-[sp]
        mov r1,[sp]+
        .endr
        dec   r7
        bne   .L22
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#22
        call  report
; ---- 23 shl r1,#3
        mfsr  r6,cyclo
        mov   r7,#100
.L23:
        .rept 16
        shl r1,#3
        .endr
        dec   r7
        bne   .L23
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#23
        call  report
; ---- 24 mul r1,r2
        mov r1,#123
        mov r2,#45
        mfsr  r6,cyclo
        mov   r7,#100
.L24:
        .rept 16
        mul r1,r2
        .endr
        dec   r7
        bne   .L24
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#24
        call  report
; ---- 25 divu r1,r3
        mov r1,#30000
        mov r3,#7
        mfsr  r6,cyclo
        mov   r7,#100
.L25:
        .rept 16
        divu r1,r3
        .endr
        dec   r7
        bne   .L25
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#25
        call  report
; ---- 26 add r1,[r2] ROM data
        mov r2,#0x1000
        mfsr  r6,cyclo
        mov   r7,#100
.L26:
        .rept 16
        add r1,[r2]
        .endr
        dec   r7
        bne   .L26
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#26
        call  report
; ---- 27 mov r1,[r2]+ RAM word
        mov r2,#0xC000
        mfsr  r6,cyclo
        mov   r7,#100
.L27:
        .rept 16
        mov r1,[r2]+
        .endr
        dec   r7
        bne   .L27
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#27
        call  report
; ---- 28 st r1,[r2]+ RAM word
        mov r2,#0xC000
        mfsr  r6,cyclo
        mov   r7,#100
.L28:
        .rept 16
        st r1,[r2]+
        .endr
        dec   r7
        bne   .L28
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#28
        call  report
; ---- 29 ldb r1,[r2]+ RAM byte
        mov r2,#0xC000
        mfsr  r6,cyclo
        mov   r7,#100
.L29:
        .rept 16
        ldb r1,[r2]+
        .endr
        dec   r7
        bne   .L29
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#29
        call  report
; ---- 30 pushm {r8-r10} + popm
        mfsr  r6,cyclo
        mov   r7,#20
.L30:
        .rept 16
        pushm {r8-r10}
        popm {r8-r10}
        .endr
        dec   r7
        bne   .L30
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#30
        call  report
; ---- 31 pushm {r8} + popm
        mfsr  r6,cyclo
        mov   r7,#20
.L31:
        .rept 16
        pushm {r8}
        popm {r8}
        .endr
        dec   r7
        bne   .L31
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#31
        call  report
; ---- 32 ldb r1,[r2+3] (indexed)
        mov r2,#0xC000
        mfsr  r6,cyclo
        mov   r7,#100
.L32:
        .rept 16
        ldb r1,[r2+3]
        .endr
        dec   r7
        bne   .L32
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#32
        call  report
; ---- 33 add r1,#1000 (imm16)
        mfsr  r6,cyclo
        mov   r7,#100
.L33:
        .rept 16
        add r1,#1000
        .endr
        dec   r7
        bne   .L33
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#33
        call  report
; ---- 34 cmp r1,#5 (imm4)
        mfsr  r6,cyclo
        mov   r7,#100
.L34:
        .rept 16
        cmp r1,#5
        .endr
        dec   r7
        bne   .L34
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#34
        call  report
; ---- 35 lea r1,[r2+4]
        mov r2,#0xC000
        mfsr  r6,cyclo
        mov   r7,#100
.L35:
        .rept 16
        lea r1,[r2+4]
        .endr
        dec   r7
        bne   .L35
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#35
        call  report
; ---- 36 ldbs r1,[r2]
        mov r2,#0xC000
        mfsr  r6,cyclo
        mov   r7,#100
.L36:
        .rept 16
        ldbs r1,[r2]
        .endr
        dec   r7
        bne   .L36
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#36
        call  report
; ---- 37 neg r1 (unary)
        mfsr  r6,cyclo
        mov   r7,#100
.L37:
        .rept 16
        neg r1
        .endr
        dec   r7
        bne   .L37
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#37
        call  report
; ---- 38 scc: seteq r1
        mfsr  r6,cyclo
        mov   r7,#100
.L38:
        .rept 16
        seteq r1
        .endr
        dec   r7
        bne   .L38
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#38
        call  report
; ---- 39 xchg r1,[r2]
        mov r2,#0xC000
        mfsr  r6,cyclo
        mov   r7,#100
.L39:
        .rept 16
        xchg r1,[r2]
        .endr
        dec   r7
        bne   .L39
        mfsr  r5,cyclo
        sub   r5,r6
        mov   r0,#39
        call  report
        mov   r2,#6
.Lend:  mov   r3,#0
.Lend2: dec   r3
        bne   .Lend2
        dec   r2
        bne   .Lend
        clr   r0
        ret
; report: r0 = test number (decimal 0..99), r5 = clocks -> "TT HHHH\n" on the UART
report: mov   r2,r0
        mov   r3,#10
        mov   r1,r2
        divu  r1,r3
        mov   r0,r1
        add   r0,#0x30
        call  putc
        mov   r0,r2
        modu  r0,r3
        add   r0,#0x30
        call  putc
        mov   r0,#0x20
        call  putc
        mov   r3,#12
.Lhx:   mov   r0,r5
        shr   r0,r3
        and   r0,#15
        cmp   r0,#10
        jlo   .Ld
        add   r0,#7
.Ld:    add   r0,#0x30
        call  putc
        sub   r3,#4
        jge   .Lhx
        mov   r0,#10
putc:   ldb   r1,[0xFC84]
        and   r1,#1
        jeq   putc
        stb   r0,[0xFC80]
        ret
