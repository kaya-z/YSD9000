; ============================================================
; YSD9000_poc  lib/strasm.s
; Version : 0.1.0
; Date    : 2026-10-20
; History :
;   0.1.0  2026-10-20  Initial release: strcpy and strcmp by hand (docs/PERFORMANCE.md).
; ============================================================
; strcpy and strcmp in assembler (C ABI: arguments on the stack, result in r0; r0-r7 are free).
; Both pointers on an even address: one word at a time (the zero byte is looked for in the low and in the high byte of the word; a word access never
; leaves the page that holds the string, because the word with the terminator is aligned).  Otherwise one byte at a time.  Two words / characters per turn of
; the loop (a taken branch costs 7 clocks, one that is not taken 3).
        .text
        .global _strcpy
        .global _strcmp

; char *strcpy(char *d, const char *s)
_strcpy:
        mov   r2,[sp+4]                 ; s
        mov   r3,[sp+2]                 ; d
        mov   r4,r3                     ; the result
        mov   r5,r2
        or    r5,r3
        and   r5,#1
        bne   7f                        ; an odd address: bytes
        mov   r6,#0x00FF
        mov   r7,#0xFF00
1:      mov   r5,[r2]+
        tst   r5,r6
        beq   3f                        ; the low byte is the terminator
        tst   r5,r7
        beq   4f                        ; the high byte is
        st    r5,[r3]+
        mov   r5,[r2]+
        tst   r5,r6
        beq   3f
        tst   r5,r7
        beq   4f
        st    r5,[r3]+
        bra   1b
3:      stb   r5,[r3]                   ; (r5 low byte = 0)
        mov   r0,r4
        ret
4:      st    r5,[r3]                   ; the last character and the terminator
        mov   r0,r4
        ret
7:      ldb   r5,[r2]+
        stb   r5,[r3]+
        tst   r5,r5
        beq   8f
        ldb   r5,[r2]+
        stb   r5,[r3]+
        tst   r5,r5
        bne   7b
8:      mov   r0,r4
        ret

; int strcmp(const char *a, const char *b)
_strcmp:
        mov   r2,[sp+4]                 ; b
        mov   r3,[sp+2]                 ; a
        mov   r4,r2
        or    r4,r3
        and   r4,#1
        bne   7f
        mov   r6,#0x00FF
        mov   r7,#0xFF00
1:      mov   r4,[r3]+                  ; a word of a, compared with the word of b
        cmp   r4,[r2]+
        bne   5f
        tst   r4,r6                     ; equal words: a zero byte ends both strings
        beq   6f
        tst   r4,r7
        beq   6f
        mov   r4,[r3]+
        cmp   r4,[r2]+
        bne   5f
        tst   r4,r6
        beq   6f
        tst   r4,r7
        bne   1b
6:      clr   r0
        ret
5:      mov   r5,[r2-2]                 ; the words differ (r4 = a's, r5 = b's): the low bytes first, then the high bytes
        mov   r2,r4
        and   r2,r6
        mov   r3,r5
        and   r3,r6
        sub   r2,r3
        bne   9f
        tst   r3,r3
        beq   6b                        ; equal low bytes that are both zero: the strings are equal
        shr   r4,#8
        shr   r5,#8
        sub   r4,r5
        mov   r0,r4
        ret
9:      mov   r0,r2
        ret
7:      ldb   r4,[r3]+
        ldb   r5,[r2]+
        cmp   r4,r5
        bne   8f
        tst   r4,r4
        bne   7b
        clr   r0
        ret
8:      sub   r4,r5
        mov   r0,r4
        ret
