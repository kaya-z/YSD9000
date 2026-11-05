; ============================================================
; YSD9000_poc  fpga/study/strinsn/lib/strasm_str.s (STUDY: strasm.s with SCPY / SCMP / SLEN; not part of the build)
; Version : 0.1.0
; Date    : 2026-10-23
; History :
;   0.1.0  2026-10-20  Initial release: strcpy and strcmp by hand (docs/PERFORMANCE.md).
;   0.2.0  2026-10-20  memcpy, memset, strlen, strcat.
;   0.3.0  2026-10-23  strcpy, strcmp, strlen look for the zero byte with TSTZ (one instruction for both bytes of a word; ISA 0.3.0).
; ============================================================
; strcpy, strcmp, memcpy, memset, strlen and strcat in assembler (C ABI: arguments on the stack, result in r0; r0-r7 are free).
; Both pointers on an even address: one word at a time (the zero byte is looked for in the low and in the high byte of the word; a word access never
; leaves the page that holds the string, because the word with the terminator is aligned).  Otherwise one byte at a time.  Two words / characters per turn of
; the loop (a taken branch costs 7 clocks, one that is not taken 3).
        .text
        .global _strcpy
        .global _strcmp
        .global _memcpy
        .global _memset
        .global _strlen
        .global _strcat

; char *strcpy(char *d, const char *s)
_strcpy:
        mov   r2,[sp+4]                 ; s
        mov   r3,[sp+2]                 ; d
        mov   r0,r3                     ; the result
        .word 0xD990                  ; scpy  r3,r2   (STUDY: SCPY rd,rs)
        ret

; int strcmp(const char *a, const char *b)
_strcmp:
        mov   r2,[sp+4]                 ; b
        mov   r3,[sp+2]                 ; a
        .word 0xD991                  ; scmp  r3,r2   (STUDY: SCMP rd,rs: r3, r2 point at the bytes that differ, or at the terminators)
        ldb   r4,[r3]
        ldb   r5,[r2]
        sub   r4,r5
        mov   r0,r4
        ret

; void *memcpy(void *d, const void *s, size_t n)       (no overlap)
; Both pointers of the same parity: one byte first when they are odd, then 8 bytes (4 words) per turn, then the words and the byte that are left.
; Pointers of different parity: bytes, two per turn.
_memcpy:
        mov   r3,[sp+2]                 ; d
        mov   r2,[sp+4]                 ; s
        mov   r5,[sp+6]                 ; n
        mov   r4,r3                     ; the result
        tst   r5,r5
        beq   9f
        mov   r0,r2
        xor   r0,r3
        tst   r0,#1
        bne   8f                        ; different parity: bytes
        tst   r3,#1
        beq   1f
        ldb   r0,[r2]+                  ; odd: one byte, then both are even
        stb   r0,[r3]+
        dec   r5
        beq   9f
1:      mov   r6,r5
        shr   r6,#3
        beq   3f
2:      mov   r7,[r2]+
        st    r7,[r3]+
        mov   r7,[r2]+
        st    r7,[r3]+
        mov   r7,[r2]+
        st    r7,[r3]+
        mov   r7,[r2]+
        st    r7,[r3]+
        dec   r6
        bne   2b
3:      mov   r6,r5
        shr   r6,#1
        and   r6,#3
        beq   5f
4:      mov   r7,[r2]+
        st    r7,[r3]+
        dec   r6
        bne   4b
5:      tst   r5,#1
        beq   9f
        ldb   r7,[r2]
        stb   r7,[r3]
9:      mov   r0,r4
        ret
8:      tst   r5,#1                     ; bytes: an odd count first
        beq   7f
        ldb   r0,[r2]+
        stb   r0,[r3]+
        dec   r5
        beq   9b
7:      ldb   r0,[r2]+
        stb   r0,[r3]+
        ldb   r0,[r2]+
        stb   r0,[r3]+
        sub   r5,#2
        bne   7b
        bra   9b

; void *memset(void *d, int c, size_t n)
_memset:
        mov   r3,[sp+2]                 ; d
        mov   r0,[sp+4]
        mov   r5,[sp+6]                 ; n
        mov   r4,r3                     ; the result
        and   r0,#0xFF
        mov   r7,r0
        shl   r7,#8
        or    r7,r0                     ; the byte twice
        tst   r5,r5
        beq   9f
        tst   r3,#1
        beq   1f
        stb   r0,[r3]+                  ; odd: one byte, then even
        dec   r5
        beq   9f
1:      mov   r6,r5
        shr   r6,#3
        beq   3f
2:      st    r7,[r3]+
        st    r7,[r3]+
        st    r7,[r3]+
        st    r7,[r3]+
        dec   r6
        bne   2b
3:      mov   r6,r5
        shr   r6,#1
        and   r6,#3
        beq   5f
4:      st    r7,[r3]+
        dec   r6
        bne   4b
5:      tst   r5,#1
        beq   9f
        stb   r0,[r3]
9:      mov   r0,r4
        ret

; size_t strlen(const char *s)
_strlen:
        mov   r2,[sp+2]
        .word 0xD812                  ; slen  r0,r2   (STUDY: SLEN rd,rs)
        ret

; char *strcat(char *d, const char *s)     = strcpy(d + strlen(d), s); d
_strcat:
        mov   r0,[sp+2]
        st    r0,-[sp]
        call  _strlen                   ; (the argument is at [sp+2] here, too)
        add   sp,#2
        mov   r1,[sp+2]
        add   r0,r1                     ; the end of d
        mov   r1,[sp+4]
        st    r1,-[sp]                  ; s
        st    r0,-[sp]                  ; d + strlen(d)
        call  _strcpy
        add   sp,#4
        mov   r0,[sp+2]
        ret
