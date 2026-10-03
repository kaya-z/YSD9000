\ ============================================================
\ YSD9000_poc  tests/forth/hello.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
include core.fs

CODE (uemit)  mov r0,tos                  \ polled YSD8001 transmit
              mov tos,[sp]+
1:            mov r1,[0xFC84]
              and r1,#1
              jeq 1b
              stb r0,[0xFC80]
              next
END-CODE
: init-io   ['] (uemit) 'emit !  10 base ! ;

: fib ( n -- fib )  dup 2 < if exit then dup 1- recurse swap 2 - recurse + ;
: squares  ( n -- )  0 do i dup * . loop cr ;
: main
    init-io
    ." Hello from Forth on YSD9000_poc!" cr
    ." 6 7 * = " 6 7 * . cr
    ." fib(15) = " 15 fib . cr
    ." squares: " 10 squares
    ." hex ffff = " hex 65535 . decimal cr
    ." -1000/7 = " -1000 7 / . ." rem " -1000 7 mod . cr
    ." 100000/7 via um/mod: " 34464 1 7 um/mod . . cr
    ." depth=" depth . cr
    0 ;
