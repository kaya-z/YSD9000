\ ============================================================
\ YSD9000_poc  forth/core.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ ===========================================================================
\  YSD9000_poc Forth core library (machine independent: pure Forth over prims.fs)
\ ===========================================================================
include prims.fs

\ ---- constants / trivial words ---------------------------------------------
-1 CONSTANT true
 0 CONSTANT false
32 CONSTANT bl
: cells   2* ;
: cell+   2+ ;
: cell-   2- ;
: chars   ;
: char+   1+ ;
: not     0= ;
: <=      > 0= ;
: >=      < 0= ;
: u<=     u> 0= ;
: u>=     u< 0= ;
: 0>=     0< 0= ;
: 3dup    dup 2over rot drop ;
: 2rot    2>r 2swap 2r> 2swap ;
: within  ( n lo hi -- f )  over - >r - r> u< ;
: between ( n lo hi -- f )  1+ within ;
: ?negate ( n f -- n' )  0< if negate then ;
: move    ( src dst n -- )  >r 2dup u< if r> cmove> else r> cmove then ;
: erase   ( addr n -- )  0 fill ;
: count   ( caddr -- addr len )  dup 1+ swap c@ ;
: on      ( addr -- )  true swap ! ;
: off     ( addr -- )  false swap ! ;
: d+      ( dl dh el eh -- sl sh )  >r rot dup >r + dup r> u< if 1 else 0 then -rot  drop swap r> + + ;
: 2nip    2swap 2drop ;
: umin    2dup u< if drop else nip then ;
: umax    2dup u< if nip else drop then ;
: */      ( a b c -- a*b/c )  >r um* r> um/mod nip ;       \ unsigned-ish; sufficient for the kernel

\ ---- output -----------------------------------------------------------------
VARIABLE 'emit
VARIABLE 'key
VARIABLE base
: emit    'emit @ execute ;
: key     'key @ execute ;
: cr      10 emit ;
: space   bl emit ;
: spaces  ( n -- )  0 max ?dup if 0 do space loop then ;
: type    ( addr len -- )  ?dup if over + swap do i c@ emit loop else drop then ;
: decimal 10 base ! ;
: hex     16 base ! ;
: digit   ( n -- c )  dup 9 > if 7 + then 48 + ;
: (u.)    ( u -- )  base @ u/mod ?dup if recurse then digit emit ;
: u.      ( u -- )  (u.) space ;
: .       ( n -- )  dup 0< if 45 emit negate then (u.) space ;
: ?       @ . ;
: .r      ( n width -- )  >r dup 0< >r abs 0 swap       \ crude right-justify
          begin base @ u/mod swap digit >r  dup while repeat drop
          r> drop r> drop r> drop ;
: u.r     ( u width -- )  drop u. ;
: h.      ( n -- )  4 0 do dup 12 rshift 15 and digit emit 4 lshift loop drop ;
: h2.     ( n -- )  dup 4 rshift 15 and digit emit 15 and digit emit ;
: .s      ( -- )  depth 0 max ?dup if 0 do depth i - 1- pick . loop then ;
: (abort) ( addr len -- )  type cr 1 bye ;

\ ---- strings -----------------------------------------------------------------
: s=      ( a1 n1 a2 n2 -- f )  rot over <> if 2drop drop false exit then
          0 do 2dup c@ swap c@ <> if 2drop false unloop exit then 1+ swap 1+ swap loop 2drop true ;
: -trailing ( addr n -- addr n' )  begin dup while 2dup + 1- c@ bl = while 1- repeat then ;
: /string ( addr n k -- addr+k n-k )  tuck - >r + r> ;

\ ---- misc ----------------------------------------------------------------------
CODE depth    st tos,-[sp]                \ ( -- n ) number of cells on the data stack (needs s0)
              mov tos,#__stack_top
              sub tos,sp
              shr tos,#1
              sub tos,#1
              next
END-CODE
