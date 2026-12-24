\ ============================================================
\ YSD9000_poc  os/kernel/loader.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-04  sys-romread.
\   0.1.0  2026-10-04  brk-limit at spawn/exec.
\   0.1.0  2026-10-04  HEAPLO at spawn/exec; prefault in GETDATA/PUTDATA.
\   0.1.0  2026-10-03  SYS_EXEC, cross-address-space copy (SYS_GETDATA/PUTDATA).
\   0.1.0  2026-10-03  Program archive location from prog_ppn.
\   0.1.0  2026-12-25  SYS_GETDATA / SYS_PUTDATA in assembler (the usual case; the Forth words do the rest).
\ ============================================================
\ ===========================================================================
\  SORA program loader: ROM file system (physical 0xB0000) -> new task
\    dir page : +0 'RF' (0x4652)  +2 count  +4.. entries of 16 bytes {name[8], ppn, size, rsv[4]}
\    image    : header page (16-byte YXE header), text starting on the next page (executed in place),
\               then the initialised data bytes right after the (even-padded) text.
\    YXE hdr  : 'YX' entry t_vma t_size d_vma d_filesz d_memsz stack
\ ===========================================================================
VARIABLE ld-tcb
VARIABLE ld-id
VARIABLE ld-ppn                  \ ppn of the image header page
VARIABLE h-entry   VARIABLE h-tvma   VARIABLE h-tsize
VARIABLE h-dvma    VARIABLE h-dfile  VARIABLE h-dmem
VARIABLE h-stk                   \ header word 14: the stack size in bytes (1 page: 1000, 2 pages: 2000)
VARIABLE cp-src    VARIABLE cp-dst   VARIABLE cp-n      \ copy state: byte counts / pointers

: rom-count ( -- n )  prog_ppn @ win-a-ro 2+ @ ;
: rom-entry ( id -- addr )  4 lshift 4 + prog_ppn @ win-a-ro + ;         \ window A must stay mapped to the dir page

: find-program ( id -- ppn | 0 )
    dup rom-count u< 0= if drop 0 exit then
    rom-entry 8 + @ ;

: read-header ( ppn -- )
    dup ld-ppn !  win-a-ro
    dup 2+  @ h-entry !
    dup 4 + @ h-tvma !   dup 6 + @ h-tsize !
    dup 8 + @ h-dvma !   dup 10 + @ h-dfile !  dup 12 + @ h-dmem !  14 + @ h-stk ! ;

: stk-pages ( -- n )                       \ stack pages of the new task: 1 or 2 (header word 14, rounded up; 0 counts as 1)
    h-stk @ $FFF + 12 rshift  dup 0= if drop 1 then  dup 2 u> if drop 2 then ;
: ulimit ( -- a )                          \ the top of the code, data and bss: D000 with 2 stack pages, E000 with 1
    stk-pages 1 = if $E000 else $D000 then ;

: map-text ( -- )
    h-tsize @ $FFF + 12 rshift 0 ?do
        ld-ppn @ 1+ i + PE_RX or
        h-tvma @ 12 rshift i +  ld-tcb @ umap-entry!
    loop ;

: map-data ( -- )                         \ allocate zeroed frames for data+bss
    h-dmem @ 0= if exit then
    h-dvma @ $FFF and h-dmem @ + $FFF + 12 rshift 0 ?do
        alloc-page ?dup 0= if unloop exit then
        ld-tcb @ data-pe or  h-dvma @ 12 rshift i +  ld-tcb @ umap-entry!
    loop ;

\ copy `n` bytes of ROM image (starting at byte offset `off` from the header page) into the task's data pages
VARIABLE cp-off
: copy-data ( -- )
    h-dfile @ 0= if exit then
    h-tsize @ 1+ -2 and $1000 +  cp-off !         \ even-padded text + header page
    h-dvma @ cp-dst !
    h-dfile @ cp-n !
    begin cp-n @ while
        \ source: window A -> page (ld-ppn + off/4096), dest: window B -> frame mapped at cp-dst
        ld-ppn @ cp-off @ 12 rshift + win-a-ro  cp-off @ $FFF and +        ( srcaddr )
        ld-tcb @ TCB_UMAP + cp-dst @ 12 rshift 2* + @ $FF and win-b
        cp-dst @ $FFF and +                                                  ( src dst )
        \ chunk = min(n, 4096 - src_off, 4096 - dst_off)
        cp-n @
        cp-off @ $FFF and $1000 swap -  umin
        cp-dst @ $FFF and $1000 swap -  umin                                  ( src dst chunk )
        dup >r
        dup 1 and if cmove else 2/ wmove then
        r>  dup negate cp-n +!  dup cp-off +!  cp-dst +!
    repeat ;

