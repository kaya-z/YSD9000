; ============================================================
; YSD9000_poc  tests/asm/isa_test.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
;   0.1.0  2026-10-03  Initialise test variables (RAM is undefined at power-on).
; ============================================================
; ISA self-test.  Prints "PASS" and exits 0, or "FAIL <n>" and exits n.
; r14 holds the current test number.

        .macro TEST n
        mov   r14, #\n
        .endm
        .macro EXPECT reg, val
        cmp   \reg, #\val
        jne   fail
        .endm
        .macro GETF                             ; capture flags right after the operation under test
        mfsr  r12, psw
        .endm
        .macro EXPECTF flags_mask, flags_val   ; compare captured flags
        and   r12, #\flags_mask
        cmp   r12, #\flags_val
        jne   fail
        .endm

PSW_C = 1
PSW_V = 2
PSW_Z = 4
PSW_N = 8

        .section .vectors, "x"
        .word _start            ; 0  RESET
        .word fail              ; 1  illegal
        .word fail              ; 2  priv
        .word fail              ; 3  addr
        .word h_pfault          ; 4  page fault
        .word h_prot            ; 5  protection
        .rept 10
        .word fail              ; 6..15
        .endr
        .word h_trap0           ; 16
        .word h_trap1           ; 17
        .rept 14
        .word fail              ; 18..31
        .endr
        .word h_irq0            ; 32
        .word h_irq1            ; 33
        .rept 30
        .word fail
        .endr

        .data
buf:    .space 32
counter: .word 0
irqcnt:  .word 0
rxbyte:  .word 0
faultcnt: .word 0
        .text
        .global _start
_start: mov   sp, #0xC000
        clr   r0                        ; RAM contents are undefined at power-on: initialise the test variables
        mov   [counter], r0
        mov   [irqcnt], r0
        mov   [rxbyte], r0
        mov   [faultcnt], r0

; ---- 1. ALU + flags
        TEST  1
        mov   r0, #0x7FFF
        add   r0, #1                    ; 0x8000, V=1 N=1
        GETF
        EXPECT r0, 0x8000
        EXPECTF PSW_V|PSW_N|PSW_Z|PSW_C, PSW_V|PSW_N
        mov   r0, #0xFFFF
        add   r0, #1                    ; 0, C=1 Z=1
        GETF
        EXPECT r0, 0
        EXPECTF PSW_V|PSW_N|PSW_Z|PSW_C, PSW_Z|PSW_C
        mov   r0, #5
        sub   r0, #5                    ; 0, C=1 (no borrow) Z=1
        GETF
        EXPECTF PSW_V|PSW_N|PSW_Z|PSW_C, PSW_Z|PSW_C
        mov   r0, #3
        sub   r0, #5                    ; -2, C=0 N=1
        GETF
        EXPECT r0, 0xFFFE
        EXPECTF PSW_V|PSW_N|PSW_Z|PSW_C, PSW_N
        mov   r0, #0x8000
        sub   r0, #1                    ; 0x7FFF overflow, C=1
        GETF
        EXPECTF PSW_V|PSW_N|PSW_Z|PSW_C, PSW_V|PSW_C
        ; multiword: 0x0001FFFF + 0x00000001 = 0x00020000
        mov   r0, #0xFFFF
        mov   r1, #1
        add   r0, #1
        adc   r1, #0
        EXPECT r0, 0
        EXPECT r1, 2
        ; 0x00020000 - 1 = 0x0001FFFF
        mov   r0, #0
        mov   r1, #2
        sub   r0, #1
        sbc   r1, #0
        EXPECT r0, 0xFFFF
        EXPECT r1, 1
        mov   r0, #0x0F0F
        and   r0, #0x00FF
        EXPECT r0, 0x000F
        or    r0, #0x1100
        EXPECT r0, 0x110F
        xor   r0, #0x0101
        EXPECT r0, 0x100E
        mov   r2, #7
        mov   r0, #20
        add   r0, r2
        EXPECT r0, 27
        mov   r3, #0x1234
        not   r3
        EXPECT r3, 0xEDCB
        neg   r3
        EXPECT r3, 0x1235
        inc   r3
        EXPECT r3, 0x1236
        dec   r3
        dec   r3
        EXPECT r3, 0x1234

