\ ============================================================
\ YSD9000_poc  os/kernel/pager.fs
\ Version : 0.1.0
\ Date    : 2026-10-04
\ History :
\   0.1.0  2026-10-04  Initial release.
\   0.1.0  2026-10-04  MEMINFO reports resident heap pages.
\ ============================================================
\ ===========================================================================
\  SORA pager support: the mechanisms behind the memory server (os/user/mm.c; docs/MM.md)
\    - a page fault of a task inside its lazy heap [TCB_HEAPLO, TCB_BRK) blocks the task (S_FAULT), queues a fault
\      record and notifies the pager (TAG_FAULT); the pager decides (quota, out of memory), then asks the kernel to
\      map a zeroed frame (SYS_MAPNEW) and to retry the instruction (SYS_RESUME) or to kill the task
\    - SYS_MEMINFO: frame statistics.   Policy (quotas, who gets memory) lives in the server, not here.
\ ===========================================================================
VARIABLE fq_n  VARIABLE fq_h             \ queued fault records / index of the oldest
160 BYTES fqbuf                           \ 16 records of 5 words {tid, serial, address, fcause, program tag}
: fq-slot ( i -- addr )  10 * fqbuf + ;
: fq-push ( tid serial addr cause tag -- )     \ a blocked task cannot fault again: at most 15 records
    fq_n @ 16 = if 2drop 2drop drop exit then
    fq_h @ fq_n @ + 15 and fq-slot >r
    r@ 8 + !  r@ 6 + !  r@ 4 + !  r@ 2+ !  r> !  1 fq_n +! ;

: pg-notify ( -- )                        \ wake the pager if it sleeps in receive, else leave a pending bit
    pg_tcb @ >r
    r@ state@ S_RECV = if
        r@ TCB_WANT + @ dup ANY = swap HW_TID = or if
            HW_TID r@ 0 reg!  TAG_FAULT r@ 2 reg!  0 r@ 3 reg!  0 r@ 4 reg!  0 r@ 5 reg!
            r> enq exit
        then
    then
    r@ TCB_IRQP + @ 4 or  r> TCB_IRQP + ! ;

: pageable-fault? ( -- f )                \ a not-present page inside the lazy heap of an ordinary task, and a pager exists
    pg_tcb @ 0= if false exit then
    k_cause @ X_PFAULT <> if false exit then
    me TCB_FLAGS + @ F_MEM and if false exit then
    hal-faddr@  dup me TCB_HEAPLO + @ u< if drop false exit then
    me TCB_BRK + @ u< ;
: forward-fault ( -- )
    S_FAULT me >state !
    me tid  me TCB_SERIAL + @  hal-faddr@  hal-fcause@  me TCB_NAME + @  fq-push
    pg-notify ;

VARIABLE ft-ser
: fault-task ( tid serial -- tcb | 0 )    \ the task blocked on a fault, if it is still the same incarnation
    ft-ser !  dup tid-ok? 0= if drop 0 exit then
    tcb dup state@ S_FAULT <> if drop 0 exit then
    dup TCB_SERIAL + @ ft-ser @ <> if drop 0 then ;

: sys-setpager ( -- )
    me TCB_FLAGS + @ F_MEM and 0= if E_PERM ret! exit then
    me pg_tcb !  fq_n @ if pg-notify then  0 ret! ;
: sys-nextfault ( -- )                    \ r0 = tid (0 = none), r2 = serial, r3 = address, r4 = fcause, r5 = program tag
    me pg_tcb @ <> if E_PERM ret! exit then
    fq_n @ 0= if 0 ret! exit then
    fq_h @ fq-slot >r
    r@ @ ret!  r@ 2+ @ me 2 reg!  r@ 4 + @ me 3 reg!  r@ 6 + @ me 4 reg!  r> 8 + @ me 5 reg!
    fq_h @ 1+ 15 and fq_h !  -1 fq_n +! ;

