# hello.sh - assemble, link and run /dev/hello.s
as -o /hello.o /dev/hello.s
ld -T /lib/mod.ld -f mx -s 600 -o /hello /lib/crt0app.o /hello.o /lib/libmk.a /lib/rt.o /lib/rts.o
/hello