: map-stack ( -- )
    USTACK_PG 2 + 15 stk-pages - do
        alloc-page ?dup 0= if unloop exit then  PE_RW or  i ld-tcb @ umap-entry!
    loop ;

: brk-limit ( -- )                                       \ where the heap of the new task must stop
    ld-tcb @ TCB_FLAGS + @ F_IRQ and if $C000 else ulimit then  ld-tcb @ TCB_BRKLIM + ! ;

: map-io ( -- )                                           \ I/O page for drivers, the RX ring page for the IRQ owner
    ld-tcb @ TCB_FLAGS + @ F_IO and if  PE_RW IO_PPN or $F ld-tcb @ umap-entry!  else
        ld-tcb @ TCB_FLAGS + @ F_NPU F_GPU or and if  PE_RW NPU_PPN or $F ld-tcb @ umap-entry!  then  then
    ld-tcb @ TCB_FLAGS + @ F_IRQ and if  PE_RW rx_ppn @ or $C ld-tcb @ umap-entry!  then ;

: spawn-task ( id flags prio -- tid | err )
    >r >r  dup ld-id !
    find-program ?dup 0= if r> r> 2drop E_INVAL exit then
    new-tcb ?dup 0= if drop r> r> 2drop E_NOMEM exit then
    ld-tcb !
    read-header
    ld-id @ ld-tcb @ TCB_NAME + !
    r> ld-tcb @ TCB_FLAGS + !
    r> ld-tcb @ >prio !
    map-text map-data copy-data map-stack
    h-dvma @ h-dmem @ + $FFF + -4096 and dup ld-tcb @ TCB_BRK + !  ld-tcb @ TCB_HEAPLO + !
    map-io  brk-limit
    h-entry @ USTACK_TOP ld-tcb @ init-frame
    ld-tcb @ enq
    ld-tcb @ tid ;

: sys-spawn ( -- )                        \ r1 = program id, r2 = flags, r3 = priority
    me TCB_FLAGS + @ F_SPAWN and 0= if E_PERM ret! exit then
    me 2 reg@  dup me TCB_FLAGS + @ and over <> if drop E_PERM ret! exit then   ( flags: must be a subset of ours )
    me 1 reg@ swap me 3 reg@ spawn-task ret! ;

\ ===========================================================================
\  Cross address space copy (SYS_GETDATA / SYS_PUTDATA, exec image) and SYS_EXEC
\ ===========================================================================
VARIABLE xc-s  VARIABLE xc-sa  VARIABLE xc-d  VARIABLE xc-da  VARIABLE xc-n  VARIABLE xc-c
VARIABLE ur-t  VARIABLE ur-need  VARIABLE ur-ok

: uentry ( tcb uaddr -- entry )  12 rshift 2* + TCB_UMAP + @ ;

: urange-ok? ( tcb uaddr len need -- f )         \ every page of [uaddr, uaddr+len) is mapped with the `need` bits
    ur-need !  >r  swap ur-t !  r>                ( uaddr len )
    dup 0= if 2drop true exit then
    over + 1-                                     ( uaddr last )
    2dup u> if 2drop false exit then              \ wrapped around 64 KB
    true ur-ok !
    12 rshift 1+  swap 12 rshift                  ( lastpage+1 firstpage )
    ?do  ur-t @ i 12 lshift uentry  ur-need @ and  ur-need @ <>  if false ur-ok ! then  loop
    ur-ok @ ;

: xmove ( src dst n -- )                          \ word copy when everything is even, else bytes
    xc-c !
    2dup or 1 and 0=  xc-c @ 1 and 0= and  xc-c @ swap
    if 2/ wmove else cmove then ;

