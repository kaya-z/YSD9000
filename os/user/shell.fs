\ ============================================================
\ YSD9000_poc  os/user/shell.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-10-04  Prompt (sora> ).
\   0.1.0  2026-10-04  progs = ls /rom (file system server).
\   0.1.0  2026-10-04  free command.
\   0.1.0  2026-10-04  run/kill/ps/shutdown through the process server.
\   0.1.0  2026-10-03  Console client moved to conclient.fs; new banner.
\   0.1.0  2026-10-03  ls, cat, run from the SD card; ps shows (sd).
\   0.1.0  2026-10-18  cd, pwd (the shell keeps the current directory), mkdir, rmdir, rm, mv, cp, write, append, df: YFS version 2 can be written.
\ ============================================================
\ ===========================================================================
\  SORA shell: an interactive Forth running in user mode; talks to the console server by IPC.
\  Commands:  ps  progs  run <name>  ls cat cd pwd mkdir rmdir rm mv cp write append df  uptime  sleep  kill  shutdown  reboot  help   (+ the whole Forth)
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
: req! ( off_lo off_hi buf len arg -- )
    fsreq 10 + !  fsreq 8 + !  fsreq 6 + !  fsreq 4 + !  fsreq 2+ ! ;

\ ---- the current directory: the shell keeps it (the file system server has none) and turns every path into an absolute one ----
64 BYTES cwdb  VARIABLE cwdl    \ the current directory, no trailing slash ("" = the root)
64 BYTES npath  VARIABLE nlen   \ a path being normalised
VARIABLE sa  VARIABLE cs
64 BYTES tokbuf
96 BYTES spath
96 BYTES dpath
: token ( -- caddr )            \ the next blank-delimited word of the line, up to 63 characters (word stops at 31)
    begin more? if cur-char 33 u< else 0 then while 1 >in +! repeat
    0 tokbuf c!
    begin more? if cur-char 32 > else 0 then while
        tokbuf c@ dup 63 < if dup 1+ tokbuf c!  tokbuf 1+ + cur-char swap c! else drop then
        1 >in +!
    repeat tokbuf ;
: rest ( -- addr len )          \ what is left of the line (after the blanks)
    begin more? if cur-char 33 u< else 0 then while 1 >in +! repeat
    tib >in @ +  tib-len @ >in @ -  tib-len @ >in ! ;
: n-put ( c -- )  npath nlen @ + c!  1 nlen +! ;
: n-pop ( -- )                  \ drop the last component
    begin nlen @ 0> while  -1 nlen +!  npath nlen @ + c@ 47 = if exit then  repeat ;
: n-comp ( addr len -- )        \ one component: "." and ".." are handled here
    dup 0= if 2drop exit then
    over c@ 46 = if
        dup 1 = if 2drop exit then
        dup 2 = if over 1+ c@ 46 = if 2drop n-pop exit then then
    then
    nlen @ over + 62 > if 2drop exit then
    47 n-put  0 do dup i + c@ n-put loop drop ;
: n-scan ( addr len -- )
    swap sa !  0 cs !
    dup 0 ?do
        sa @ i + c@ 47 = if sa @ cs @ + i cs @ - n-comp  i 1+ cs ! then
    loop
    sa @ cs @ + swap cs @ - n-comp ;
: out-path ( -- )               \ npath -> fpath (NUL terminated), the path of the request
    nlen @ 0= if 47 fpath c!  0 fpath 1+ c!
    else npath fpath nlen @ cmove  0 fpath nlen @ + c! then
    fpath fsreq ! ;
: resolve ( caddr -- )          \ a path as typed (relative to the current directory, with . and ..) -> an absolute path in fpath
    count over c@ 47 = if 0 nlen ! else cwdb npath cwdl @ cmove  cwdl @ nlen ! then
    n-scan out-path ;
: set-path ( caddr -- )  resolve ;
: cwd-path ( -- )  cwdb npath cwdl @ cmove  cwdl @ nlen !  out-path ;
: fs-err ( tag -- )
    case
        -10 of ." no such file or directory" endof
        -11 of ." not a directory" endof
        -12 of ." I/O error (no card?)" endof
        -13 of ." no YFS file system" endof
        -14 of ." too big" endof
        -15 of ." already exists" endof
        -16 of ." no space left" endof
        -17 of ." read only (this card cannot be written)" endof
        -18 of ." directory not empty" endof
        -19 of ." invalid argument" endof
        ." error " dup .
    endcase cr ;