; ---- 2. addressing modes
        TEST  2
        mov   r1, #buf
        mov   r0, #0x1122
        st    r0, [r1]
        mov   r0, #0x3344
        st    r0, [r1+2]
        mov   r2, [r1]
        EXPECT r2, 0x1122
        mov   r2, [r1+2]
        EXPECT r2, 0x3344
        mov   r2, [buf+2]
        EXPECT r2, 0x3344
        mov   r4, #buf
        mov   r2, [r4]+
        EXPECT r2, 0x1122
        mov   r2, [r4]+
        EXPECT r2, 0x3344
        sub   r4, #buf
        EXPECT r4, 4
        mov   r4, #buf+4
        mov   r2, -[r4]
        EXPECT r2, 0x3344
        mov   r2, -[r4]
        EXPECT r2, 0x1122
        mov   r4, #buf
        st    r0, [r4]+
        st    r0, [r4]+
        st    r0, -[r4]
        sub   r4, #buf
        EXPECT r4, 2
        ; bytes
        mov   r1, #buf
        mov   r0, #0x1280
        stb   r0, [r1]
        ldb   r2, [r1]
        EXPECT r2, 0x0080
        ldbs  r2, [r1]
        EXPECT r2, 0xFF80
        mov   r0, #0x7F
        stb   r0, [r1+1]
        ldb   r2, [r1+1]
        EXPECT r2, 0x007F
        mov   r2, [r1]                 ; little endian word = 0x7F80
        EXPECT r2, 0x7F80
        mov   r4, #buf
        ldb   r2, [r4]+
        ldb   r3, [r4]+
        EXPECT r2, 0x0080
        EXPECT r3, 0x007F
        sub   r4, #buf
        EXPECT r4, 2
        ; ALU with memory source
        mov   r0, #100
        mov   r1, #buf
        mov   r2, #23
        st    r2, [r1]
        add   r0, [r1]
        EXPECT r0, 123
        sub   r0, [buf]
        EXPECT r0, 100
        ; LEA
        mov   r1, #0x100
        lea   r0, [r1+0x23]
        EXPECT r0, 0x123
        ; push/pop
        mov   r0, #0xAAAA
        push  r0
        mov   r0, #0xBBBB
        push  r0
        pop   r1
        pop   r2
        EXPECT r1, 0xBBBB
        EXPECT r2, 0xAAAA
        EXPECT sp, 0xC000

; ---- 3. shifts / rotates
        TEST  3
        mov   r0, #0x8001
        shl   r0, #1
        GETF
        EXPECT r0, 2
        EXPECTF PSW_C, PSW_C
        mov   r0, #0x8001
        shr   r0, #1
        GETF
        EXPECT r0, 0x4000
        EXPECTF PSW_C, PSW_C
        mov   r0, #0x8000
        sar   r0, #3
        EXPECT r0, 0xF000
        mov   r1, #8
        mov   r0, #0x1234
        shl   r0, r1
        EXPECT r0, 0x3400
        mov   r1, #20
        mov   r0, #0xFFFF
        shl   r0, r1
        EXPECT r0, 0
        mov   r0, #0x1234
        swab  r0
        EXPECT r0, 0x3412
        ; TSTZ: Z = a byte of the register is zero; the register and N C V stay
        mov   r0, #0x1200
        sec
        clv
        tstz  r0
        GETF
        EXPECT r0, 0x1200
        EXPECTF (PSW_Z | PSW_C | PSW_V), (PSW_Z | PSW_C)
        mov   r0, #0x0034
        clc
        tstz  r0
        GETF
        EXPECTF PSW_Z, PSW_Z
        mov   r0, #0x1234
        sec
        tstz  r0
        GETF
        EXPECTF (PSW_Z | PSW_C), PSW_C
        mov   r0, #0
        tstz  r0
        GETF
        EXPECTF PSW_Z, PSW_Z
        mov   r0, #0x8001
        sec
        clv
        tstz  r0
        GETF
        EXPECTF (PSW_Z | PSW_C | PSW_V), PSW_C
        mov   r0, #0x1234
        swab  r0
        EXPECT r0, 0x3412
        mov   r0, #0x80
        sxt   r0
        EXPECT r0, 0xFF80
        mov   r0, #0xFF7F
        zxt   r0
        EXPECT r0, 0x7F
        mov   r0, #0x8001
        rol   r0
        EXPECT r0, 3
        ror   r0
        EXPECT r0, 0x8001
        sec
        mov   r0, #0
        rcl   r0
        EXPECT r0, 1
        sec
        rcr   r0
        GETF
        EXPECT r0, 0x8000
        EXPECTF PSW_C, PSW_C

