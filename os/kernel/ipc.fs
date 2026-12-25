\ ============================================================
\ YSD9000_poc  os/kernel/ipc.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-04  TAG_FAULT notification (take-irq bit 2).
\   0.1.0  2026-10-04  TAG_EXIT notification (take-irq bit 1).
\   0.1.0  2026-10-03  irq-dev no longer masks the line.
\   0.1.0  2026-10-25  The message calls and irq-dev in assembler.
\   0.1.0  2026-12-25  The entries of the calls have Forth names (sys-send ...) for the table in kernel.fs.
\ ============================================================
\ ===========================================================================
\  SORA IPC: synchronous rendezvous messages (tag + 3 words in r2..r5), call/reply, IRQ notification
\    r0 = syscall number / (on return) status or sender,  r1 = peer
\ ===========================================================================
$F000 CONSTANT TAG_IRQ                   \ notification tag: TAG_IRQ + irq number
$F200 CONSTANT TAG_FAULT                 \ notification to the pager: page faults are waiting (see SYS_NEXTFAULT)
$F100 CONSTANT TAG_EXIT                  \ notification to the process server: a task exited (see SYS_REAP)

\ The message calls are in assembler.  Conventions inside this block: r1 = the calling task (cur_tcb); r0, r2..r9 are free;
\ y_enq (task.fs) takes r5.  Every entry ends with NEXT (it is called from the CODE word `syscall`).
EXTERN sys-send  EXTERN sys-recv  EXTERN sys-call  EXTERN sys-reply  EXTERN sys-replyrecv  EXTERN sys-yield
ASM:
        .text
        .macro  copymsg from, to        ; the message: r2..r5 of the task `from` to the task `to`
        mov   r0,[\from+k_tcb_ctx+4]
        st    r0,[\to+k_tcb_ctx+4]
        mov   r0,[\from+k_tcb_ctx+6]
        st    r0,[\to+k_tcb_ctx+6]
        mov   r0,[\from+k_tcb_ctx+8]
        st    r0,[\to+k_tcb_ctx+8]
        mov   r0,[\from+k_tcb_ctx+10]
        st    r0,[\to+k_tcb_ctx+10]
        .endm
        .macro  peer_check              ; r2 = the peer tid from r1; r3 := its TCB; E_NOTASK / E_DEAD returned to the caller of the system call
        mov   r2,[r1+k_tcb_ctx+2]
        mov   r0,r2
        dec   r0
        cmp   r0,#k_ntasks-1
        jhs   y_enotask
        mov   r3,r2
        shl   r3,#7
        add   r3,#v_tcbs
        .endm
        .macro  alive_check
        mov   r0,[r3+k_tcb_state]
        tst   r0,r0
        jeq   y_edead
        cmp   r0,#k_s_dead
        jeq   y_edead
        .endm
        .macro  mytid                   ; r4 := the tid of r1
        mov   r4,r1
        sub   r4,#v_tcbs
        shr   r4,#7
        .endm
        .align 2
y_enotask:
        mov   r0,#-1
        st    r0,[r1+k_tcb_ctx]
        next
y_edead:mov   r0,#-2
        st    r0,[r1+k_tcb_ctx]
        next

; the receiver r3 (tid r2) waits for us (tid r4)?  Z flag clear = yes.   clobbers r0
y_rready:
        mov   r0,[r3+k_tcb_state]
        cmp   r0,#k_s_recv
        jne   1f
        mov   r0,[r3+k_tcb_want]
        cmp   r0,#-1
        jeq   2f
        cmp   r0,r4
        jeq   2f
1:      clr   r0
        tst   r0,r0                     ; Z = 1: not ready
        ret
2:      mov   r0,#1
        tst   r0,r0                     ; Z = 0
        ret

; the caller r1 (tid r4) blocks in send / call to r3 (tid r2): into the queue of the senders
y_blocksend:
        st    r2,[r1+k_tcb_peer]
        mov   r0,#k_s_send
        st    r0,[r1+k_tcb_state]
        clr   r0
        st    r0,[r1+k_tcb_next]
        mov   r0,[r3+k_tcb_sendqt]
        tst   r0,r0
        jeq   1f
        st    r1,[r0+k_tcb_next]
        bra   2f
1:      st    r1,[r3+k_tcb_sendq]
2:      st    r1,[r3+k_tcb_sendqt]
        ret

{sys-send}:  peer_check
        alive_check
        mytid
        call  y_rready
        jeq   y_sblock
        copymsg r1, r3
        st    r4,[r3+k_tcb_ctx]         ; the receiver gets our tid in r0
        mov   r5,r3
        call  y_enq
        clr   r0
        st    r0,[r1+k_tcb_ctx]
        next
y_sblock:
        call  y_blocksend
        next

{sys-call}:  peer_check
        alive_check
        mytid
        call  y_rready
        jeq   y_sblock
        copymsg r1, r3
        st    r4,[r3+k_tcb_ctx]
        mov   r5,r3
        call  y_enq
        mov   r0,#k_s_reply
        st    r0,[r1+k_tcb_state]
        st    r2,[r1+k_tcb_peer]
        next