VARIABLE mn-t  VARIABLE mn-p
: sys-mapnew ( -- )                       \ r1 = tid, r2 = serial, r3 = virtual page (0..15) inside the task's heap
    me TCB_FLAGS + @ F_MEM and 0= if E_PERM ret! exit then
    me 1 reg@  me 2 reg@  fault-task ?dup 0= if E_NOTASK ret! exit then  mn-t !
    me 3 reg@ mn-p !
    mn-p @ 12 lshift                      ( addr )
    dup mn-t @ TCB_HEAPLO + @ u<  over mn-t @ TCB_BRK + @ u< 0=  or  mn-p @ 15 u>  or
    if drop E_INVAL ret! exit then  drop
    mn-t @ mn-p @ 12 lshift uentry PE_V and if E_INVAL ret! exit then
    alloc-page ?dup 0= if E_NOMEM ret! exit then
    mn-t @ data-pe or  mn-p @ mn-t @ umap-entry!
    0 ret! ;
: sys-resume ( -- )                       \ r1 = tid, r2 = serial, r3 = 0: retry the instruction; else kill with that code
    me TCB_FLAGS + @ F_MEM and 0= if E_PERM ret! exit then
    me 1 reg@  me 2 reg@  fault-task ?dup 0= if E_NOTASK ret! exit then
    me 3 reg@ ?dup if  kill-task  else  enq  then
    0 ret! ;

\ the kernel touches the memory of a task in SYS_GETDATA/PUTDATA: give untouched pages of its lazy heap their frame now
VARIABLE pf-t
: prefault ( tcb uaddr len -- )
    >r swap pf-t ! r>                     ( uaddr len )
    dup 0= if 2drop exit then
    over + 1-  2dup u> if 2drop exit then                   ( uaddr last )
    12 rshift 1+  swap 12 rshift                            ( lastpage+1 firstpage )
    ?do
        pf-t @ i 12 lshift uentry PE_V and 0= if
            i 12 lshift pf-t @ TCB_HEAPLO + @ u< 0=   i 12 lshift pf-t @ TCB_BRK + @ u<  and if
                alloc-page ?dup if  pf-t @ data-pe or  i pf-t @ umap-entry!  then
            then
        then
    loop ;

: count-used ( v -- n )                   \ frames whose pool state is v (1 = handed out, 2 = reserved)
    0 swap NPAGES 0 do  i pg_used + c@ over = if swap 1+ swap then  loop drop ;
: task-frames ( tcb -- n )                \ frames of the pool that the task's page map holds
    0 swap 16 0 do
        dup TCB_UMAP + i 2* + @ dup PE_V and if
            $FF and dup NPAGES u< if pg_used + c@ 1 = if swap 1+ swap then else drop then
        else drop then
    loop drop ;
: heap-resident ( tcb -- n )             \ pages of the heap [HEAPLO, BRK) that hold a frame (lazy heaps have holes)
    0 swap
    dup TCB_BRK + @ $FFF + 12 rshift  over TCB_HEAPLO + @ 12 rshift     ( n tcb hi lo )
    2dup > if
        do  dup TCB_UMAP + i 2* + @ PE_V and if swap 1+ swap then  loop
    else 2drop then
    drop ;
: sys-meminfo ( -- )                      \ r1 = 0: r0 = free frames, r2 = total, r3 = reserved/shared;  r1 = tid: r0 = frames held, r2 = resident heap pages, r3 = serial
    me 1 reg@ ?dup 0= if
        free_pages @ ret!  NPAGES me 2 reg!  2 count-used 3 count-used + me 3 reg!  exit
    then
    dup tid-ok? 0= if drop E_NOTASK ret! exit then
    tcb dup alive? 0= if drop E_DEAD ret! exit then
    dup task-frames ret!
    dup heap-resident me 2 reg!
    TCB_SERIAL + @ me 3 reg! ;

\ ===========================================================================
\  Shared memory mechanisms (the segments, names and attach policy are in the memory server)
\    pool state 3 = a frame that belongs to nobody: it is never freed when a task exits (release-as frees state 1 only)
\ ===========================================================================
: sys-framealloc ( -- )
    me TCB_FLAGS + @ F_MEM and 0= if E_PERM ret! exit then
    alloc-page ?dup 0= if E_NOMEM ret! exit then
    3 over pg_used + c!  ret! ;

