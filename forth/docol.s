; ============================================================
; YSD9000_poc  forth/docol.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
; direct-threaded colon definitions begin with `call __docol`; CALL pushes the address of the body (pfa)
        .text
        .global __docol
__docol:
        mov   r12,[sp]+          ; w = pfa
        st    r13,-[r14]         ; push ip on the return stack
        mov   r13,r12            ; ip = pfa
        jmp   [r13]+             ; NEXT

; CREATE/VARIABLE children made by the resident compiler: code field = `call __dovar`; CALL pushed the pfa
        .global __dovar
__dovar:
        mov   r12,[sp]+          ; w = pfa
        st    r11,-[sp]          ; push old top
        mov   r11,r12            ; tos = pfa
        jmp   [r13]+
; CONSTANT children: value stored in the first body cell
        .global __doconst
__doconst:
        mov   r12,[sp]+
        st    r11,-[sp]
        mov   r11,[r12]
        jmp   [r13]+
