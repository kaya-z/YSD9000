\ ============================================================
\ YSD9000_poc  tests/forth/opt.fs
\ Version : 0.1.0
\ Date    : 2026-12-25
\ History :
\   0.1.0  2026-12-25  Initial release.
\ ============================================================
\ The optimiser of ysd-forth: the output must be the same at -O0, -O1 and -O2, and every combined word must be used (tests/run_tests.sh).
include core.fs
CODE (uemit)  mov r0,tos
              mov tos,[sp]+
1:            mov r1,[0xFC84]
              and r1,#1
              jeq 1b
              stb r0,[0xFC80]
              next
END-CODE
VARIABLE v   VARIABLE w   16 BYTES buf
CREATE tab  11 , 22 , 33 , 44 ,
5 CONSTANT five   6 CONSTANT F_A   4 CONSTANT OFFS

\ short words that -O2 expands in place, one of them defined again later
: third   4 + @ ;
: vv      v @ ;
: twice   dup + ;
: nothing ;
: old     1 ;
: use-old old 100 + ;
: old     2 ;
: field   OFFS + ;
: in-r    >r 1 r> + ;                              \ uses the return stack: must stay a call
: early   dup 3 = if drop 77 exit then 1+ ;        \ has an exit: must stay a call

: lits    1000 7 + .  1000 7 - .  1000 -7 + .  3 0 + .  3 0 - .  20000 20000 + 20000 + u.  9 2* 1+ 1+ 1- 2+ 2- negate . 5 invert . ;
: mem     1234 v !  v @ .  v @ 1+ v !  vv .  tab 2 + @ .  tab field @ .  tab third .
          77 buf 3 + c!  buf 3 + c@ .  -2 buf 6 + !  buf 6 + @ .  buf 4 + 2 + @ .  v w ! w @ @ .
          3 0 do tab i 2* + @ . loop ;
: based ( addr -- )  dup 5 + 200 swap c!  dup 5 + c@ .  dup 4321 swap 8 + !  dup 8 + @ .  dup 1 + 1+ 2 + 6 - drop drop ;
: logic   v @ 15 and .  v @ $F00 or .  five 5 = .  v @ 5 = .  v @ 0 = .  0 0 = .  v @ 1235 = . ;
: t       if 89 else 78 then emit ;
: cond ( n -- )
    dup 0= t  dup 0 = t  dup 5 = t  dup five = t  dup F_A and t  dup v @ = t  dup 1 and 0= t
    dup 0= if 97 emit then  dup 5 = if 98 emit then  dup F_A and if 99 emit then  dup v @ = if 100 emit then
    dup 5 = if 101 else 102 then emit   drop space ;
: labels ( n -- )   5 begin 1+ dup 9 = until .   10 begin dup while 3 - dup 1 = if drop 0 then repeat .
    if 100 else 200 then 1+ .   1 2 3 begin + dup 6 = until . ;       \ a literal or a word before a label is not combined with what follows it
: cases ( n -- )    case 1 of 10 1+ endof 2 of 20 1+ endof 30 + dup endcase . ;
: main
    ['] (uemit) 'emit !  10 base !
    lits cr  mem buf based cr  logic cr
    0 cond 5 cond 2 cond 1 cond 1235 cond 8 cond cr
    1 labels 0 labels cr
    2 cases  1 cases  cr
    use-old . old .  7 twice . 8 nothing .  9 in-r .  3 early . 4 early . cr
    ." depth=" depth . cr
    0 ;