VARIABLE tm-p  VARIABLE tm-f
: task-maps? ( ppn tcb -- f )             \ does this task's page map hold the frame?
    swap tm-p !  0 tm-f !
    16 0 do
        dup TCB_UMAP + i 2* + @ dup PE_V and if  $FF and tm-p @ = if 1 tm-f ! then  else drop then
    loop drop tm-f @ ;
: frame-mapped? ( ppn -- f )              \ in any live task
    NTASKS 1 do
        i tcb alive? if  dup i tcb task-maps? if drop true unloop exit then  then
    loop drop false ;
: sys-framefree ( -- )                    \ r1 = ppn
    me TCB_FLAGS + @ F_MEM and 0= if E_PERM ret! exit then
    me 1 reg@ dup NPAGES u< 0= if drop E_INVAL ret! exit then
    dup pg_used + c@ 3 <> if drop E_INVAL ret! exit then
    dup frame-mapped? if drop E_PERM ret! exit then                \ a task would keep a window onto a reused frame
    0 over pg_used + c!  1 free_pages +!  drop  0 ret! ;

: run-free? ( tcb page n -- f )           \ none of the pages page..page+n-1 is mapped
    0 ?do  2dup i + 12 lshift uentry PE_V and if 2drop unloop false exit then  loop  2drop true ;
VARIABLE fv-t  VARIABLE fv-n
: sys-findva ( -- )                       \ r1 = tid, r2 = pages: the highest free run between the heap end and the break limit
    me TCB_FLAGS + @ F_MEM and 0= if E_PERM ret! exit then
    me 1 reg@ dup tid-ok? 0= if drop E_NOTASK ret! exit then
    tcb dup alive? 0= if drop E_DEAD ret! exit then  fv-t !
    me 2 reg@ dup fv-n !  dup 0= swap 16 u> or if E_INVAL ret! exit then
    fv-t @ TCB_BRK + @ $FFF + 12 rshift                                  ( low page )
    fv-t @ TCB_BRKLIM + @ 12 rshift                                      ( low limitpage )
    dup fv-n @ u< if 2drop E_NOMEM ret! exit then
    fv-n @ -                                                             ( low top )
    begin
        2dup swap u< if 2drop E_NOMEM ret! exit then                    \ top < low: nothing fits
        dup fv-t @ swap fv-n @ run-free? if nip ret! exit then
        1-
    again ;

: sys-mapframe ( -- )                     \ r1 = tid, r2 = virtual page, r3 = ppn (0 = unmap), r4 = 1 writable
    me TCB_FLAGS + @ F_MEM and 0= if E_PERM ret! exit then
    me 1 reg@ dup tid-ok? 0= if drop E_NOTASK ret! exit then
    tcb dup alive? 0= if drop E_DEAD ret! exit then  mn-t !
    me 2 reg@ dup 16 u< 0= if drop E_INVAL ret! exit then  mn-p !
    me 3 reg@ ?dup 0= if                                                \ unmap: only a shared frame
        mn-t @ mn-p @ 12 lshift uentry  dup PE_V and 0= if drop E_INVAL ret! exit then
        $FF and dup NPAGES u< 0= if drop E_PERM ret! exit then
        pg_used + c@ 3 <> if E_PERM ret! exit then
        0 mn-p @ mn-t @ umap-entry!
        mn-t @ me = if me hal-load-umap then
        0 ret! exit
    then
    dup NPAGES u< 0= if drop E_INVAL ret! exit then                     ( ppn )
    dup pg_used + c@ 3 <> if drop E_PERM ret! exit then
    mn-t @ mn-p @ 12 lshift uentry PE_V and if drop E_INVAL ret! exit then
    mn-p @ 12 lshift  mn-t @ TCB_BRK + @ $FFF + -4096 and u< if drop E_INVAL ret! exit then    \ not into the heap
    mn-p @ 13 u< 0= if drop E_INVAL ret! exit then                                              \ below the stack pages (D, E)
    me 4 reg@ if PE_RW else PE_V then  or                               ( entry: never executable )
    mn-p @ mn-t @ umap-entry!
    mn-t @ TCB_BRKLIM + dup @ mn-p @ 12 lshift umin swap !              \ the break can no longer grow into it
    mn-t @ me = if me hal-load-umap then
    0 ret! ;
