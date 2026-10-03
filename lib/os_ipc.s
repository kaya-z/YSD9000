; ============================================================
; YSD9000_poc  lib/os_ipc.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
; int _ipc(int nr, int peer, ysd_msg_t *m)
;   r0 = nr, r1 = peer, r2..r5 = m->{tag,w1,w2,w3}; TRAP #0; results r0 (status) and r2..r5 back into *m
        .text
        .global __ipc
__ipc:
        mov   r0,[sp+2]
        mov   r1,[sp+4]
        mov   r6,[sp+6]
        mov   r2,[r6]
        mov   r3,[r6+2]
        mov   r4,[r6+4]
        mov   r5,[r6+6]
        trap  #0
        st    r2,[r6]
        st    r3,[r6+2]
        st    r4,[r6+4]
        st    r5,[r6+6]
        ret
