; ============================================================
; YSD9000_poc  mk09/apps/basic/sfpa.s
; Version : 0.1.0
; Date    : 2026-10-23
; History :
;   0.1.0  2026-10-26  Fix: lshl moves the low word up by 16 only when it stays below the bit 27 (f_add with a small difference of nearly equal numbers, f_from_long).
;   0.1.0  2026-10-26  f_div and f_from_long in assembler.
;   0.1.0  2026-10-23  Initial release: f_add and f_mul in YSD9000 assembler (the C versions in sfp.h are the reference).
; ============================================================
; SPDX-License-Identifier: MIT
; Copyright (c) 2026 YUKARI Semiconductor Devices
; The hot parts of the soft floating point of the BASIC (sfp.h), in assembler:   f32 f_add(f32 a, f32 b)    f32 f_mul(f32 a, f32 b)
;   f32 f_div(f32 a, f32 b)    f32 f_from_long(s32 n)
; IEEE 754 single precision, round to nearest even, no NaN / infinity / denormals (as in sfp.h: a result that is too small is 0, one that is
; too big sets sfp_err = 1 and is the biggest number).  sfp.h is the reference; apps/sfptest.c and tests/sfp_test.c compare with the float of the PC.
; C ABI of ysd-cc: the arguments are on the stack, a.lo = [sp+2], a.hi = [sp+4], b.lo = [sp+6], b.hi = [sp+8]; the result is r0 (low word) : r1 (high word).
; r0-r7 are free; r8-r10 are saved here.
        .text
        .global _f_add
        .global _f_mul
        .global _f_div
        .global _f_from_long
        .comm   _sfp_err, 2

; ---- the common end: r1:r0 = m (the hidden bit at bit 26, then 2 guard bits and a sticky bit), r4 = biased exponent (signed), r10 = sign (0 or 0x8000);
;      rounds to nearest even, packs, stores the result in r0 (low) : r1 (high), restores r8-r10 and returns
pack:
        mov   r6,r0
        and   r6,#7                     ; g
        shr   r0,#3                     ; m >>= 3
        mov   r7,r1
        shl   r7,#13
        or    r0,r7
        shr   r1,#3
        cmp   r6,#4
        blo   2f
        bhi   1f
        tst   r0,#1                     ; g == 4: a tie, up only if odd
        beq   2f
1:      add   r0,#1
        adc   r1,#0
        cmp   r1,#0x100
        bne   2f
        mov   r1,#0x80                  ; 0x1000000 -> 0x800000, one more in the exponent
        clr   r0
        inc   r4
2:      cmp   r4,#255
        bge   ovf
        tst   r4,r4
        ble   zero
        shl   r4,#7
        and   r1,#0x7F
        or    r1,r4
        or    r1,r10
        bra   out
ovf:    mov   r2,#1
        stb   r2,[_sfp_err]             ; sfp_err = 1
        mov   r0,#0xFFFF
        mov   r1,#0x7F7F
        or    r1,r10
        bra   out
zero:   clr   r0
        clr   r1
out:    mov   r10,[sp]+                 ; restore r8-r10
        mov   r9,[sp]+
        mov   r8,[sp]+
        ret

; ---- f32 f_mul(f32 a, f32 b)
_f_mul:
        st    r8,-[sp]
        st    r9,-[sp]
        st    r10,-[sp]
        mov   r2,[sp+10]                ; a.hi
        mov   r3,[sp+14]                ; b.hi
        mov   r10,r2
        xor   r10,r3
        and   r10,#0x8000               ; the sign of the result
        mov   r4,r2
        shr   r4,#7
        zxt   r4                        ; ea
        beq   zero
        mov   r5,r3
        shr   r5,#7
        zxt   r5                        ; eb
        beq   zero
        add   r4,r5
        sub   r4,#127                   ; e
        and   r2,#0x7F
        or    r2,#0x80                  ; A1, the top 8 bits of the mantissa of a
        and   r3,#0x7F
        or    r3,#0x80                  ; B1
        mov   r0,[sp+8]                 ; A0, the low 16 bits
        mov   r1,[sp+12]                ; B0
        ; the product P = P2:P1:P0 (48 bits) = A0*B0 + (A1*B0 + A0*B1) << 16 + (A1*B1) << 32
        mov   r5,r0
        mul   r5,r1                     ; P0
        mov   r6,r0
        mulhu r6,r1                     ; P1
        clr   r7                        ; P2
        mov   r8,r2
        mulhu r8,r1
        mov   r9,r2
        mul   r9,r1                     ; A1*B0
        add   r6,r9
        adc   r7,r8
        mov   r8,r0
        mulhu r8,r3
        mov   r9,r0
        mul   r9,r3                     ; A0*B1
        add   r6,r9
        adc   r7,r8
        mov   r9,r2
        mul   r9,r3                     ; A1*B1
        add   r7,r9
        tst   r7,#0x8000                ; the top bit of P is bit 47 or bit 46
        bne   1f
        shl   r5,#1                     ; bit 46: shift left once
        rcl   r6
        rcl   r7
        bra   2f