: xcopy ( stcb saddr dtcb daddr n -- )            \ through the kernel windows A (source) and B (destination)
    xc-n ! xc-da ! xc-d ! xc-sa ! xc-s !
    begin xc-n @ while
        xc-s @ xc-sa @ uentry $FF and win-a-ro  xc-sa @ $FFF and +
        xc-d @ xc-da @ uentry $FF and win-b     xc-da @ $FFF and +        ( src dst )
        xc-n @  $1000 xc-sa @ $FFF and -  umin  $1000 xc-da @ $FFF and -  umin    ( src dst chunk )
        dup >r  xmove
        r@ negate xc-n +!  r@ xc-sa +!  r> xc-da +!
    repeat ;

: peer-waiting? ( tid -- tcb | 0 )               \ the task is blocked in a CALL to the current task
    dup tid-ok? 0= if drop 0 exit then
    tcb dup alive? 0= if drop 0 exit then
    dup state@ S_REPLY =  over TCB_PEER + @ me tid =  and 0= if drop 0 then ;

: sys-getdata ( -- )       \ r1 = peer tid, r2 = peer address, r3 = my address, r4 = bytes: peer memory -> mine
    me 1 reg@ peer-waiting? ?dup 0= if E_PERM ret! exit then          ( ptcb )
    >r
    r@ me 2 reg@ me 4 reg@ prefault   me me 3 reg@ me 4 reg@ prefault   me hal-load-umap
    r@ me 2 reg@  me 4 reg@  PE_V   urange-ok?
    me me 3 reg@  me 4 reg@  PE_RW  urange-ok?  and 0= if r> drop E_INVAL ret! exit then
    r> me 2 reg@  me me 3 reg@  me 4 reg@  xcopy
    me 4 reg@ ret! ;
