; t2.s - calls a routine from an archive
        .text
        .global _start
        .extern twice
_start: mov   r0,#21
        call  twice
        halt
