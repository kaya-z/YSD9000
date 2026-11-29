\ ============================================================
\ YSD9000_poc  os/kernel/mem.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-03  Reserved frames are never freed (free-page only returns frames from alloc-page).
\   0.1.0  2026-10-03  Kernel/program frames from the boot parameters (DOS mode).
\ ============================================================
\ ===========================================================================
\  SORA memory management: page frames, kernel windows, user page maps
\ ===========================================================================
176 BYTES pg_used                  \ one byte per 4 KB frame of the 704 KB RAM
VARIABLE free_pages

13 CONSTANT WIN_A                  \ kernel windows (pages D and E) for touching arbitrary physical pages
14 CONSTANT WIN_B
$D000 CONSTANT WA_ADDR
$E000 CONSTANT WB_ADDR

: win-a    ( ppn -- addr )  PE_RW or WIN_A hal-kmap! WA_ADDR ;
: win-b    ( ppn -- addr )  PE_RW or WIN_B hal-kmap! WB_ADDR ;
: win-a-ro ( ppn -- addr )  PE_V  or WIN_A hal-kmap! WA_ADDR ;

: init-kmap ( -- )
    8 0 do                                               \ logical 0000-7FFF: the kernel image (ROM frames in ROMFS mode,
        i kframes @ u< if kbase_ppn @ i + else $F0 i + then   \ RAM frames loaded from SD in DOS mode); the rest = boot ROM
        PE_RX or  i hal-kmap!
    loop
    4 0 do  $F8 i + PE_RW or  i 8 + hal-kmap!  loop      \ RAM  (logical 8000-BFFF = physical F8000-FBFFF)
    IO_PPN PE_RW or $F hal-kmap! ;                       \ I/O page

: mark-frames ( ppn n -- )                               \ reserve frames that are not in the free pool
    0 ?do  dup i + dup NPAGES u< if pg_used + 2 swap c! else drop then  loop drop ;   \ 2 = reserved, never freed
: init-pages ( -- )
    pg_used NPAGES 2/ 0 wfill
    0 4 mark-frames                                      \ frames 0..3 reserved
    kbase_ppn @ kframes @ mark-frames                    \ DOS mode: the kernel image in RAM
    prog_ppn @ prog_frames @ mark-frames                 \ DOS mode: the program archive in RAM
    0  NPAGES 0 do  i pg_used + c@ 0= if 1+ then  loop  free_pages ! ;

: init-rxring ( -- )                                      \ the UART receive ring frame (see the IRQ1 fast path in hal.fs)
    alloc-page dup rx_ppn !  2 over pg_used + c!        \ reserved: never returned to the pool (init and the console map it)
    PE_RW or $C hal-kmap! ;

: alloc-page ( -- ppn | 0 )                              \ allocate and zero a frame
    NPAGES 4 do
        i pg_used + c@ 0= if
            1 i pg_used + c!  -1 free_pages +!
            i win-a 2048 0 wfill
            i unloop exit
        then
    loop 0 ;
: free-page ( ppn -- )                                  \ only frames that alloc-page handed out (1); reserved ones (kernel image,
    dup pg_used + c@ 1 = if  0 over pg_used + c!  1 free_pages +!  then  drop ;     \ program archive in RAM) stay
