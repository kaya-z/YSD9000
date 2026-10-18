\ ============================================================
\ YSD9000_poc  os/user/shell.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-04  Prompt (ymk> ).
\   0.1.0  2026-10-04  progs = ls /rom (file system server).
\   0.1.0  2026-10-04  free command.
\   0.1.0  2026-10-04  run/kill/ps/shutdown through the process server.
\   0.1.0  2026-10-03  Console client moved to conclient.fs; new banner.
\   0.1.0  2026-10-03  ls, cat, run from the SD card; ps shows (sd).
\ ============================================================
\ ===========================================================================
\  YMK shell: an interactive Forth running in user mode; talks to the console server by IPC.
\  Commands:  ps  progs  run <name>  uptime  sleep  kill  shutdown  reboot  help   (+ the whole Forth)
\ ===========================================================================
include ulib.fs
include svc.fs
include outer.fs

include conclient.fs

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
: rom-path  47 fpath c!  114 fpath 1+ c!  111 fpath 2 + c!  109 fpath 3 + c!  0 fpath 4 + c!  fpath fsreq ! ;     \ "/rom"
: progs    ( -- )               \ the ROM program archive, served by the file system server as /rom
    rom-path  0 li !
    begin  0 0 fent 32 li @ req!  FS_READDIR fs-op  dup 0=
    while  drop  li @ . 16 0 do fent i + c@ ?dup if emit else leave then loop cr  1 li +!
    repeat  dup 1 = if drop else ." error " . cr then ;
: cat ( "path" -- )             \ type a file of the card (first 64 KB)
    bl word dup c@ 0= if drop ." usage: cat <path>" cr exit then
    set-path  0 li !
    begin  li @ 0 fdata 64 0 req!  FS_READ fs-op  dup 0>
    while  dup >r  0 do fdata i + c@ emit loop  r> li +!
    repeat
    0< if ." cannot read" cr then ;
\ ---- memory server client ----------------------------------------------------------------------
VARIABLE mm-tid  VARIABLE cur
: mm-call ( op arg -- status tag w1 w2 w3 )
    mm-tid @ 0= if begin SVC_MM getsvc dup mm-tid ! until then
    0 0 mm-tid @ call ;
: kb ( pages -- )  4 * . ." KB" ;
: mm-row ( slot -- )
    cur !
    cur @ pment 0 pm-req!  PM_LIST pm-call 0= if
        MM_USAGE cur @ mm-call  fr3 ! fr2 ! fr1 !  0= swap 0< 0= and if
            cur @ . space fr1 @ kb space fr2 @ . space fr3 @ . space
            12 0 do pment 8 + i + c@ ?dup if emit else leave then loop cr
        then
    then ;
: free ( -- )                   \ memory: system totals and what each task holds
    MM_INFO 0 mm-call  fr3 ! fr2 ! fr1 !  0<> swap 0< or if ." no memory server" cr exit then
    ." memory: " fr2 @ kb ."  total, " fr1 @ kb ."  free, " fr3 @ kb ."  reserved" cr
    ." tid frames quota served program" cr
    16 1 do i mm-row loop ;

\ ---- commands -------------------------------------------------------------------------------
\ ---- process server client (the pm server decides names, privileges and who may be killed) -----------
8 BYTES pmreq                   \ pm_req_t: name arg buf tid
64 BYTES pmname
20 BYTES pment                  \ pm_ent_t: tid state prio parent name[12]
VARIABLE pm-tid  VARIABLE pr1
: pm-call ( op -- tag )
    pm-tid @ 0= if begin SVC_PM getsvc dup pm-tid ! until then
    pmreq 0 0 pm-tid @ call  drop drop pr1 !  swap 0< if drop -21 then ;
: pm-name! ( caddr -- )         \ counted string -> NUL-terminated name in the request
    count dup >r  pmname swap cmove  0 pmname r> + c!  pmname pmreq ! ;
: pm-req! ( arg buf tid -- )    pmreq 6 + !  pmreq 4 + !  pmreq 2+ ! ;

\ ---- commands -------------------------------------------------------------------------------
: run        ( "name" -- )      \ a ROM program by name, or /bin/<name> or a path on the SD card; waits for it to end
    bl word dup c@ 0= if drop ." usage: run <program | /path>" cr exit then
    pm-name!  1 0 0 pm-req!  PM_RUN pm-call
    dup 0< if
        -20 = if ." no such program (try: progs, ls /bin)" cr else ." cannot start program" cr then
    else drop then ;
: .state   ( s -- )
    case 1 of ." ready" endof 2 of ." run  " endof 3 of ." send " endof 4 of ." recv " endof
         5 of ." reply" endof 6 of ." sleep" endof 7 of ." dead " endof 8 of ." fault" endof
         dup . endcase ;
: ps-row   ( slot -- )
    pment 0 pm-req!  PM_LIST pm-call 0= if
        pment @ . space  pment 2+ @ .state space  pment 4 + @ . space  pment 6 + @ . space
        12 0 do pment 8 + i + c@ ?dup if emit else leave then loop cr
    then ;
: ps       ." tid state prio parent program" cr  16 1 do i ps-row loop ;
: uptime   ticks drop u. ." ticks (100 Hz)" cr ;
: shutdown  0 0 0 pm-req!  PM_SHUTDOWN pm-call drop ;
: reboot    256 0 0 pm-req!  PM_SHUTDOWN pm-call drop ;                  \ the process server passes the argument 256 on: the system resets itself
: help
    ." commands: ps  progs  run <prog|/path>  ls [/path]  cat <path>  free  uptime  kill  words  shutdown  reboot" cr
    ." plus standard Forth: 1 2 + .   : sq dup * ;   5 sq .   see 'words'" cr ;
: kill     ( tid -- )          \ only applications started through the process server
    0 0 rot pm-req!  PM_KILL pm-call
    dup 0< if -22 = if ." not allowed (system server)" else ." no such process" then cr else drop then ;

: prompt  state @ if ." ...> " else ." ymk> " then ;     \ 'ymk> ' normally, '...> ' while a definition is open
: shell-quit  begin prompt query interpret prompt-ok again ;

: main
    ['] shell-emit 'emit !  ['] shell-key 'key !  10 base !
    udict dp !  sys-latest @ latest !  0 state !  0 olen !  0 con-tid !
    ." YMK shell  --  Forth in user mode.  Type 'help' for the commands." cr
    shell-quit ;

4096 BYTES udict
CREATE sys-latest latest-link
