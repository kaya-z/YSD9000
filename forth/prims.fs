\ ============================================================
\ YSD9000_poc  forth/prims.fs
\ Version : 0.1.0
\ Date    : 2026-10-03
\ History :
\   0.1.0  2026-10-03  Initial release.
\   0.1.0  2026-12-25  The combined words of the optimiser of ysd-forth.
\ ============================================================
\ ===========================================================================
\  YSD9000_poc Forth primitives  (machine dependent: written in assembly with CODE)
\  Register model:  sp=data stack  rp=return stack  ip  w  tos(cached top of stack)  [forth.inc]
\ ===========================================================================

\ ---- inner interpreter support ------------------------------------------
CODE exit       mov ip,[rp]+
                next
END-CODE
CODE lit        st tos,-[sp]
                mov tos,[ip]+
                next
END-CODE
CODE branch     mov ip,[ip]
                next
END-CODE
CODE 0branch    tst tos,tos
                mov tos,[sp]+
                jne 1f
                mov ip,[ip]
                next
1:              add ip,#2
                next
END-CODE
CODE execute    mov w,tos
                mov tos,[sp]+
                jmp w
END-CODE
CODE (s")       st tos,-[sp]            \ ( -- addr len ) inline counted string
                mov r0,[ip]+
                st ip,-[sp]
                mov tos,r0
                add ip,r0
                add ip,#1
                and ip,#-2
                next
END-CODE

\ ---- stack ---------------------------------------------------------------
CODE dup        st tos,-[sp]
                next
END-CODE
CODE drop       mov tos,[sp]+
                next
END-CODE
CODE swap       xchg tos,[sp]
                next
END-CODE
CODE over       mov r0,[sp]
                st tos,-[sp]
                mov tos,r0
                next
END-CODE
CODE rot        mov r0,tos
                mov tos,[sp+2]
                mov r1,[sp]
                st r1,[sp+2]
                st r0,[sp]
                next
END-CODE
CODE -rot       mov r0,tos
                mov tos,[sp]
                mov r1,[sp+2]
                st r1,[sp]
                st r0,[sp+2]
                next
END-CODE
CODE nip        add sp,#2
                next
END-CODE
CODE tuck       mov r0,[sp]
                st tos,[sp]
                st r0,-[sp]
                next
END-CODE
CODE ?dup       tst tos,tos
                jeq 1f
                st tos,-[sp]
1:              next
END-CODE
CODE 2dup       mov r0,[sp]
                st tos,-[sp]
                st r0,-[sp]
                next
END-CODE
CODE 2drop      add sp,#2
                mov tos,[sp]+
                next
END-CODE
CODE 2swap      mov r0,[sp]
                mov r1,[sp+2]
                mov r2,[sp+4]
                st r2,[sp]
                st tos,[sp+2]
                st r0,[sp+4]
                mov tos,r1
                next
END-CODE
CODE 2over      mov r0,[sp+4]
                mov r1,[sp+2]
                st tos,-[sp]
                st r0,-[sp]
                mov tos,r1
                next
END-CODE
CODE >r         st tos,-[rp]
                mov tos,[sp]+
                next
END-CODE
CODE r>         st tos,-[sp]
                mov tos,[rp]+
                next
END-CODE
CODE r@         st tos,-[sp]
                mov tos,[rp]
                next
END-CODE
CODE 2>r        mov r0,[sp]+
                st r0,-[rp]
                st tos,-[rp]
                mov tos,[sp]+
                next
END-CODE
CODE 2r>        st tos,-[sp]
                mov r0,[rp]+
                mov r1,[rp]+
                st r1,-[sp]
                mov tos,r0
                next
END-CODE
CODE pick       shl tos,#1
                add tos,sp
                mov tos,[tos]
                next
END-CODE
CODE sp@        st tos,-[sp]
                mov tos,sp
                next
END-CODE
CODE sp!        mov sp,tos
                mov tos,[sp]+
                next
END-CODE
CODE rp@        st tos,-[sp]
                mov tos,rp
                next
END-CODE
CODE rp!        mov rp,tos
                mov tos,[sp]+
                next
END-CODE

\ ---- arithmetic -------------------------------------------------------------
CODE +          add tos,[sp]+
                next
END-CODE
CODE -          neg tos
                add tos,[sp]+
                next
END-CODE
CODE *          mov r0,[sp]+
                mul tos,r0
                next
END-CODE
CODE /mod       mov r0,[sp]+
                mov r1,r0
                mod r1,tos
                div r0,tos
                st r1,-[sp]
                mov tos,r0
                next
END-CODE
CODE /          mov r0,[sp]+
                div r0,tos
                mov tos,r0
                next
END-CODE
CODE mod        mov r0,[sp]+
                mod r0,tos
                mov tos,r0
                next
END-CODE
CODE u/mod      mov r0,[sp]+
                mov r1,r0
                modu r1,tos
                divu r0,tos
                st r1,-[sp]
                mov tos,r0
                next
END-CODE
CODE um*        mov r0,[sp]
                mov r1,r0
                mulhu r1,tos
                mul r0,tos
                st r0,[sp]
                mov tos,r1
                next
END-CODE
CODE um/mod     mov r0,[sp]+            \ ( ud-lo ud-hi u -- urem uquot )
                mov r1,[sp]
                mov r2,#16
1:              shl r1,#1
                rcl r0
                jcs 2f
                cmp r0,tos
                jlo 3f
2:              sub r0,tos
                or r1,#1
3:              dec r2
                jne 1b
                st r0,[sp]
                mov tos,r1
                next
END-CODE
CODE negate     neg tos
                next
END-CODE
CODE abs        tst tos,tos
                jpl 1f
                neg tos
1:              next
END-CODE
CODE min        mov r0,[sp]+
                cmp r0,tos
                jge 1f
                mov tos,r0
1:              next
END-CODE
CODE max        mov r0,[sp]+
                cmp r0,tos
                jle 1f
                mov tos,r0
1:              next
END-CODE
CODE 1+         inc tos
                next
END-CODE
CODE 1-         dec tos
                next
END-CODE
CODE 2+         add tos,#2
                next
END-CODE
CODE 2-         sub tos,#2
                next
END-CODE
CODE 2*         shl tos,#1
                next
END-CODE
CODE 2/         sar tos,#1
                next
END-CODE
CODE lshift     mov r0,[sp]+
                shl r0,tos
                mov tos,r0
                next
END-CODE
CODE rshift     mov r0,[sp]+
                shr r0,tos
                mov tos,r0
                next
END-CODE
CODE and        and tos,[sp]+
                next
END-CODE
CODE or         or tos,[sp]+
                next
END-CODE
CODE xor        xor tos,[sp]+
                next
END-CODE
CODE invert     not tos
                next
END-CODE
CODE swab       swab tos
                next
END-CODE

\ ---- comparison ------------------------------------------------------------
CODE =          cmp tos,[sp]+
                seteq tos
                neg tos
                next
END-CODE
CODE <>         cmp tos,[sp]+
                setne tos
                neg tos
                next
END-CODE
CODE <          mov r0,[sp]+
                cmp r0,tos
                setlt tos
                neg tos
                next
END-CODE
CODE >          mov r0,[sp]+
                cmp r0,tos
                setgt tos
                neg tos
                next
END-CODE
CODE u<         mov r0,[sp]+
                cmp r0,tos
                setlo tos
                neg tos
                next
END-CODE
CODE u>         mov r0,[sp]+
                cmp r0,tos
                sethi tos
                neg tos
                next
END-CODE
CODE 0=         tst tos,tos
                seteq tos
                neg tos
                next
END-CODE
CODE 0<>        tst tos,tos
                setne tos
                neg tos
                next
END-CODE
CODE 0<         tst tos,tos
                setmi tos
                neg tos
                next
END-CODE
CODE 0>         tst tos,tos
                setgt tos
                neg tos
                next
END-CODE

\ ---- memory ----------------------------------------------------------------
CODE @          mov tos,[tos]
                next
END-CODE
CODE c@         ldb tos,[tos]
                next
END-CODE
CODE !          mov r0,[sp]+
                st r0,[tos]
                mov tos,[sp]+
                next
END-CODE
CODE c!         mov r0,[sp]+
                stb r0,[tos]
                mov tos,[sp]+
                next
END-CODE
CODE +!         mov r0,[sp]+
                mov r1,[tos]
                add r1,r0
                st r1,[tos]
                mov tos,[sp]+
                next
END-CODE
CODE 2@         mov r0,[tos+2]
                st r0,-[sp]
                mov tos,[tos]
                next
END-CODE
CODE 2!         mov r0,[sp]+
                mov r1,[sp]+
                st r0,[tos]
                st r1,[tos+2]
                mov tos,[sp]+
                next
END-CODE
CODE cmove      mov r1,[sp]+            \ ( src dst n -- )
                mov r2,[sp]+
                tst tos,tos
                jeq 2f
1:              ldb r0,[r2]+
                stb r0,[r1]+
                dec tos
                jne 1b
2:              mov tos,[sp]+
                next
END-CODE
CODE cmove>     mov r1,[sp]+            \ ( src dst n -- ) copy from the end
                mov r2,[sp]+
                tst tos,tos
                jeq 2f
                add r1,tos
                add r2,tos
1:              ldb r0,-[r2]
                stb r0,-[r1]
                dec tos
                jne 1b
2:              mov tos,[sp]+
                next
END-CODE
CODE fill       mov r1,[sp]+            \ ( addr n c -- )
                mov r2,[sp]+
                tst r1,r1
                jeq 2f
1:              stb tos,[r2]+
                dec r1
                jne 1b
2:              mov tos,[sp]+
                next
END-CODE

\ ---- loops -------------------------------------------------------------------
CODE (do)       mov r0,[sp]+            \ ( limit start -- ) R: limit adj
                mov r1,tos
                sub r1,r0
                add r1,#0x8000
                st r0,-[rp]
                st r1,-[rp]
                mov tos,[sp]+
                next
END-CODE
CODE (?do)      mov r0,[sp]+
                cmp tos,r0
                jne 1f
                mov tos,[sp]+
                mov ip,[ip]
                next
1:              mov r1,tos
                sub r1,r0
                add r1,#0x8000
                st r0,-[rp]
                st r1,-[rp]
                mov tos,[sp]+
                add ip,#2
                next
END-CODE
CODE (loop)     mov r0,[rp]
                add r0,#1
                jvs 1f
                st r0,[rp]
                mov ip,[ip]
                next
1:              add rp,#4
                add ip,#2
                next
END-CODE
CODE (+loop)    mov r0,[rp]
                add r0,tos
                mov tos,[sp]+
                jvs 1f
                st r0,[rp]
                mov ip,[ip]
                next
1:              add rp,#4
                add ip,#2
                next
END-CODE
CODE unloop     add rp,#4
                next
END-CODE
CODE i          st tos,-[sp]
                mov tos,[rp]
                add tos,[rp+2]
                add tos,#0x8000
                next
END-CODE
CODE j          st tos,-[sp]
                mov tos,[rp+4]
                add tos,[rp+6]
                add tos,#0x8000
                next
END-CODE
CODE (of)       cmp tos,[sp]            \ ( x y -- x | )  equal: drop both, fall through
                jne 1f
                add sp,#2
                mov tos,[sp]+
                add ip,#2
                next
1:              mov tos,[sp]+
                mov ip,[ip]
                next
END-CODE

\ ---- combined words ------------------------------------------------------------
\ ysd-forth (-O1, -O2) puts these in the place of frequent sequences; a program does not use them by name.  No headers: they are not in the dictionary.
noheaders
CODE (~+)       add tos,[ip]+           \ n +
                next
END-CODE
CODE (~and)     and tos,[ip]+           \ n and
                next
END-CODE
CODE (~or)      or tos,[ip]+            \ n or
                next
END-CODE
CODE (~=)       cmp tos,[ip]+           \ n =
                seteq tos
                neg tos
                next
END-CODE
CODE (~v@)      st tos,-[sp]            \ addr @
                mov tos,[ip]+
                mov tos,[tos]
                next
END-CODE
CODE (~v!)      mov r0,[ip]+            \ addr !
                st tos,[r0]
                mov tos,[sp]+
                next
END-CODE
CODE (~+@)      add tos,[ip]+           \ n + @
                mov tos,[tos]
                next
END-CODE
CODE (~+c@)     add tos,[ip]+           \ n + c@
                ldb tos,[tos]
                next
END-CODE
CODE (~+!)      add tos,[ip]+           \ n + !
                mov r0,[sp]+
                st r0,[tos]
                mov tos,[sp]+
                next
END-CODE
CODE (~2*+)     shl tos,#1              \ 2* +
                add tos,[sp]+
                next
END-CODE
CODE (~0=if)    tst tos,tos             \ 0= if
                mov tos,[sp]+
                jeq 1f
                mov ip,[ip]
                next
1:              add ip,#2
                next
END-CODE
CODE (~=if)     cmp tos,[sp]+           \ = if
                mov tos,[sp]+
                jeq 1f
                mov ip,[ip]
                next
1:              add ip,#2
                next
END-CODE
CODE (~n=if)    cmp tos,[ip]+           \ n = if
                mov tos,[sp]+
                jeq 1f
                mov ip,[ip]
                next
1:              add ip,#2
                next
END-CODE
CODE (~andif)   and tos,[ip]+           \ n and if
                mov tos,[sp]+
                jne 1f
                mov ip,[ip]
                next
1:              add ip,#2
                next
END-CODE
headers