; ---- 4. multiply / divide
        TEST  4
        mov   r0, #300
        mov   r1, #200
        mul   r0, r1
        EXPECT r0, 60000
        mov   r0, #300
        mov   r1, #200
        mulhu r0, r1                    ; 60000>>16 = 0
        EXPECT r0, 0
        mov   r0, #0x4000
        mov   r1, #0x0010
        mulhu r0, r1                    ; 0x40000>>16 = 4
        EXPECT r0, 4
        mov   r0, #0xFFFF               ; -1 * -1
        mov   r1, #0xFFFF
        mulh  r0, r1                    ; = 1 -> high 0
        EXPECT r0, 0
        mov   r0, #0xFFFF
        mov   r1, #2
        mulh  r0, r1                    ; -2 -> high 0xFFFF
        EXPECT r0, 0xFFFF
        mov   r0, #1000
        mov   r1, #7
        div   r0, r1
        EXPECT r0, 142
        mov   r0, #1000
        mod   r0, r1
        EXPECT r0, 6
        mov   r0, #0xFC18               ; -1000
        div   r0, r1
        EXPECT r0, 0xFF72               ; -142
        mov   r0, #0xFC18
        mod   r0, r1
        EXPECT r0, 0xFFFA               ; -6
        mov   r0, #60000
        mov   r1, #7
        divu  r0, r1
        EXPECT r0, 8571
        mov   r0, #60000
        modu  r0, r1
        EXPECT r0, 3
        mov   r0, #0x8000
        mov   r1, #0xFFFF
        div   r0, r1
        EXPECT r0, 0x8000

; ---- 5. conditions
        TEST  5
        mov   r0, #5
        cmp   r0, #5
        jeq   c1
        jmp   fail
c1:     jne   fail
        cmp   r0, #6
        jlt   c2
        jmp   fail
c2:     jge   fail
        jhs   fail
        jlo   c3
        jmp   fail
c3:     mov   r0, #0xFFFF               ; -1 / 65535
        cmp   r0, #1
        jlt   c4                        ; signed -1 < 1
        jmp   fail
c4:     jlo   fail                      ; unsigned 65535 > 1
        jhi   c5
        jmp   fail
c5:     cmp   r0, #0xFFFF
        jls   c6
        jmp   fail
c6:     jgt   fail
        jle   c7
        jmp   fail
c7:     mov   r0, #3
        cmp   r0, #4
        seteq r1
        setne r2
        setlt r3
        EXPECT r1, 0
        EXPECT r2, 1
        EXPECT r3, 1
        mov   r0, #2
        cmp   r0, #1
        bgt   c8
        jmp   fail
c8:     bra   c9
        jmp   fail
c9:

