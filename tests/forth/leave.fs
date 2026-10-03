\ ============================================================
\ YSD9000_poc  tests/forth/leave.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
include core.fs
CODE (uemit)  mov r0,tos
              mov tos,[sp]+
1:            mov r1,[0xFC84]
              and r1,#1
              jeq 1b
              stb r0,[0xFC80]
              next
END-CODE
8 BYTES nm
: pn  8 0 do nm i + c@ ?dup if emit else leave then loop ;
: main
    ['] (uemit) 'emit !  10 base !
    104 nm c!  101 nm 1+ c!  108 nm 2 + c!  0 nm 3 + c!
    pn cr
    ." after pn, depth=" depth . cr
    pn space ." again" cr
    0 ;