: f-stat ( -- tag )  0 0 0 0 0 req!  FS_STAT fs-op ;       \ fr1 fr2 = size, fr3 = type (1 file, 2 directory)
: f-ok ( tag -- )  dup 0< if fs-err else drop then ;
: .ent ( -- )                   \ print the directory entry in fent
    16 0 do fent i + c@ ?dup if emit else leave then loop
    fent 16 + @ 2 = if ."   <dir>" else space fent 24 + @ u. then ;
: ls ( "path" -- )
    token dup c@ if resolve else drop cwd-path then
    0 li !
    begin  0 0 fent 32 li @ req!  FS_READDIR fs-op  dup 0=
    while  drop .ent cr  1 li +!
    repeat
    dup 1 = if drop else fs-err then ;
: rom-path  47 fpath c!  114 fpath 1+ c!  111 fpath 2 + c!  109 fpath 3 + c!  0 fpath 4 + c!  fpath fsreq ! ;     \ "/rom"
: progs    ( -- )               \ the ROM program archive, served by the file system server as /rom
    rom-path  0 li !
    begin  0 0 fent 32 li @ req!  FS_READDIR fs-op  dup 0=
    while  drop  li @ . 16 0 do fent i + c@ ?dup if emit else leave then loop cr  1 li +!
    repeat  dup 1 = if drop else ." error " . cr then ;
: cat ( "path" -- )             \ type a file of the card (first 64 KB)
    token dup c@ 0= if drop ." usage: cat <path>" cr exit then
    resolve  0 li !
    begin  li @ 0 fdata 64 0 req!  FS_READ fs-op  dup 0>
    while  dup >r  0 do fdata i + c@ emit loop  r> li +!
    repeat
    0< if ." cannot read" cr then ;
: cd ( "dir" -- )
    token dup c@ 0= if drop 0 cwdl ! exit then
    resolve f-stat dup 0< if fs-err exit then drop
    fr3 @ 2 <> if ." not a directory" cr exit then
    npath cwdb nlen @ cmove  nlen @ cwdl ! ;
: pwd ( -- )  cwdl @ 0= if 47 emit else cwdb cwdl @ type then cr ;

\ ---- changing the card (YFS version 2 on a YSD8003A) ----------------------------------------------
: new-file ( -- tag )  0 0 0 0 1 req!  FS_CREATE fs-op ;       \ the path is in fsreq already
: mkdir ( "dir" -- )
    token dup c@ 0= if drop ." usage: mkdir <dir>" cr exit then
    resolve  0 0 0 0 2 req!  FS_CREATE fs-op f-ok ;
: rm ( "file" -- )
    token dup c@ 0= if drop ." usage: rm <file>" cr exit then
    resolve f-stat dup 0< if fs-err exit then drop
    fr3 @ 2 = if ." is a directory (use rmdir)" cr exit then
    0 0 0 0 0 req!  FS_UNLINK fs-op f-ok ;
: rmdir ( "dir" -- )
    token dup c@ 0= if drop ." usage: rmdir <dir>" cr exit then
    resolve f-stat dup 0< if fs-err exit then drop
    fr3 @ 2 <> if ." not a directory" cr exit then
    0 0 0 0 0 req!  FS_UNLINK fs-op f-ok ;
84 BYTES wline  VARIABLE wlen
: put-text ( addr len -- )      \ the text and a newline at the end of the file (fsreq), which is created if it is missing
    dup >r wline swap cmove  10 wline r@ + c!  r> 1+ wlen !
    new-file dup -15 = if drop else dup 0< if fs-err exit then drop then
    f-stat dup 0< if fs-err exit then drop
    fr1 @ fr2 @ wline wlen @ 0 req!  FS_WRITE fs-op f-ok ;
: write ( "path" text -- )      \ the file gets the text (and a newline)
    token dup c@ 0= if drop ." usage: write <path> <text>" cr exit then
    resolve  new-file drop  0 0 0 0 0 req!  FS_TRUNC fs-op drop
    rest put-text ;
: append ( "path" text -- )     \ the text (and a newline) is added to the file
    token dup c@ 0= if drop ." usage: append <path> <text>" cr exit then
    resolve  rest put-text ;
