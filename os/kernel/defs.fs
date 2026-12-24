\ ============================================================
\ YSD9000_poc  os/kernel/defs.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-04  SYS_ROMREAD.
\   0.1.0  2026-10-04  TCB_BRKLIM, SYS_FRAMEALLOC..MAPFRAME.
\   0.1.0  2026-10-04  Pager constants (F_MEM, S_FAULT, TCB_HEAPLO/SERIAL, SYS_SETPAGER..MEMINFO, SVC_MM).
\   0.1.0  2026-10-04  SYS_SETPM/SYS_REAP, SVC_PM.
\   0.1.0  2026-10-03  NTASKS 16, SYS_EXEC/PUTDATA/GETDATA, SVC_BLOCK/SVC_FS.
\   0.1.0  2026-10-03  Boot parameter variables replace ROM_PAGE0.
\ ============================================================
\ ===========================================================================
\  YSD9000_poc microkernel (SORA): constants shared by kernel, HAL and the user ABI
\  (CONSTANT names with underscores are also visible to CODE/ASM: bodies as k_<name>)
\ ===========================================================================

\ ---- tasks -----------------------------------------------------------------
16  CONSTANT NTASKS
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

98  CONSTANT TCB_HEAPLO        \ start of the heap (the initial break); faults in [HEAPLO, BRK) go to the pager
100 CONSTANT TCB_SERIAL        \ unique number of this incarnation of the slot (tids are reused)
102 CONSTANT TCB_BRKLIM        \ the break may not pass this address (D000, C000 for the IRQ owner; lowered by shared mappings)

\ task states
0 CONSTANT S_FREE
1 CONSTANT S_READY
2 CONSTANT S_RUN
3 CONSTANT S_SEND         \ blocked in send (queued at the receiver)
4 CONSTANT S_RECV         \ blocked in receive
5 CONSTANT S_REPLY        \ blocked waiting for a reply
6 CONSTANT S_SLEEP
7 CONSTANT S_DEAD
8 CONSTANT S_FAULT        \ blocked on a page fault that the pager (memory server) is handling

\ task flags (privileges)
1 CONSTANT F_IO           \ may map the I/O page
2 CONSTANT F_SPAWN        \ may create tasks
4 CONSTANT F_IRQ          \ may attach to interrupts
8 CONSTANT F_EXEC         \ data pages are executable (resident compilers)
16 CONSTANT F_MEM         \ the memory manager: may serve page faults and allocate frames for other tasks; its own heap is never lazy
64 CONSTANT F_GPU         \ may map the GPU window (the YSD8008 registers at logical FD40-FD7F: the same page as the NPU window, so a program with F_GPU or F_NPU sees both; it can read all the RAM through the GPU (BLIT, LIST): only for trusted programs)
32 CONSTANT F_NPU         \ may map the NPU window (the YSD8007 registers at logical FD00-FD37; the rest of the I/O page stays out of reach)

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
21 CONSTANT SYS_EXEC          \ create a task from a YXE image held in the caller's memory
22 CONSTANT SYS_PUTDATA       \ copy into / out of the memory of a task that is blocked in a CALL to us
23 CONSTANT SYS_GETDATA
24 CONSTANT SYS_SETPM          \ register the caller as the process server: it gets exit notifications
25 CONSTANT SYS_REAP
26 CONSTANT SYS_SETPAGER       \ register the caller (F_MEM) as the pager: it receives the page faults of the lazy heaps
27 CONSTANT SYS_NEXTFAULT      \ pager: fetch the next fault record (tid, serial, address, cause, program tag)
28 CONSTANT SYS_MAPNEW         \ pager: give the faulting task a zeroed frame for a heap page
29 CONSTANT SYS_RESUME         \ pager: retry the faulted instruction (code 0) or kill the task with that code
30 CONSTANT SYS_MEMINFO        \ frame statistics (system or one task)
31 CONSTANT SYS_FRAMEALLOC     \ memory manager: a zeroed frame that belongs to nobody (shared memory)
32 CONSTANT SYS_FRAMEFREE      \ memory manager: give such a frame back (refused while any task still maps it)
33 CONSTANT SYS_FINDVA         \ memory manager: a free run of pages in a task's address space, above its heap
34 CONSTANT SYS_MAPFRAME       \ memory manager: map / unmap such a frame in a task's address space
35 CONSTANT SYS_ROMREAD        \ read bytes of the program archive (ROM/RAM image) into the caller's memory: the file system server parses it          \ process server: fetch the next exit record (tid, exit code, program tag)
36 CONSTANT NSYSCALLS          \ the numbers 0..35 (the table is in kernel.fs)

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
$B0   CONSTANT NPAGES        \ 704 KB of main RAM = 176 page frames
\ boot parameters handed over by the boot loader (os/hal/sdboot.s) in r0..r4 -> stored by boot.s
VARIABLE boot_mode           \ 0 = ROMFS mode (kernel in the boot ROM, programs in the program ROM), 1 = DOS mode (loaded from SD)
VARIABLE kbase_ppn           \ first physical frame of the kernel image (ROMFS mode: $F0 = boot ROM)
VARIABLE kframes             \ number of kernel image frames mapped at logical 0
VARIABLE prog_ppn            \ first frame of the program archive (ROMFS directory page)  ROMFS mode: $B0, DOS mode: from the SD header
VARIABLE prog_frames         \ number of frames of the program archive
VARIABLE rx_ppn              \ frame of the UART receive ring (kernel logical C000, also mapped into the console server)
$FF   CONSTANT IO_PPN        \ I/O page (YSD8001/8002/8004 registers)
$FE   CONSTANT NPU_PPN       \ the NPU window: the YSD8007 registers at FED00-FED37 (an alias of FFD00-FFD37)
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
2 CONSTANT SVC_BLOCK
3 CONSTANT SVC_FS
4 CONSTANT SVC_PM
5 CONSTANT SVC_MM
