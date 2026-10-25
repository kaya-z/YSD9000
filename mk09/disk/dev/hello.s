; hello.s - a program in assembler for MK09: puts("hello from MK09") through libmk
;   as -o /hello.o /dev/hello.s
;   ld -T /lib/mod.ld -f mx -s 600 -o /hello /lib/crt0app.o /hello.o /lib/libmk.a /lib/rt.o /lib/rts.o
;   /hello          (or: source /dev/hello.sh)
        .text
        .global _mk_main
_mk_main:                               ; int mk_main(int argc, char **argv)
        sub   sp,#2                     ; room for the argument of puts
        mov   r2,#msg
        st    r2,[sp]
        call  _puts
        add   sp,#2
        mov   r0,#0
        ret
        .data
msg:    .asciz "hello from MK09 (assembled and linked on MK09)"