VARIABLE bp  VARIABLE p1  VARIABLE p2
: base-of ( addr -- addr' )     \ the last component of a NUL-terminated path
    dup bp !  begin dup c@ while dup c@ 47 = if dup 1+ bp ! then 1+ repeat drop bp @ ;
: dest-fix ( -- )               \ if dpath is a directory, the destination is dpath/<name of spath>
    dpath fsreq !  f-stat 0< if exit then
    fr3 @ 2 <> if exit then
    dpath begin dup c@ while 1+ repeat  p1 !
    p1 @ dpath - 1 > if 47 p1 @ c!  1 p1 +! then
    spath base-of p2 !
    begin p2 @ c@ while  p2 @ c@ p1 @ c!  1 p1 +!  1 p2 +! repeat
    0 p1 @ c! ;
: two-paths ( -- ok )           \ "src" "dst" -> spath, dpath
    token dup c@ 0= if drop false exit then  resolve fpath spath 64 cmove
    token dup c@ 0= if drop false exit then  resolve fpath dpath 64 cmove
    true ;
: mv ( "src" "dst" -- )
    two-paths 0= if ." usage: mv <src> <dst>" cr exit then
    dest-fix
    spath fsreq !  0 0 dpath 0 0 req!  FS_RENAME fs-op f-ok ;
512 BYTES cpbuf  VARIABLE ofl  VARIABLE ofh
: ofs+ ( n -- )  ofl @ + dup ofl @ u< if 1 ofh +! then ofl ! ;      \ the 32-bit file offset (ofl ofh) grows by n
: cp ( "src" "dst" -- )
    two-paths 0= if ." usage: cp <src> <dst>" cr exit then
    spath fsreq !  f-stat dup 0< if fs-err exit then drop
    fr3 @ 1 <> if ." not a file" cr exit then
    dest-fix
    dpath fsreq !  new-file dup -15 = if drop else dup 0< if fs-err exit then drop then
    dpath fsreq !  0 0 0 0 0 req!  FS_TRUNC fs-op dup 0< if fs-err exit then drop
    0 ofl !  0 ofh !
    begin
        spath fsreq !  ofl @ ofh @ cpbuf 512 0 req!  FS_READ fs-op
        dup 0> while
        >r  dpath fsreq !  ofl @ ofh @ cpbuf r@ 0 req!  FS_WRITE fs-op
        dup r@ <> if drop r> drop ." write error" cr exit then drop
        r> ofs+
    repeat
    f-ok ;
12 BYTES fstat
: df ( -- )                     \ the volume: sectors (512 bytes), free sectors, writable?
    0 0 fstat 12 0 req!  FS_STATFS fs-op dup 0< if fs-err exit then drop
    ." sectors: " fstat @ u. fstat 2+ @ ?dup if ." (+" . ." x 65536) " then
    ." free: " fstat 4 + @ u. fstat 6 + @ ?dup if ." (+" . ." x 65536) " then
    fstat 8 + @ if ." writable" else ." read only" then
    ."  YFS v" fstat 10 + @ . cr ;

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
: has/ ( caddr -- f )  dup c@ 0 ?do dup 1+ i + c@ 47 = if drop true unloop exit then loop drop false ;
: run        ( "name" -- )      \ a ROM program by name, or a path on the SD card (/bin/<name>, or relative to the current directory); waits for it to end
    token dup c@ 0= if drop ." usage: run <program | path>" cr exit then
    dup has/ if resolve fpath pmreq ! else pm-name! then
    1 0 0 pm-req!  PM_RUN pm-call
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
    ." commands: ps  progs  run <prog|path>  free  uptime  kill  words  shutdown  reboot" cr
    ." files: ls [dir]  cat <file>  cd [dir]  pwd  mkdir <dir>  rmdir <dir>  rm <file>  mv <from> <to>  cp <from> <to>" cr
    ." write <file> <text>  append <file> <text>  df" cr
    ." plus standard Forth: 1 2 + .   : sq dup * ;   5 sq .   see 'words'" cr ;
: kill     ( tid -- )          \ only applications started through the process server
    0 0 rot pm-req!  PM_KILL pm-call
    dup 0< if -22 = if ." not allowed (system server)" else ." no such process" then cr else drop then ;

: prompt  state @ if ." ...> " else ." sora> " then ;     \ 'sora> ' normally, '...> ' while a definition is open
: shell-quit  begin prompt query interpret prompt-ok again ;

: main
    ['] shell-emit 'emit !  ['] shell-key 'key !  10 base !
    udict dp !  sys-latest @ latest !  0 state !  0 olen !  0 con-tid !
    ." SORA shell  --  Forth in user mode.  Type 'help' for the commands." cr
    shell-quit ;

4096 BYTES udict
CREATE sys-latest latest-link
