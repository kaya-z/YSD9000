; ============================================================
; YSD9000_poc  fpga/hwtest/bramtest.s
; Version : 0.1.0
; Date    : 2026-10-25
; History :
;   0.1.0  2026-10-25  Initial release.
; ============================================================
; Test of the boot RAM (block RAM, logical 8000-BFFF) on the board with the access patterns of the SORA kernel (stacks with -[sp] / [sp]+, SWAP = xchg,
; bytes, ...) and a scan of the whole RAM with 6 patterns.  It is a "kernel" for the boot loader: build and run it with fpga/hwtest/run.sh.
; It found the single-bit errors of the block RAM that was inferred as a dual-port RAM (ysd_soc.v 0.3.3).
; BRAM diagnostic "kernel" for the SORA boot loader: tests the boot RAM (logical 8000-BFFF) with the access patterns of the Forth kernel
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
        mov   r3,#0x1C
        mov   r4,#0xC040
        mapw  r3,r4
        mov   sp,#0xCFFE
        mov   r6,#msg_title
        call  puts
        mov   r9,#1                     ; test number
        mov   r10,#tests
nexttest:
        mov   r0,r9
        call  putdec
        mov   r6,#msg_colon
        call  puts
        mov   r5,[r10]+
        tst   r5,r5
        jeq   done
        call  r5
        tst   r0,r0
        jne   fail
        mov   r6,#msg_ok
        call  puts
        inc   r9
        bra   nexttest
fail:   mov   r8,r0
        mov   r6,#msg_fail
        call  puts
        mov   r0,r8                     ; r0 = error info
        call  puthex
        mov   r0,r1
        call  puthex
        mov   r0,r2
        call  puthex
        mov   r6,#msg_crlf
        call  puts
        inc   r9
        bra   nexttest
done:   mov   r6,#msg_end
        call  puts
        halt

        .align 2
tests:  .word t_pushpop, t_pp2, t_pp3, t_pp2, t_pp3, 0

; ---- 1: ascending word stores with [r]+, then read back
t_ascend:
        mov   r3,#0x8000
        mov   r4,#0x1234
        mov   r5,#256
1:      st    r4,[r3]+
        add   r4,#0x0101
        dec   r5
        jne   1b
        mov   r3,#0x8000
        mov   r4,#0x1234
        mov   r5,#256
2:      mov   r0,[r3]+
        cmp   r0,r4
        jne   bad
        add   r4,#0x0101
        dec   r5
        jne   2b
        clr   r0
        ret
bad:    mov   r2,r4                     ; r0 = got (error), r1 = address, r2 = expected
        mov   r1,r3
        ret

; ---- 2: push with -[sp] (data stack), pop with [sp]+, 100 values
t_pushpop:
        mov   r8,sp
        mov   sp,#0xBF00
        mov   r4,#0x4321
        mov   r5,#100
1:      st    r4,-[sp]
        add   r4,#0x0107
        dec   r5
        jne   1b
        mov   r5,#100
        mov   r6,#0x4321
        add   r6,#0x0107*99             ; the last pushed value comes first
2:      mov   r0,[sp]+
        cmp   r0,r6
        jne   bad2
        sub   r6,#0x0107
        dec   r5
        jne   2b
        mov   sp,r8
        clr   r0
        ret
bad2:   mov   r2,r6
        mov   r1,sp
        mov   sp,r8
        ret

; ---- 3: SWAP of the Forth kernel: xchg tos,[sp]
t_swap:
        mov   r8,sp
        mov   sp,#0xBF00
        mov   r4,#0x1111
        mov   r5,#0x2222
        st    r5,-[sp]
        mov   r11,r4                    ; tos = 1111, [sp] = 2222
        mov   r7,#200
1:      xchg  r11,[sp]
        dec   r7
        jne   1b                        ; even number of swaps
        cmp   r11,#0x1111
        jne   bad3
        mov   r0,[sp]
        cmp   r0,#0x2222
        jne   bad3
        xchg  r11,[sp]                  ; once more
        cmp   r11,#0x2222
        jne   bad3
        mov   r0,[sp]
        cmp   r0,#0x1111
        jne   bad3
        mov   sp,r8
        clr   r0
        ret
bad3:   mov   r1,r11
        mov   r2,[sp]
        mov   sp,r8
        mov   r0,#3
        ret

; ---- 4: byte stores and loads, odd and even addresses, mixed with word accesses
t_bytes:
        mov   r3,#0x8400
        clr   r4
        mov   r5,#255
1:      stb   r4,[r3]
        inc   r3
        add   r4,#3
        dec   r5
        jne   1b
        mov   r3,#0x8400
        clr   r4
        mov   r5,#255
2:      ldb   r0,[r3]
        and   r4,#0xFF
        cmp   r0,r4
        jne   bad4
        inc   r3
        add   r4,#3
        dec   r5
        jne   2b
        ; word read of two bytes written separately
        mov   r0,[0x8400]
        cmp   r0,#0x0300
        jne   bad4w
        clr   r0
        ret
