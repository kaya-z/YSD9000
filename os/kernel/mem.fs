\ ============================================================
\ YSD9000_poc  os/kernel/mem.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ ===========================================================================
\  YMK memory management: page frames, kernel windows, user page maps
\ ===========================================================================
128 BYTES pg_used                  \ one byte per 4 KB frame of the 512 KB RAM
VARIABLE free_pages

13 CONSTANT WIN_A                  \ kernel windows (pages D and E) for touching arbitrary physical pages
14 CONSTANT WIN_B
$D000 CONSTANT WA_ADDR
$E000 CONSTANT WB_ADDR

: win-a    ( ppn -- addr )  PE_RW or WIN_A hal-kmap! WA_ADDR ;
: win-b    ( ppn -- addr )  PE_RW or WIN_B hal-kmap! WB_ADDR ;
: win-a-ro ( ppn -- addr )  PE_V  or WIN_A hal-kmap! WA_ADDR ;

: init-kmap ( -- )
    8 0 do  $F0 i + PE_RX or  i hal-kmap!  loop          \ ROM  (logical 0000-7FFF = physical F0000-F7FFF)
    4 0 do  $F8 i + PE_RW or  i 8 + hal-kmap!  loop      \ RAM  (logical 8000-BFFF = physical F8000-FBFFF)
    IO_PPN PE_RW or $F hal-kmap! ;                       \ I/O page

: init-pages ( -- )
    pg_used NPAGES 2/ 0 wfill
    4 0 do 1 i pg_used + c! loop                         \ frames 0..3 reserved
    NPAGES 4 - free_pages ! ;

: alloc-page ( -- ppn | 0 )                              \ allocate and zero a frame
    NPAGES 4 do
        i pg_used + c@ 0= if
            1 i pg_used + c!  -1 free_pages +!
            i win-a 2048 0 wfill
            i unloop exit
        then
    loop 0 ;
: free-page ( ppn -- )  0 over pg_used + c! 1 free_pages +!  drop ;
