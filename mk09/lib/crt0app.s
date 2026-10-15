; SPDX-License-Identifier: MIT
; crt0app.s - start of an MK09 program (an MX executable)
;
; The file starts with a 16 byte header (written by tools/mkmx.py, read by PM):
;	+0  'M' 'K'	magic
;	+2  1		version
;	+3  flags	bit 0: reserved
;	+4  load address (big endian)
;	+6  entry address (big endian)
;	+8  reserved
;	+10 size of the bss in bytes (big endian)
;	+12 stack size in bytes (big endian)
;	+14 reserved
; The file is loaded at the load address as it is (header, code, initialised data); PM then puts the bss, the stack
; and the start-up block (arguments) behind it and starts the program at the entry with r2 = address of the start-up block.
        .text
        .global _start
        .fill 16,1,0                     ; the header
_start:
        mov   r8,r2                      ; start-up block
        mov   r5,#___bss_start
        mov   r6,#___bss_end
        clr   r7
1:      cmp   r5,r6
        jhs   2f
        stb   r7,[r5]+
        bra   1b
2:      st    r8,-[sp]
        call  _crt_start                 ; never returns (exit)
3:      bra   3b
