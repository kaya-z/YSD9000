\ ============================================================
\ YSD9000_poc  os/kernel/loader.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ ===========================================================================
\  YMK program loader: ROM file system (physical 0x80000) -> new task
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
VARIABLE cp-src    VARIABLE cp-dst   VARIABLE cp-n      \ copy state: byte counts / pointers

: rom-count ( -- n )  ROM_PAGE0 win-a-ro 2+ @ ;
: rom-entry ( id -- addr )  4 lshift 4 + ROM_PAGE0 win-a-ro + ;         \ window A must stay mapped to the dir page

: find-program ( id -- ppn | 0 )
    dup rom-count u< 0= if drop 0 exit then
    rom-entry 8 + @ ;

: read-header ( ppn -- )
    dup ld-ppn !  win-a-ro
    dup 2+  @ h-entry !
    dup 4 + @ h-tvma !   dup 6 + @ h-tsize !
    dup 8 + @ h-dvma !   dup 10 + @ h-dfile !  12 + @ h-dmem ! ;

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
    USTACK_PG 2 + USTACK_PG do
        alloc-page ?dup 0= if unloop exit then  PE_RW or  i ld-tcb @ umap-entry!
    loop ;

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
    h-dvma @ h-dmem @ + $FFF + -4096 and ld-tcb @ TCB_BRK + !
    ld-tcb @ TCB_FLAGS + @ F_IO and if  PE_RW IO_PPN or $F ld-tcb @ umap-entry!  then
    h-entry @ USTACK_TOP ld-tcb @ init-frame
    ld-tcb @ enq
    ld-tcb @ tid ;

: sys-spawn ( -- )                        \ r1 = program id, r2 = flags, r3 = priority
    me TCB_FLAGS + @ F_SPAWN and 0= if E_PERM ret! exit then
    me 2 reg@  dup me TCB_FLAGS + @ and over <> if drop E_PERM ret! exit then   ( flags: must be a subset of ours )
    me 1 reg@ swap me 3 reg@ spawn-task ret! ;
