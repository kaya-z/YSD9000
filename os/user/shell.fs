\ ============================================================
\ YSD9000_poc  os/user/shell.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-03  Console client moved to conclient.fs; new banner.
\   0.1.0  2026-10-03  ls, cat, run from the SD card; ps shows (sd).
\ ============================================================
\ ===========================================================================
\  YMK shell: an interactive Forth running in user mode; talks to the console server by IPC.
\  Commands:  ps  progs  run <name>  uptime  sleep  kill  shutdown  help   (+ the whole Forth)
\ ===========================================================================
include ulib.fs
include svc.fs
include outer.fs

include conclient.fs

\ ---- program table ----------------------------------------------------------------------
8 BYTES pname
: progname ( id -- status )                     \ name of ROM program `id` into pname
    >r 0 0 0 0 r> SYS_PROGNAME (trap)
    pname 6 + !  pname 4 + !  pname 2+ !  pname ! ;
: .pname   8 0 do pname i + c@ ?dup if emit else leave then loop ;
: progs    ( -- )   0 begin dup progname 0= while  dup . .pname cr 1+ repeat drop ;
: pname=   ( caddr -- f )
    dup c@ >r
    r@ 8 > if drop r> drop false exit then
    r@ 0 ?do dup 1+ i + c@ lc  pname i + c@ lc <> if drop unloop r> drop false exit then loop
    drop  r@ 8 = if r> drop true exit then
    pname r> + c@ 0= ;
VARIABLE want
: prog-id  ( caddr -- id | -1 )
    want !  0
    begin dup progname 0= while
        want @ pname= if exit then
        1+
    repeat drop -1 ;

\ ---- file system client (YFS on the SD card, via the fs server) -------------------------------
12 BYTES fsreq                  \ fs_req_t: path off_lo off_hi buf len arg
64 BYTES fpath
32 BYTES fent                   \ one directory entry
64 BYTES fdata
VARIABLE fs-tid  VARIABLE fr1  VARIABLE fr2  VARIABLE fr3  VARIABLE li
: fs-call ( op -- status tag w1 w2 w3 )
    fs-tid @ 0= if begin SVC_FS getsvc dup fs-tid ! until then
    fsreq 0 0 fs-tid @ call ;
: fs-op ( op -- tag )           \ the fs server's reply status: >= 0 ok, < 0 error; fr1..fr3 = result words
    fs-call fr3 ! fr2 ! fr1 !  swap 0< if drop -12 then ;
: set-path ( caddr -- )         \ counted string -> NUL-terminated request path
    count dup >r  fpath swap cmove  0 fpath r> + c!  fpath fsreq ! ;
: root-path  47 fpath c!  0 fpath 1+ c!  fpath fsreq ! ;
: req! ( off_lo off_hi buf len arg -- )
    fsreq 10 + !  fsreq 8 + !  fsreq 6 + !  fsreq 4 + !  fsreq 2+ ! ;
: .ent ( -- )                   \ print the directory entry in fent
    16 0 do fent i + c@ ?dup if emit else leave then loop
    fent 16 + @ 2 = if ."   <dir>" else space fent 24 + @ u. then ;
: ls ( "path" -- )
    bl word dup c@ if set-path else drop root-path then
    0 li !
    begin  0 0 fent 32 li @ req!  FS_READDIR fs-op  dup 0=
    while  drop .ent cr  1 li +!
    repeat
    dup 1 = if drop else ." error " . cr then ;
: cat ( "path" -- )             \ type a file of the card (first 64 KB)
    bl word dup c@ 0= if drop ." usage: cat <path>" cr exit then
    set-path  0 li !
    begin  li @ 0 fdata 64 0 req!  FS_READ fs-op  dup 0>
    while  dup >r  0 do fdata i + c@ emit loop  r> li +!
    repeat
    0< if ." cannot read" cr then ;
: has-slash? ( caddr -- f )
    dup c@ 0 ?do dup 1+ i + c@ 47 = if drop true unloop exit then loop drop false ;
: bin-path ( caddr -- )         \ "/bin/" + name
    47 fpath c!  98 fpath 1+ c!  105 fpath 2 + c!  110 fpath 3 + c!  47 fpath 4 + c!
    count dup >r  fpath 5 + swap cmove  0 fpath 5 + r> + c!  fpath fsreq ! ;

\ ---- commands -------------------------------------------------------------------------------
: task-live? ( tid -- f )   SYS_PS sys1 dup 0< if drop false else 255 and 0<> then ;
: wait-exit  ( tid -- )     begin dup task-live? while 1 sleep repeat drop ;
: sd-run      ( caddr -- )                 \ run an executable from the SD card: a path, or /bin/<name>
    dup has-slash? if set-path else bin-path then
    0 0 0 0 1 req!  FS_EXEC fs-op
    dup 0< if drop ." no such program (try: progs, ls /bin)" cr exit then
    wait-exit ;
: run        ( "name" -- )                \ ROM program by name, else the card: run /bin/<name> or run <path>
    bl word dup c@ 0= if drop ." usage: run <program | /path>" cr exit then
    dup has-slash? if sd-run exit then
    dup prog-id dup 0< if drop sd-run exit then
    nip F_SPAWN P_NORMAL spawn dup 0< if drop ." cannot start program" cr exit then
    wait-exit ;
: .state   ( s -- )
    case 1 of ." ready" endof 2 of ." run  " endof 3 of ." send " endof 4 of ." recv " endof
         5 of ." reply" endof 6 of ." sleep" endof 7 of ." dead " endof
         dup . endcase ;
VARIABLE p0
VARIABLE p2
: ps-row   ( slot -- )
    >r 0 0 0 0 r@ SYS_PS (trap) drop drop drop p2 ! p0 !
    p0 @ 255 and if
        r@ . space  p0 @ 255 and .state space  p0 @ 8 rshift . space
        r@ 1 = if ." idle" else p2 @ 0< if ." (sd)" else p2 @ progname drop .pname then then cr
    then r> drop ;
: ps       ." tid state prio program" cr  16 1 do i ps-row loop ;
: uptime   ticks drop . ." ticks (100 Hz)" cr ;
: shutdown  0 0 0 0 0 SYS_SHUTDOWN (trap) 4drop drop ;
: help
    ." commands: ps  progs  run <prog|/path>  ls [/path]  cat <path>  uptime  kill  words  shutdown" cr
    ." plus standard Forth: 1 2 + .   : sq dup * ;   5 sq .   see 'words'" cr ;
: kill     ( tid -- )  sys-kill drop ;

: main
    ['] shell-emit 'emit !  ['] shell-key 'key !  10 base !
    udict dp !  sys-latest @ latest !  0 state !  0 olen !  0 con-tid !
    ." YMK shell  --  Forth in user mode.  Type 'help' for the commands." cr
    quit ;

4096 BYTES udict
CREATE sys-latest latest-link
