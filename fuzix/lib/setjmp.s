; SPDX-License-Identifier: MIT
; ============================================================
; YSD9000_poc  fuzix/lib/setjmp.s
; Version : 0.1.0
; Date    : 2026-10-09
; History :
;   0.1.0  2026-10-09  Initial release (FUZIX port).
; ============================================================
; int setjmp(jmp_buf)  /  void longjmp(jmp_buf, int):  jmp_buf = r8..r14, sp, return address (10 words)
        .text
        .global _setjmp
        .global _longjmp
_setjmp:
        mov   r1,[sp+2]
        st    r8,[r1]
        st    r9,[r1+2]
        st    r10,[r1+4]
        st    r11,[r1+6]
        st    r12,[r1+8]
        st    r13,[r1+10]
        st    r14,[r1+12]
        mov   r2,sp
        add   r2,#2                      ; sp after the return
        st    r2,[r1+14]
        mov   r2,[sp]
        st    r2,[r1+16]
        clr   r0
        ret
_longjmp:
        mov   r1,[sp+2]
        mov   r0,[sp+4]
        tst   r0,r0
        jne   1f
        mov   r0,#1
1:      mov   r8,[r1]
        mov   r9,[r1+2]
        mov   r10,[r1+4]
        mov   r11,[r1+6]
        mov   r12,[r1+8]
        mov   r13,[r1+10]
        mov   r14,[r1+12]
        mov   r2,[r1+16]
        mov   sp,[r1+14]
        jmp   r2
