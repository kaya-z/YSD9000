\ ============================================================
\ YSD9000_poc  os/kernel/defs.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ ===========================================================================
\  YSD9000_poc microkernel (YMK): constants shared by kernel, HAL and the user ABI
\  (CONSTANT names with underscores are also visible to CODE/ASM: bodies as k_<name>)
\ ===========================================================================

\ ---- tasks -----------------------------------------------------------------
8   CONSTANT NTASKS
128 CONSTANT TCB_SIZE
\ TCB layout (byte offsets)
 0  CONSTANT TCB_STATE
 2  CONSTANT TCB_PRIO
 4  CONSTANT TCB_NEXT
 6  CONSTANT TCB_TID
 8  CONSTANT TCB_USP
10  CONSTANT TCB_SENDQ        \ head of the queue of tasks blocked sending to us
12  CONSTANT TCB_SENDQT       \ tail
14  CONSTANT TCB_WANT         \ recv: wanted sender (-1 = any)
16  CONSTANT TCB_PEER         \ send/call: destination
18  CONSTANT TCB_SLICE        \ remaining time slice (ticks)
20  CONSTANT TCB_WAKE         \ sleep: wake-up tick
22  CONSTANT TCB_FLAGS
24  CONSTANT TCB_IRQP         \ pending IRQ notifications (bit mask)
26  CONSTANT TCB_NAME
28  CONSTANT TCB_BRK          \ program break (top of heap)
30  CONSTANT TCB_EXIT
32  CONSTANT TCB_UMAP         \ 16 x 16-bit page map entries
64  CONSTANT TCB_CTX          \ saved context: r0..r14, pc, psw
94  CONSTANT TCB_PC           \ (= TCB_CTX + 30)
96  CONSTANT TCB_PSW          \ (= TCB_CTX + 32)

\ task states
0 CONSTANT S_FREE
1 CONSTANT S_READY
2 CONSTANT S_RUN
3 CONSTANT S_SEND         \ blocked in send (queued at the receiver)
4 CONSTANT S_RECV         \ blocked in receive
5 CONSTANT S_REPLY        \ blocked waiting for a reply
6 CONSTANT S_SLEEP
7 CONSTANT S_DEAD

\ task flags (privileges)
1 CONSTANT F_IO           \ may map the I/O page
2 CONSTANT F_SPAWN        \ may create tasks
4 CONSTANT F_IRQ          \ may attach to interrupts
8 CONSTANT F_EXEC         \ data pages are executable (resident compilers)

\ ---- system calls (TRAP #0; r0 = number, r1 = peer, r2..r5 = message) ---------
 0 CONSTANT SYS_SEND
 1 CONSTANT SYS_RECV
 2 CONSTANT SYS_CALL
 3 CONSTANT SYS_REPLY
 4 CONSTANT SYS_REPLYRECV
 5 CONSTANT SYS_YIELD
 6 CONSTANT SYS_EXIT
 7 CONSTANT SYS_SLEEP
 8 CONSTANT SYS_TICKS
 9 CONSTANT SYS_SPAWN
10 CONSTANT SYS_IRQ_ATTACH
11 CONSTANT SYS_IRQ_DONE
12 CONSTANT SYS_SBRK
13 CONSTANT SYS_SETSVC
14 CONSTANT SYS_GETSVC
15 CONSTANT SYS_GETTID
16 CONSTANT SYS_DEBUG
17 CONSTANT SYS_KILL
18 CONSTANT SYS_PS
19 CONSTANT SYS_PROGNAME
20 CONSTANT SYS_SHUTDOWN

\ errors
-1 CONSTANT E_NOTASK
-2 CONSTANT E_DEAD
-3 CONSTANT E_PERM
-4 CONSTANT E_NOMEM
-5 CONSTANT E_INVAL

-1 CONSTANT ANY
 0 CONSTANT HW_TID        \ pseudo sender of interrupt notifications

\ ---- exception / interrupt causes recorded by the entry stubs -----------------
 1 CONSTANT X_ILLEGAL
 2 CONSTANT X_PRIV
 3 CONSTANT X_ADDR
 4 CONSTANT X_PFAULT
 5 CONSTANT X_PROT
 6 CONSTANT X_DIV0
 7 CONSTANT X_BUS
 8 CONSTANT X_BRK
16 CONSTANT X_TRAP0
32 CONSTANT X_IRQ0
33 CONSTANT X_IRQ1

\ ---- memory ------------------------------------------------------------------
4096 CONSTANT PAGE_SIZE
$8000 CONSTANT PE_V
$4000 CONSTANT PE_W
$2000 CONSTANT PE_X
$C000 CONSTANT PE_RW         \ V|W
$A000 CONSTANT PE_RX         \ V|X
$80   CONSTANT NPAGES        \ 512 KB of main RAM = 128 page frames
$80   CONSTANT ROM_PAGE0     \ program ROM starts at physical 0x80000 (page 0x80)
$FF   CONSTANT IO_PPN        \ I/O page (YSD8001/8002/8004 registers)
$1000 CONSTANT UTEXT         \ default user text base
$F000 CONSTANT USTACK_TOP    \ top of the user stack (pages D,E)
 13   CONSTANT USTACK_PG
 3    CONSTANT SLICE_TICKS

\ ---- scheduling classes --------------------------------------------------------
0 CONSTANT P_SERVER
1 CONSTANT P_NORMAL
2 CONSTANT P_LOW
3 CONSTANT P_IDLE

\ ---- well known services (SYS_SETSVC / SYS_GETSVC) -------------------------------
0 CONSTANT SVC_CONSOLE
1 CONSTANT SVC_TIMER