1:      inc   r4
2:      mov   r8,r6                     ; M = P bits 47..24, g = bit 23, st = the bits below; m = M << 3 | g << 2 | st
        shr   r8,#7
        and   r8,#1                     ; g
        mov   r9,r6
        and   r9,#0x7F
        or    r9,r5
        beq   3f
        mov   r9,#1                     ; st
3:      shl   r8,#2
        or    r8,r9                     ; g << 2 | st
        mov   r0,r6
        shr   r0,#8
        mov   r1,r7
        shl   r1,#8
        or    r0,r1                     ; M0 (the low 16 bits of M)
        shr   r7,#8                     ; M1 (the high 8 bits)
        mov   r1,r7
        shl   r1,#3
        mov   r2,r0
        shr   r2,#13
        or    r1,r2                     ; m.hi
        shl   r0,#3
        or    r0,r8                     ; m.lo
        bra   pack

; ---- f32 f_add(f32 a, f32 b)
_f_add:
        st    r8,-[sp]
        st    r9,-[sp]
        st    r10,-[sp]
        mov   r0,[sp+8]                 ; a
        mov   r1,[sp+10]
        mov   r2,[sp+12]                ; b
        mov   r3,[sp+14]
        mov   r4,r1
        shr   r4,#7
        zxt   r4                        ; ea
        beq   retb                      ; a is 0: the result is b
        mov   r5,r3
        shr   r5,#7
        zxt   r5                        ; eb
        beq   out                       ; b is 0: the result is a (r0, r1)
        cmp   r4,r5                     ; the one with the bigger magnitude first
        bhi   9f
        blo   8f
        mov   r6,r1
        and   r6,#0x7F
        mov   r7,r3
        and   r7,#0x7F
        cmp   r6,r7
        bhi   9f
        blo   8f
        cmp   r0,r2
        bhs   9f
8:      xchg  r0,r2
        xchg  r1,r3
        xchg  r4,r5
9:      mov   r6,r4
        sub   r6,r5                     ; d
        cmp   r6,#26
        bhi   out                       ; b is too small to matter: the result is a
        mov   r10,r1
        and   r10,#0x8000               ; the sign of the result (that of a)
        mov   r8,r1
        xor   r8,r3
        and   r8,#0x8000                ; not 0: the signs differ, subtract
        and   r1,#0x7F
        or    r1,#0x80                  ; ma = mantissa(a) << 3
        mov   r7,r0
        shr   r7,#13
        shl   r1,#3
        or    r1,r7
        shl   r0,#3
        and   r3,#0x7F
        or    r3,#0x80                  ; mb = mantissa(b) << 3
        mov   r7,r2
        shr   r7,#13
        shl   r3,#3
        or    r3,r7
        shl   r2,#3
        clr   r7                        ; mb >>= d, the bits shifted out are collected in r7 (the sticky bit)
        cmp   r6,#16
        blo   4f
        or    r7,r2
        mov   r2,r3
        clr   r3
        sub   r6,#16
4:      tst   r6,r6
        beq   5f
        mov   r9,#1
        shl   r9,r6
        dec   r9
        and   r9,r2
        or    r7,r9
        mov   r9,r3
        mov   r5,#16
        sub   r5,r6
        shl   r9,r5                     ; the bits of the high word that move to the low word
        shr   r2,r6
        shr   r3,r6
        or    r2,r9
5:      tst   r7,r7
        beq   6f
        or    r2,#1