; ---- 6. call / return / pushm / popm
        TEST  6
        mov   r0, #10
        call  subr
        EXPECT r0, 20
        mov   r5, #subr
        mov   r0, #11
        call  r5
        EXPECT r0, 22
        mov   r0, #3
        callr subr
        EXPECT r0, 6
        mov   r4, #0x44
        mov   r5, #0x55
        mov   r6, #0x66
        pushm {r4-r6}
        EXPECT sp, 0xBFFA
        mov   r1, [sp]
        EXPECT r1, 0x44
        mov   r1, [sp+4]
        EXPECT r1, 0x66
        mov   r4, #0
        mov   r5, #0
        mov   r6, #0
        popm  {r4-r6}
        EXPECT r4, 0x44
        EXPECT r5, 0x55
        EXPECT r6, 0x66
        EXPECT sp, 0xC000
        ; computed jump through table (DTC style NEXT)
        mov   r13, #thread
        jmp   [r13]+
back1:  EXPECT r0, 77
        jmp   t7
subr:   add   r0, r0
        ret
word1:  mov   r0, #77
        jmp   [r13]+
thread: .word word1, back1

; ---- 7. xchg
t7:     TEST  7
        mov   r0, #1
        mov   r1, #2
        xchg  r0, r1
        EXPECT r0, 2
        EXPECT r1, 1
        mov   r2, #buf
        mov   r3, #0x99
        st    r3, [r2]
        mov   r0, #0x55
        xchg  r0, [r2]
        EXPECT r0, 0x99
        mov   r1, [r2]
        EXPECT r1, 0x55

; ---- 8. traps and RETI (kernel->kernel)
        TEST  8
        mov   r0, #0
        trap  #0
        trap  #0
        mov   r1, [counter]
        EXPECT r1, 2
        ; RETI must restore the *saved* flags, not merge them with the handler's flags
        mov   r0, #1
        cmp   r0, #1                    ; Z=1 C=1
        trap  #0                        ; handler does cmp/add that clear Z and C
        GETF
        EXPECTF PSW_Z|PSW_C|PSW_N|PSW_V, PSW_Z|PSW_C
        mov   r0, #1
        cmp   r0, #2                    ; Z=0 C=0 N=1
        trap  #0
        GETF
        EXPECTF PSW_Z|PSW_C|PSW_N|PSW_V, PSW_N

; ---- 9. MMU, user mode, faults
        TEST  9
        ; kernel map: pages 0..15 identity onto physical F0..FF
        mov   r1, #0
        mov   r2, #0x1F0
kmloop: mov   r3, r1
        or    r3, #16                   ; select kernel map
        mov   r4, r2
        add   r4, #0xE000               ; V|W|X ... (0xE000)
        sub   r4, #0x100                ; clear bit 8 of 0x1F0 +... keep PPN only
        mapw  r3, r4
        add   r1, #1
        add   r2, #1
        cmp   r1, #16
        jne   kmloop
        ; user map: p3 = code (ROM F3000, RX), p4 = data (RAM 20000, RW), p5 = stack (RAM 21000, RW)
        mov   r1, #3
        mov   r2, #0xA0F3               ; V|X, PPN=F3
        mapw  r1, r2
        mov   r1, #4
        mov   r2, #0xC020               ; V|W, PPN=20
        mapw  r1, r2
        mov   r1, #5
        mov   r2, #0xC021
        mapw  r1, r2
        mov   r1, #1
        mov   r1, #0
        mov   r0, #1
        mtsr  mmuctl, r0                ; MMU on
        ; check mapr
        mov   r1, #4
        mapr  r2, r1
        EXPECT r2, 0xC020
        ; build frame for user entry
        mov   r0, #0x5800
        mtsr  usp, r0
        mov   r0, #0x0110               ; PSW: U | IE
        push  r0
        mov   r0, #0x3000
        push  r0
        reti                            ; -> user mode at 0x3000