bad4:   mov   r1,r3
        mov   r2,r4
        ret
bad4w:  mov   r1,#0x8400
        mov   r2,#0x0300
        ret

; ---- 5: write then read the same word at once, with other accesses in between
t_raw:
        mov   r3,#0x8800
        mov   r4,#0xA5A5
        mov   r5,#200
1:      st    r4,[r3]
        mov   r0,[r3]
        cmp   r0,r4
        jne   bad5
        st    r4,[r3+2]
        st    r5,[r3+4]
        mov   r1,[r3+2]
        mov   r2,[r3+4]
        cmp   r1,r4
        jne   bad5b
        cmp   r2,r5
        jne   bad5c
        xor   r4,r5
        add   r4,#0x1357
        dec   r5
        jne   1b
        clr   r0
        ret
bad5:   mov   r1,r3
        mov   r2,r4
        ret
bad5b:  mov   r0,r1
        mov   r1,#0xBBBB
        mov   r2,r4
        ret
bad5c:  mov   r0,r2
        mov   r1,#0xCCCC
        mov   r2,r5
        ret

; ---- 6: scattered addresses (stride 42 bytes mod 6144), distinct values: write all, then read all
t_lfsr:
        mov   r4,#0xACE1
        mov   r5,#500
        clr   r3
1:      call  lfsr
        mov   r6,r3
        add   r6,#0x9000
        st    r4,[r6]
        add   r3,#42
        cmp   r3,#6144
        jlo   2f
        sub   r3,#6144
2:      dec   r5
        jne   1b
        mov   r4,#0xACE1
        mov   r5,#500
        clr   r3
3:      call  lfsr
        mov   r6,r3
        add   r6,#0x9000
        mov   r0,[r6]
        cmp   r0,r4
        jne   bad6
        add   r3,#42
        cmp   r3,#6144
        jlo   4f
        sub   r3,#6144
4:      dec   r5
        jne   3b
        clr   r0
        ret
bad6:   mov   r1,r6
        mov   r2,r4
        ret
lfsr:   mov   r0,r4
        shr   r4,#1
        and   r0,#1
        jeq   1f
        xor   r4,#0xB400
1:      ret

; ---- 7: OVER and DUP of the Forth kernel: mov r0,[sp]; st tos,-[sp]; mov tos,r0
t_over:
        mov   r8,sp
        mov   sp,#0xBF00
        mov   r11,#0x0102
        mov   r4,#0x0304
        st    r4,-[sp]
        mov   r7,#300
1:      mov   r0,[sp]
        st    r11,-[sp]
        mov   r11,r0
        mov   r0,[sp]+                  ; drop one
        mov   r11,[sp]+
        st    r11,-[sp]
        mov   r11,#0x0102
        dec   r7
        jne   1b
        cmp   r11,#0x0102
        jne   bad7
        mov   r0,[sp]
        cmp   r0,#0x0304
        jne   bad7
        mov   sp,r8
        clr   r0
        ret
bad7:   mov   r1,r11
        mov   r2,[sp]
        mov   sp,r8
        mov   r0,#7
        ret

; ---- 8: second stack (rp = r14) with st rX,-[r14] / mov rX,[r14]+ and [r14+2] accesses
t_rpush:
        mov   r13,r14
        mov   r14,#0xBC00
        mov   r4,#0x7001
        mov   r5,#60
1:      st    r4,-[r14]
        st    r5,-[r14]
        mov   r0,[r14]
        cmp   r0,r5
        jne   bad8
        mov   r0,[r14+2]
        cmp   r0,r4
        jne   bad8
        add   r4,#0x0201
        dec   r5
        jne   1b
        mov   r14,r13
        clr   r0
        ret
bad8:   mov   r1,r5
        mov   r2,r4
        mov   r14,r13
        ret


; ---- scans of the whole boot RAM with 6 patterns; the first mismatches are printed (address, got, expected)
t_scan:
        pushm #0x0400
        clr   r10
nextpat:
        mov   r6,#msg_pat
        call  puts
        mov   r0,r10
        call  putdec
        mov   r6,#msg_colon
        call  puts
        mov   r11,#0x8000
        mov   r4,#0xC000
        call  scan
        mov   r6,#msg_crlf
        call  puts
        inc   r10
        cmp   r10,#6
        jne   nextpat
        popm  #0x0400
        clr   r0
        ret

; scan(r11 = start, r4 = end): fill with the pattern r10, then verify twice; each verify prints up to 3 mismatches (address, got, expected) and the count
scan:   mov   r3,r11
1:      call  pat
        st    r0,[r3]+
        cmp   r3,r4
        jne   1b
        call  verify
        mov   r0,#47
        call  putc
        call  verify
        ret
verify: mov   r3,r11
        clr   r5
2:      call  pat
        mov   r1,[r3]
        cmp   r1,r0
        jeq   4f
        inc   r5
        cmp   r5,#4
        jhs   4f
        mov   r2,r0
        mov   r0,r3
        call  puthex
        mov   r0,r1
        call  puthex
        mov   r0,r2
        call  puthex
        mov   r0,#124
        call  putc