6:      tst   r8,r8
        bne   7f
        add   r0,r2                     ; ma += mb
        adc   r1,r3
        bra   lchk
7:      sub   r0,r2                     ; ma -= mb
        sbc   r1,r3
lchk:   mov   r6,r0
        or    r6,r1
        beq   zero
        tst   r1,#0x0800                ; ma >= 2^27: one bit right (the lost bit is sticky), one more in the exponent
        beq   lshl
        mov   r6,r0
        and   r6,#1
        shr   r1,#1
        rcr   r0
        or    r0,r6
        inc   r4
        bra   pack
lshl:   tst   r1,r1                     ; else shift left until the bit 26 is set
        bne   lbit
        tst   r0,#0xF800                ; (only a word that stays below the bit 27 can be moved up by 16 at once)
        bne   lbit
        mov   r1,r0
        clr   r0
        sub   r4,#16
        bra   lshl
lbit:   tst   r1,#0x0400
        bne   pack
        shl   r0,#1
        rcl   r1
        dec   r4
        bra   lbit
retb:   mov   r0,r2
        mov   r1,r3
        bra   out

; ---- f32 f_div(f32 a, f32 b)   (restoring division, 27 quotient bits, then the sticky bit)
_f_div:
        st    r8,-[sp]
        st    r9,-[sp]
        st    r10,-[sp]
        mov   r2,[sp+10]                ; a.hi
        mov   r3,[sp+14]                ; b.hi
        mov   r10,r2
        xor   r10,r3
        and   r10,#0x8000               ; the sign of the result
        mov   r5,r3
        shr   r5,#7
        zxt   r5                        ; eb
        beq   divz                      ; division by zero
        mov   r4,r2
        shr   r4,#7
        zxt   r4                        ; ea
        beq   zero                      ; 0 / b = 0
        sub   r4,r5
        add   r4,#127                   ; e
        mov   r6,r3
        and   r6,#0x7F
        or    r6,#0x80                  ; B = mantissa(b): r6 (high) : r5 (low)
        mov   r5,[sp+12]
        mov   r3,r2
        and   r3,#0x7F
        or    r3,#0x80                  ; R = mantissa(a): r3 (high) : r2 (low)
        mov   r2,[sp+8]
        cmp   r3,r6                     ; R < B: one more bit to the left (and one less in the exponent)
        blo   dsh
        bhi   dgo
        cmp   r2,r5
        bhs   dgo
dsh:    shl   r2,#1
        rcl   r3
        dec   r4
dgo:    clr   r0                        ; Q = r1 : r0
        clr   r1
        mov   r7,#27                    ; 24 bits and 3 guard bits
dlp:    shl   r0,#1
        rcl   r1
        mov   r8,r2                     ; R - B
        mov   r9,r3
        sub   r8,r5
        sbc   r9,r6
        blo   dno                       ; a borrow: R < B
        mov   r2,r8
        mov   r3,r9
        or    r0,#1
dno:    shl   r2,#1
        rcl   r3
        dec   r7
        bne   dlp
        mov   r6,r2                     ; a remainder: the sticky bit
        or    r6,r3
        beq   pack
        or    r0,#1
        bra   pack
divz:   mov   r2,#2
        stb   r2,[_sfp_err]             ; sfp_err = 2
        mov   r0,#0xFFFF
        mov   r1,#0x7F7F                ; the biggest number
        bra   out

; ---- f32 f_from_long(s32 n)
_f_from_long:
        st    r8,-[sp]
        st    r9,-[sp]
        st    r10,-[sp]
        mov   r0,[sp+8]                 ; n.lo
        mov   r1,[sp+10]                ; n.hi
        mov   r2,r0
        or    r2,r1
        beq   zero
        clr   r10
        tst   r1,r1
        bge   fl1
        mov   r10,#0x8000               ; negative: the sign, and the absolute value
        not   r0
        not   r1
        add   r0,#1
        adc   r1,#0
fl1:    mov   r4,#153                   ; the exponent when the bit 26 is the top bit
fl2:    tst   r1,#0xF800                ; bits 27 and up: shift right, the bits that go are the sticky bit
        beq   lshl
        mov   r6,r0
        and   r6,#1
        shr   r1,#1
        rcr   r0
        or    r0,r6
        inc   r4
        bra   fl2