; ---- 10. back from user (TRAP #1)
h_trap1:
        ; expect faultcnt == 2
        mov   r1, [faultcnt]
        cmp   r1, #2
        jne   fail
        mov   r0, #0
        mtsr  mmuctl, r0
        TEST  10
        ; ldu / stu via user map
        mov   r0, #1
        mtsr  mmuctl, r0
        mov   r1, #0x4000
        ldu   r2, [r1]
        EXPECT r2, 42
        mov   r3, #0x1357
        stu   r3, [r1]
        ldu   r2, [r1]
        EXPECT r2, 0x1357
        mov   r0, #0
        mtsr  mmuctl, r0
        mov   sp, #0xC000
        jmp   t11

; ---- 11. timer interrupt (YSD8002 at reset: 100 Hz, 40000 clocks)
t11:    TEST  11
        mov   r0, #0
        mov   [irqcnt], r0
        ei
w11:    wait
        mov   r0, [irqcnt]
        cmp   r0, #3
        jlo   w11
        di

; ---- 12. UART RX interrupt through YSD8004 (input provided by the test runner)
        TEST  12
        mov   r0, #0
        stb   r0, [0xFCB4]              ; IRQ_MASK: enable all (bit2 TX stays masked below)
        mov   r0, #4
        stb   r0, [0xFCB4]              ; mask TX only
        mov   r0, #0
        mov   [rxbyte], r0
        ei
w12:    wait
        mov   r0, [rxbyte]
        tst   r0, r0
        jeq   w12
        di
        cmp   r0, #'Q'
        jne   fail

        mov   r1, #okmsg
        call  puts
        mov   r0, #0
        stb   r0, [0xFF00]
        halt

; ---- helpers
puts:   ldb   r0, [r1]+
        tst   r0, r0
        jeq   pd
pw:     mov   r2, [0xFC84]
        and   r2, #1
        jeq   pw
        stb   r0, [0xFC80]
        jmp   puts
pd:     ret

fail:   mov   r1, #failmsg
        call  puts
fw:     mov   r2, [0xFC84]
        and   r2, #1
        jeq   fw
        mov   r0, r14
        add   r0, #'0'
        stb   r0, [0xFC80]
        mov   r0, r14
        stb   r0, [0xFF00]
        halt

h_trap0: mov  r1, [counter]
        add   r1, #1                    ; clears Z and C (and N,V)
        mov   [counter], r1
        reti

h_irq0: push  r0
        mov   r0, #0x23                 ; ACK + re-arm (YSD8002 contract)
        stb   r0, [0xFC90]
        mov   r0, [irqcnt]
        inc   r0
        mov   [irqcnt], r0
        pop   r0
        reti

h_irq1: push  r0
        mov   r0, [0xFC84]              ; UART_STAT
        and   r0, #2                    ; RX_READY
        jeq   h1ack
        ldb   r0, [0xFC82]              ; read data
        mov   [rxbyte], r0
        mov   r0, #2
        stb   r0, [0xFC84]              ; W2C RX_READY
h1ack:  mov   r0, #0xFF
        stb   r0, [0xFCB2]              ; W2C IRQ_STAT
        pop   r0
        reti

h_pfault:                                ; user touched an unmapped page: skip to label
        mov   r1, [faultcnt]
        inc   r1
        mov   [faultcnt], r1
        mov   r1, #0x3000+(user_done-user_code)
        st    r1, [sp]
        reti

h_prot:  mov  r1, [faultcnt]
        inc   r1
        mov   [faultcnt], r1
        mov   r1, #0x3000+(user_afterprot-user_code)
        st    r1, [sp]
        reti

failmsg: .asciz "FAIL "
okmsg:   .asciz "PASS\n"

; ---- user program: linked here in ROM, executed at logical 0x3000 (page 3 maps ROM F3000)
        .section .user, "x"
user_code:
        mov   r1, #0x4000
        mov   r0, #42
        st    r0, [r1]                  ; data page write OK
        mov   r2, #0x3000
        st    r0, [r2]                  ; code page is read-only -> protection fault
        jmp   fail_user
user_afterprot:
        mov   r1, #0x6000               ; unmapped -> page fault
        mov   r0, [r1]
        jmp   fail_user
user_done:
        mov   r1, [sp]                  ; stack page works
        trap  #1
fail_user:
        halt                            ; privileged in user mode -> illegal... (vector 2 -> fail)