: sys-putdata ( -- )       \ same registers: my memory -> peer memory (the peer's pages must be writable)
    me 1 reg@ peer-waiting? ?dup 0= if E_PERM ret! exit then
    >r
    r@ me 2 reg@ me 4 reg@ prefault   me me 3 reg@ me 4 reg@ prefault   me hal-load-umap
    me me 3 reg@  me 4 reg@  PE_V   urange-ok?
    r@ me 2 reg@  me 4 reg@  PE_RW  urange-ok?  and 0= if r> drop E_INVAL ret! exit then
    me me 3 reg@  r> me 2 reg@  me 4 reg@  xcopy
    me 4 reg@ ret! ;

\ SYS_GETDATA / SYS_PUTDATA in assembler, for the usual case: the peer waits for our reply, both addresses are even, and every page of the two ranges is
\ there with the bits it needs.  Anything else (an error, odd addresses, no bytes, a page of a lazy heap without its frame) goes to the Forth words above,
\ which decide everything again from the start: nothing is changed before the last check here.
ASM:
        .text
        .macro  xpeer                   ; r1 = the calling task; r2 := the TCB of its peer; to the Forth word (r8) when that does not wait for our reply
        mov   r2,[r1+k_tcb_ctx+2]
        mov   r0,r2
        dec   r0
        cmp   r0,#k_ntasks-1
        jhs   y_xslow
        shl   r2,#7
        add   r2,#v_tcbs
        mov   r0,[r2+k_tcb_state]
        cmp   r0,#k_s_reply
        jne   y_xslow
        mov   r0,r1
        sub   r0,#v_tcbs
        shr   r0,#7
        cmp   r0,[r2+k_tcb_peer]
        jne   y_xslow
        .endm
        .macro  xpages tcb, addr, need  ; every page of the r3 bytes at \addr is mapped with the bits \need?   clobbers r0, r2, r9
        mov   r9,r3
        dec   r9
        add   r9,\addr
        cmp   r9,\addr
        jlo   y_xslow                   ; wrapped around 64 KB
        shr   r9,#12
        shl   r9,#1
        add   r9,\tcb                   ; the entry of the last page (+ TCB_UMAP)
        mov   r2,\addr
        shr   r2,#12
        shl   r2,#1
        add   r2,\tcb
1:      mov   r0,[r2+k_tcb_umap]
        and   r0,#\need
        cmp   r0,#\need
        jne   y_xslow
        add   r2,#2
        cmp   r2,r9
        jls   1b
        .endm
        .align 2
y_getdata:                              ; r1 = the calling task (as every entry of the table)
        mov   r8,#{sys-getdata}
        xpeer
        mov   r4,r2                     ; from: the peer, its address in r2
        mov   r5,[r1+k_tcb_ctx+4]
        mov   r6,r1                     ; to: us, our address in r3
        mov   r7,[r1+k_tcb_ctx+6]
        bra   y_xgo
y_putdata:
        mov   r8,#{sys-putdata}
        xpeer
        mov   r4,r1
        mov   r5,[r1+k_tcb_ctx+6]
        mov   r6,r2
        mov   r7,[r1+k_tcb_ctx+4]
y_xgo:  mov   r3,[r1+k_tcb_ctx+8]       ; r3 = bytes, r4 / r5 = source task and address, r6 / r7 = destination
        tst   r3,r3
        jeq   y_xslow
        mov   r0,r5
        or    r0,r7
        tst   r0,#1
        jne   y_xslow
        xpages r4, r5, k_pe_v
        xpages r6, r7, k_pe_rw
2:      mov   r0,r5                     ; the source page into window A, the destination page into window B
        shr   r0,#12
        shl   r0,#1
        add   r0,r4
        mov   r0,[r0+k_tcb_umap]
        and   r0,#0xFF
        or    r0,#k_pe_v
        mov   r2,#16+k_win_a
        mapw  r2,r0
        mov   r0,r7
        shr   r0,#12
        shl   r0,#1
        add   r0,r6
        mov   r0,[r0+k_tcb_umap]
        and   r0,#0xFF
        or    r0,#k_pe_rw
        mov   r2,#16+k_win_b
        mapw  r2,r0
        mov   r0,r5                     ; the offsets in the two pages, and the bytes to the nearer end
        and   r0,#0x0FFF
        mov   r1,r7
        and   r1,#0x0FFF
        mov   r9,#0x1000
        cmp   r0,r1
        jlo   3f
        sub   r9,r0
        bra   4f
3:      sub   r9,r1
4:      cmp   r9,r3
        jls   5f
        mov   r9,r3
5:      add   r0,#k_wa_addr
        add   r1,#k_wb_addr
        sub   r3,r9
        add   r5,r9
        add   r7,r9
        mov   r2,r9                     ; 16 bytes per turn, then the words and the byte that are left
        shr   r2,#4
        jeq   7f
6:      .rept 8
        mov   r8,[r0]+
        st    r8,[r1]+
        .endr
        dec   r2
        jne   6b
7:      mov   r2,r9
        shr   r2,#1
        and   r2,#7
        jeq   9f
8:      mov   r8,[r0]+
        st    r8,[r1]+
        dec   r2
        jne   8b
9:      tst   r9,#1                     ; (only the last piece can be odd)
        jeq   y_xnext
        ldb   r8,[r0]
        stb   r8,[r1]
y_xnext:tst   r3,r3
        jne   2b
        mov   r1,[v_cur_tcb]
        mov   r0,[r1+k_tcb_ctx+8]       ; the result: the bytes
        st    r0,[r1+k_tcb_ctx]
        next
y_xslow:jmp   r8
;ASM

VARIABLE ex-buf  VARIABLE ex-len  VARIABLE ex-tag
: hdr-u@ ( off -- w )  ex-buf @ + ldu@ ;          \ the caller's user map is the one loaded while its system call runs
: exec-valid? ( -- f )
    ex-buf @ 1 and if false exit then
    ex-len @ 16 u< if false exit then
    me ex-buf @ ex-len @ PE_V urange-ok? 0= if false exit then
    0 hdr-u@ $5859 <> if false exit then          \ 'YX'
    2 hdr-u@ h-entry !  4 hdr-u@ h-tvma !  6 hdr-u@ h-tsize !
    8 hdr-u@ h-dvma !  10 hdr-u@ h-dfile !  12 hdr-u@ h-dmem !  14 hdr-u@ h-stk !
    h-tvma @ $FFF and if false exit then
    h-tvma @ $1000 u< if false exit then
    h-tvma @ ulimit u> if false exit then
    h-tsize @ 0= if false exit then
    h-tsize @ ulimit h-tvma @ - u> if false exit then          \ text ends at or below D000 (E000 with a 1 page stack)
    h-entry @ h-tvma @ -  h-tsize @ u< 0= if false exit then    \ entry inside the text
    h-dmem @ if
        h-dvma @ ulimit u> if false exit then
        h-dmem @ ulimit h-dvma @ - u> if false exit then
        h-dfile @ h-dmem @ u> if false exit then
        h-dvma @  h-tvma @ h-tsize @ + $FFF + -4096 and  u< if false exit then   \ data above the text pages
    then
    ex-len @ 16 -  h-tsize @ u< if false exit then
    h-dfile @  ex-len @ 16 - h-tsize @ -  u> if false exit then
    true ;

: exec-pages ( -- n )
    h-tsize @ $FFF + 12 rshift
    h-dmem @ if h-dvma @ $FFF and h-dmem @ + $FFF + 12 rshift + then
    stk-pages + ;

: exec-task ( flags prio -- tid | err )
    >r >r
    exec-pages free_pages @ u> if r> r> 2drop E_NOMEM exit then
    new-tcb ?dup 0= if r> r> 2drop E_NOMEM exit then  ld-tcb !
    ex-tag @ ld-tcb @ TCB_NAME + !
    r> ld-tcb @ TCB_FLAGS + !
    r> ld-tcb @ >prio !
    h-tsize @ $FFF + 12 rshift 0 ?do                          \ private RAM frames for the text (not shared / not XIP)
        alloc-page PE_RX or  h-tvma @ 12 rshift i +  ld-tcb @ umap-entry!
    loop
    map-data
    me ex-buf @ 16 +  ld-tcb @ h-tvma @  h-tsize @  xcopy
    h-dfile @ if  me ex-buf @ 16 + h-tsize @ +  ld-tcb @ h-dvma @  h-dfile @  xcopy  then
    map-stack
    h-dvma @ h-dmem @ + $FFF + -4096 and dup ld-tcb @ TCB_BRK + !  ld-tcb @ TCB_HEAPLO + !
    map-io  brk-limit
    h-entry @ USTACK_TOP ld-tcb @ init-frame
    ld-tcb @ enq
    ld-tcb @ tid ;

: sys-exec ( -- )          \ r1 = image address (YXE, even), r2 = flags, r3 = priority, r4 = image length, r5 = tag
    me TCB_FLAGS + @ F_SPAWN and 0= if E_PERM ret! exit then
    me 2 reg@  dup me TCB_FLAGS + @ and over <> if drop E_PERM ret! exit then
    me 1 reg@ ex-buf !  me 4 reg@ ex-len !  me 5 reg@ ex-tag !
    exec-valid? 0= if drop E_INVAL ret! exit then
    me 3 reg@ exec-task ret! ;

\ the program archive as a read-only block device: the kernel only copies bytes, the file system server parses the directory
VARIABLE rr-pg  VARIABLE rr-off  VARIABLE rr-da  VARIABLE rr-n  VARIABLE rr-done
: sys-romread ( -- )      \ r1 = archive page, r2 = byte offset in that page (0..4095), r3 = destination, r4 = bytes -> bytes copied
    me TCB_FLAGS + @ F_SPAWN and 0= if E_PERM ret! exit then
    me 1 reg@ dup prog_frames @ u< 0= if drop E_INVAL ret! exit then  rr-pg !
    me 2 reg@ dup $1000 u< 0= if drop E_INVAL ret! exit then  rr-off !
    me 3 reg@ rr-da !  me 4 reg@ rr-n !
    me rr-da @ rr-n @ prefault  me hal-load-umap
    me rr-da @ rr-n @ PE_RW urange-ok? 0= if E_INVAL ret! exit then
    0 rr-done !
    begin  rr-n @  rr-pg @ prog_frames @ u<  and  while
        prog_ppn @ rr-pg @ + win-a-ro  rr-off @ +                          ( src )
        me rr-da @ uentry $FF and win-b  rr-da @ $FFF and +               ( src dst )
        rr-n @  $1000 rr-off @ -  umin  $1000 rr-da @ $FFF and -  umin    ( src dst chunk )
        dup >r xmove
        r@ negate rr-n +!  r@ rr-da +!  r@ rr-done +!
        rr-off @ r> +  dup $1000 u< if rr-off ! else drop 0 rr-off !  1 rr-pg +! then
    repeat
    rr-done @ ret! ;
