; ============================================================
; YSD9000_poc  lib/rt.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
; YSD9000_poc runtime helpers for 32-bit `long` arithmetic (C ABI: args on the stack, result r0 (lo) : r1 (hi))
        .text
        .global ___mulsi3
        .global ___ashlsi3
        .global ___lshrsi3
        .global ___ashrsi3

; long __mulsi3(long a, long b):  args a.lo=[sp+2] a.hi=[sp+4] b.lo=[sp+6] b.hi=[sp+8]
___mulsi3:
        mov   r0,[sp+2]
        mov   r1,[sp+6]
        mov   r2,r0
        mulhu r2,r1                     ; high word of alo*blo
        mul   r0,r1                     ; low  word of alo*blo
        mov   r3,[sp+2]
        mov   r1,[sp+8]
        mul   r3,r1                     ; alo*bhi
        add   r2,r3
        mov   r3,[sp+4]
        mov   r1,[sp+6]
        mul   r3,r1                     ; ahi*blo
        add   r2,r3
        mov   r1,r2
        ret

; long __ashlsi3(long a, int n)
___ashlsi3:
        mov   r2,[sp+6]
        and   r2,#31
        mov   r0,[sp+2]
        mov   r1,[sp+4]
        cmp   r2,#16
        bhs   1f
        shl   r1,r2
        mov   r3,#16
        sub   r3,r2
        mov   r2,[sp+2]
        shr   r2,r3
        or    r1,r2
        mov   r2,[sp+6]
        and   r2,#31
        mov   r0,[sp+2]
        shl   r0,r2
        ret
1:      sub   r2,#16
        mov   r1,r0
        shl   r1,r2
        clr   r0
        ret

; unsigned long __lshrsi3(unsigned long a, int n)
___lshrsi3:
        mov   r2,[sp+6]
        and   r2,#31
        mov   r0,[sp+2]
        mov   r1,[sp+4]
        cmp   r2,#16
        bhs   1f
        shr   r0,r2
        mov   r3,#16
        sub   r3,r2
        mov   r2,[sp+4]
        shl   r2,r3
        or    r0,r2
        mov   r2,[sp+6]
        and   r2,#31
        mov   r1,[sp+4]
        shr   r1,r2
        ret
1:      sub   r2,#16
        mov   r0,r1
        shr   r0,r2
        clr   r1
        ret

; long __ashrsi3(long a, int n)
___ashrsi3:
        mov   r2,[sp+6]
        and   r2,#31
        mov   r0,[sp+2]
        mov   r1,[sp+4]
        cmp   r2,#16
        bhs   1f
        shr   r0,r2
        mov   r3,#16
        sub   r3,r2
        mov   r2,[sp+4]
        shl   r2,r3
        or    r0,r2
        mov   r2,[sp+6]
        and   r2,#31
        mov   r1,[sp+4]
        sar   r1,r2
        ret
1:      sub   r2,#16
        mov   r0,r1
        sar   r0,r2
        mov   r1,[sp+4]
        sar   r1,#15
        ret