4:      add   r3,#2
        cmp   r3,r4
        jne   2b
        mov   r0,#110
        call  putc
        mov   r0,r5
        call  puthex
        ret

pat:    tst   r10,r10
        jne   1f
        mov   r0,r3
        ret
1:      cmp   r10,#1
        jne   2f
        mov   r0,r3
        not   r0
        ret
2:      cmp   r10,#2
        jne   3f
        mov   r0,#0x5555
        ret
3:      cmp   r10,#3
        jne   4f
        mov   r0,#0xAAAA
        ret
4:      cmp   r10,#4
        jne   5f
        clr   r0
        ret
5:      mov   r0,#0xFFFF
        ret
msg_pat: .asciz "pattern "
msg_n:   .asciz " n="
msg_okn: .asciz "ok"


; ---- cells: write 0000 FFFF 5555 AAAA to some words and read them back at once (print the four values)
t_cells:
        mov   r13,#celllist
1:      mov   r3,[r13]+
        tst   r3,r3
        jeq   9f
        mov   r0,r3
        call  puthex
        mov   r5,#patlist
2:      mov   r4,[r5]+
        cmp   r5,#patend
        jhi   3f
        st    r4,[r3]
        mov   r0,[r3]
        call  puthex
        bra   2b
3:      mov   r6,#msg_crlf
        call  puts
        bra   1b
9:      clr   r0
        ret
        .align 2
celllist: .word 0xBE50, 0xBE52, 0xBE54, 0xBBF2, 0xBBF4, 0xBBF6, 0x9000, 0
patlist:  .word 0x0000, 0xFFFF, 0x5555, 0xAAAA
patend:


; ---- pp2: push 100 values with -[sp] (stack at BF00), then read them back TWICE with plain loads (no pops): is the stored word wrong?
t_pp2:
        mov   r8,sp
        mov   sp,#0xBF00
        mov   r4,#0x4321
        mov   r5,#100
1:      st    r4,-[sp]
        add   r4,#0x0107
        dec   r5
        jne   1b
        mov   r13,#2                    ; two passes
        clr   r11                       ; total mismatches
3:      mov   r3,sp
        mov   r5,#100
        mov   r6,#0xA8D6                ; the value at the lowest address is the last pushed
4:      mov   r0,[r3]+
        cmp   r0,r6
        jeq   5f
        inc   r11
        mov   r1,r0
        mov   r2,r6
        mov   r0,r3
        call  puthex
        mov   r0,r1
        call  puthex
        mov   r0,r2
        call  puthex
        mov   r0,#124
        call  putc
5:      sub   r6,#0x0107
        dec   r5
        jne   4b
        mov   r0,#47
        call  putc
        dec   r13
        jne   3b
        mov   sp,r8
        clr   r0                        ; (never FAIL: the line above is the result)
        ret

; ---- pp3: like pp2 but the stack lives at BE00 (to see whether the address matters)
t_pp3:
        mov   r8,sp
        mov   sp,#0xBA00
        mov   r4,#0x4321
        mov   r5,#100
1:      st    r4,-[sp]
        add   r4,#0x0107
        dec   r5
        jne   1b
        mov   r13,#2
        clr   r11
3:      mov   r3,sp
        mov   r5,#100
        mov   r6,#0xA8D6
4:      mov   r0,[r3]+
        cmp   r0,r6
        jeq   5f
        inc   r11
        mov   r1,r0
        mov   r2,r6
        mov   r0,r3
        call  puthex
        mov   r0,r1
        call  puthex
        mov   r0,r2
        call  puthex
        mov   r0,#124
        call  putc
5:      sub   r6,#0x0107
        dec   r5
        jne   4b
        mov   r0,#47
        call  putc
        dec   r13
        jne   3b
        mov   sp,r8
        clr   r0
        ret

; ---- output
puts:   ldb   r0,[r6]
        tst   r0,r0
        jeq   1f
        inc   r6
        call  putc
        bra   puts
1:      ret
putc:   cmp   r0,#10
        jne   2f
        mov   r7,#13
1:      mov   r12,[0xFC84]
        and   r12,#1
        jeq   1b
        stb   r7,[0xFC80]
2:      mov   r12,[0xFC84]
        and   r12,#1
        jeq   2b
        stb   r0,[0xFC80]
        ret
putdec: add   r0,#48
        bra   putc
puthex: pushm #0x00F0
        mov   r4,r0
        mov   r5,#4
1:      mov   r6,r4
        shr   r6,#12
        cmp   r6,#10
        jlo   2f
        add   r6,#7
2:      add   r6,#48
        mov   r0,r6
        call  putc
        shl   r4,#4
        dec   r5
        jne   1b
        mov   r0,#32
        call  putc
        popm  #0x00F0
        ret
msg_title: .asciz "\nBRAM test\n"
msg_colon: .asciz ": "
msg_ok:    .asciz "OK\n"
msg_fail:  .asciz "FAIL "
msg_crlf:  .asciz "\n"
msg_end:   .asciz "END\n"