; reply to the task in r1.r1: r1 = the caller; leaves the result in its r0
y_replyc:
        peer_check
        mov   r0,[r3+k_tcb_state]
        cmp   r0,#k_s_reply
        jne   1f
        mytid
        mov   r0,[r3+k_tcb_peer]
        cmp   r0,r4
        jeq   2f
1:      mov   r0,#-3
        st    r0,[r1+k_tcb_ctx]
        ret
2:      copymsg r1, r3
        clr   r0
        st    r0,[r3+k_tcb_ctx]
        mov   r5,r3
        call  y_enq
        clr   r0
        st    r0,[r1+k_tcb_ctx]
        ret
{sys-reply}: call  y_replyc
        next
{sys-replyrecv}: 
        mov   r0,[r1+k_tcb_ctx+2]
        cmp   r0,#-1
        jeq   1f
        call  y_replyc
1:      mov   r2,#-1                    ; receive from anybody
        bra   y_recv1
{sys-recv}:  mov   r2,[r1+k_tcb_ctx+2]       ; the wanted sender
y_recv1:                                ; r1 = us, r2 = the wanted tid / -1 (any) / 0 (interrupts only)
        cmp   r2,#-1
        jeq   1f
        tst   r2,r2                     ; HW_TID
        jne   3f
1:      mov   r3,[r1+k_tcb_irqp]        ; a notification is pending?
        tst   r3,r3
        jeq   3f
        mov   r0,r3
        and   r0,#2
        jeq   4f
        sub   r3,#2                     ; bit 1: a process exited
        mov   r4,#k_tag_exit
        bra   5f
4:      mov   r0,r3
        and   r0,#4
        jeq   6f
        sub   r3,#4                     ; bit 2: page faults for the pager
        mov   r4,#k_tag_fault
        bra   5f
6:      clr   r3                        ; bit 0: the interrupt
        mov   r4,#k_tag_irq+1
5:      st    r3,[r1+k_tcb_irqp]
        clr   r0
        st    r0,[r1+k_tcb_ctx]         ; from HW_TID
        st    r4,[r1+k_tcb_ctx+4]
        st    r0,[r1+k_tcb_ctx+6]
        st    r0,[r1+k_tcb_ctx+8]
        st    r0,[r1+k_tcb_ctx+10]
        next
3:      mov   r3,[r1+k_tcb_sendq]       ; the first sender in our queue that matches
        clr   r4                        ; the one before
y_r7:   tst   r3,r3
        jeq   9f
        cmp   r2,#-1
        jeq   8f
        mov   r0,r3
        sub   r0,#v_tcbs
        shr   r0,#7
        cmp   r0,r2
        jne   y_r10
8:      mov   r0,[r3+k_tcb_next]        ; found: out of the queue
        tst   r4,r4
        jeq   y_r11
        st    r0,[r4+k_tcb_next]
        bra   y_r12
y_r11:     st    r0,[r1+k_tcb_sendq]
y_r12:     mov   r0,[r1+k_tcb_sendqt]
        cmp   r0,r3
        jne   y_r13
        st    r4,[r1+k_tcb_sendqt]
y_r13:     copymsg r3, r1                  ; its message, and its tid in our r0
        mov   r0,r3
        sub   r0,#v_tcbs
        shr   r0,#7
        st    r0,[r1+k_tcb_ctx]
        mov   r0,[r3+k_tcb_ctx]         ; it was a send or a call?
        cmp   r0,#k_sys_call
        jne   y_r14
        mov   r0,#k_s_reply             ; a call: it waits for our reply
        st    r0,[r3+k_tcb_state]
        next
y_r14:     clr   r0                        ; a send: done
        st    r0,[r3+k_tcb_ctx]
        mov   r5,r3
        call  y_enq
        next
y_r10:     mov   r4,r3
        mov   r3,[r3+k_tcb_next]
        bra   y_r7
9:      st    r2,[r1+k_tcb_want]        ; nothing: block in receive
        mov   r0,#k_s_recv
        st    r0,[r1+k_tcb_state]
        next

{sys-yield}: clr   r0                        ; SYS_YIELD: r0 = 0, to the end of the queue
        st    r0,[r1+k_tcb_ctx]
        mov   r5,r1
        call  y_enq
        next
;ASM

\ ---- interrupt notification --------------------------------------------------------
CODE irq-dev  ( -- )                    \ IRQ1 (YSD8004): forward to the attached driver task
        mov   r5,[v_irq1_owner]
        tst   r5,r5
        jeq   9f
        mov   r0,[r5+k_tcb_state]
        cmp   r0,#k_s_recv
        jne   8f
        mov   r0,[r5+k_tcb_want]
        cmp   r0,#-1
        jeq   7f
        tst   r0,r0                     ; HW_TID
        jne   8f
7:      clr   r0                        ; the driver waits: the message now
        st    r0,[r5+k_tcb_ctx]
        mov   r0,#k_tag_irq+1
        st    r0,[r5+k_tcb_ctx+4]
        clr   r0
        st    r0,[r5+k_tcb_ctx+6]
        st    r0,[r5+k_tcb_ctx+8]
        st    r0,[r5+k_tcb_ctx+10]
        call  y_enq
9:      next
8:      mov   r0,#1                     ; else a pending bit
        st    r0,[r5+k_tcb_irqp]
        next
END-CODE
