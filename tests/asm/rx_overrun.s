; ============================================================
; YSD9000_poc  tests/asm/rx_overrun.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
; YSD8001 receive overrun: the program reads RX only long after the characters arrived (input "AB", one frame per
; 4167 clocks).  RTL rule (rx_accept = rx_valid & ~RX_READY): 'B' arrives while RX_READY is still set and is dropped,
; so the output is "A".  With the simulator option -F (testbench waits for RX_READY=0) the output is "AB".
        .text
        .global _main
_main:
        mov   r5,#2
again:  mov   r2,#0               ; delay of ~250k clocks, far longer than one frame
        mov   r3,#0
dl:     add   r2,#1
        jne   dl
        add   r3,#1
        cmp   r3,#4
        jne   dl
        ldb   r0,[0xFC84]
        and   r0,#2
        jeq   none
        ldb   r0,[0xFC82]         ; read RX
        stb   r0,[0xFF02]
        mov   r1,#2
        stb   r1,[0xFC84]         ; W2C RX_READY
none:   sub   r5,#1
        jne   again
        mov   r0,#10
        stb   r0,[0xFF02]
        clr   r0
        ret
