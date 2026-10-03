\ ============================================================
\ YSD9000_poc  os/user/conclient.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\ ============================================================
\ Console client words shared by init and the shell: buffered output to the console server, and a blocking key.
\ (needs ulib.fs and svc.fs)
\ ---- console client --------------------------------------------------------------------
VARIABLE con-tid
6 BYTES obuf
VARIABLE olen

: con-call ( tag w1 w2 w3 -- status tag w1 w2 w3 )
    con-tid @ 0= if begin SVC_CONSOLE getsvc dup con-tid ! until then
    con-tid @ call ;
: pack     ( lo hi -- w )  8 lshift or ;
: obuf@    ( i -- w )      dup obuf + c@ swap 1+ obuf + c@ pack ;
: flush    ( -- )
    olen @ if
        olen @ 8 lshift CON_WRITE or  0 obuf@  2 obuf@  4 obuf@  con-call 4drop drop
        0 olen !
    then ;
: shell-emit ( c -- )
    dup obuf olen @ + c!  1 olen +!
    10 = olen @ 6 = or if flush then ;
: shell-key  ( -- c )   flush  CON_GETC 0 0 0 con-call drop drop drop nip ;

