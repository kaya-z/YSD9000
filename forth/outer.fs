\ ============================================================
\ YSD9000_poc  forth/outer.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ ===========================================================================
\  Resident outer interpreter + compiler (portable Forth).
\  Needs: key emit type  (core.fs),  docol-addr dovar-addr doconst-addr (CODE below)
\  Dictionary: headers [link:2][flags|len:1][name][pad] xt   flags: $80 | $40 immediate | $20 hidden
\ ===========================================================================
CODE docol-addr    st tos,-[sp]
                   mov tos,#__docol
                   next
END-CODE
CODE dovar-addr    st tos,-[sp]
                   mov tos,#__dovar
                   next
END-CODE
CODE doconst-addr  st tos,-[sp]
                   mov tos,#__doconst
                   next
END-CODE

VARIABLE dp                  \ dictionary pointer
VARIABLE latest              \ most recent header
VARIABLE state
VARIABLE >in
VARIABLE tib-len
80 BYTES tib
34 BYTES wordbuf
VARIABLE wdelim
VARIABLE acc
VARIABLE neg?

: here     dp @ ;
: allot    dp +! ;
: ,        here ! 2 allot ;
: c,       here c! 1 allot ;
: align    here 1 and if 0 c, then ;
: aligned  1+ -2 and ;

\ ---- parsing ----------------------------------------------------------------------
: delim?   ( c delim -- f )   dup bl = if drop 33 u< else = then ;
: more?    ( -- f )   >in @ tib-len @ < ;
: cur-char ( -- c )   tib >in @ + c@ ;
: word     ( delim -- caddr )
    wdelim !
    begin more? if cur-char wdelim @ delim? else 0 then while 1 >in +! repeat
    0 wordbuf c!
    begin more? if cur-char wdelim @ delim? 0= else 0 then while
        wordbuf c@ dup 31 < if
            dup 1+ wordbuf c!  wordbuf 1+ + cur-char swap c!
        else drop then
        1 >in +!
    repeat
    more? if 1 >in +! then
    wordbuf ;

\ ---- dictionary search ------------------------------------------------------------------
: lc       ( c -- c' )   dup 65 91 within if 32 + then ;
: name>xt  ( hdr -- xt )   dup 2+ c@ 31 and + 4 + -2 and ;
: name=    ( caddr hdr -- f )
    over c@ over 2+ c@ 31 and <> if 2drop false exit then
    over c@ 0 ?do
        over 1+ i + c@ lc  over 3 + i + c@ lc  <> if 2drop false unloop exit then
    loop 2drop true ;
: find     ( caddr -- xt 1|-1 | caddr 0 )
    latest @
    begin dup while
        2dup name=  over 2+ c@ 32 and 0=  and if
            nip dup name>xt swap 2+ c@ 64 and if 1 else -1 then exit
        then
        @
    repeat
    drop 0 ;

: digit?   ( c -- n true | false )
    dup 48 58 within if 48 - else
    dup 97 123 within if 87 - else
    dup 65 91 within if 55 - else drop false exit then then then
    dup base @ u< if true else drop false then ;
: number   ( caddr -- n true | false )
    count
    over c@ 45 = if 1 /string true else false then  neg? !
    dup 0= if 2drop false exit then
    0 acc !
    0 do
        dup i + c@ digit? 0= if drop false unloop exit then
        acc @ base @ * + acc !
    loop drop
    acc @  neg? @ if negate then  true ;

\ ---- the interpreter -------------------------------------------------------------------------
: abandon  ( -- )   tib-len @ >in !  0 state ! ;
: interpret ( -- )
    begin
        bl word dup c@ 0= if drop exit then
        find ?dup if
            0< if  state @ if , else execute then
            else execute then
        else
            dup number if
                nip state @ if ['] lit , , then
            else
                count type ."  ?" cr abandon
            then
        then
    again ;

\ ---- compiling ------------------------------------------------------------------------------
: s",      ( caddr -- )   dup c@ dup , swap 1+ swap here swap dup >r cmove r> allot align ;
: header   ( -- )                       \ build a hidden header for the next word in the input
    align here >r
    latest @ ,
    bl word dup c@ dup 31 > if drop 31 then dup 160 + c,       \ $80|$20|len
    0 ?do dup 1+ i + c@ c, loop drop
    align
    r> latest ! ;
: reveal   ( -- )   latest @ 2+ dup c@ $DF and swap c! ;
: docol,   ( -- )   $A801 , docol-addr , ;
: :        header docol, 1 state ! ;
: ;        ['] exit , reveal 0 state ! ; immediate
: immediate  latest @ 2+ dup c@ 64 or swap c! ;
: [        0 state ! ; immediate
: ]        1 state ! ;
: variable header $A801 , dovar-addr , 0 , reveal ;
: create   header $A801 , dovar-addr , reveal ;
: constant ( n -- )  header $A801 , doconst-addr , , reveal ;
: '        bl word find 0= if drop 0 then ;
: [']      ' ['] lit , , ; immediate
: literal  ['] lit , , ; immediate
: char     bl word 1+ c@ ;
: [char]   char ['] lit , , ; immediate
: (        41 word drop ; immediate
: \        tib-len @ >in ! ; immediate
: if       ['] 0branch , here 0 , ; immediate
: then     here swap ! ; immediate
: else     ['] branch , here 0 , swap here swap ! ; immediate
: begin    here ; immediate
: until    ['] 0branch , , ; immediate
: again    ['] branch , , ; immediate
: while    ['] 0branch , here 0 , swap ; immediate
: repeat   ['] branch , , here swap ! ; immediate
: do       ['] (do) , here ; immediate
: ?do      ['] (?do) , here 0 , here ; immediate
: loop     ['] (loop) , , ; immediate
: +loop    ['] (+loop) , , ; immediate
: s"       ['] (s") , 34 word s", ; immediate
: ."       ['] (s") , 34 word s", ['] type , ; immediate
: recurse  latest @ name>xt , ; immediate
: words    latest @ begin dup while  dup 2+ c@ 31 and over 3 + swap type space @ repeat drop cr ;
: prompt-ok  state @ 0= if ."  ok" then cr ;

\ ---- line input --------------------------------------------------------------------------------------
VARIABLE ac-n
VARIABLE ac-max
VARIABLE ac-adr
: accept   ( addr max -- n )
    ac-max ! ac-adr ! 0 ac-n !
    begin
        key
        dup 13 = over 10 = or if drop cr ac-n @ exit then
        dup 8 = over 127 = or if
            drop ac-n @ if -1 ac-n +!  8 emit space 8 emit then
        else
            dup bl 127 within ac-n @ ac-max @ < and if
                dup emit  ac-adr @ ac-n @ + c!  1 ac-n +!
            else drop then
        then
    again ;
: query    tib 80 accept tib-len ! 0 >in ! ;
: quit     begin query interpret prompt-ok again ;
