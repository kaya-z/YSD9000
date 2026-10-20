#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  tests/mem/gen_mtime.py
# Version : 0.1.0
# Date    : 2026-10-20
# History :
#   0.1.0  2026-10-20  Initial release.
# ============================================================
"""gen_mtime.py > mtime.s: the micro benchmark of the memory timing (docs/MEMTIMING.md).  Each test runs a loop of N turns of 16 times one instruction and prints the CPU clocks
(CYCLO) of the whole loop as `TT HHHH` (test number, 16 bit hex).  The same program runs on ysd-sim and on the RTL with the board's PSRAM path (fpga/sim, soc_ps)."""
N = 100
NN = { 30: 20, 31: 20 }                 # (fewer turns where one turn is long: the counter has 16 bits)
tests = [  # (id, name, body, where the code runs, setup)
    (0,  'loop only',                  '',                       'rom', ''),
    (1,  'add r1,r2 (ROM code)',       'add r1,r2',              'rom', ''),
    (2,  'mov r1,[1000] ROM word',     'mov r1,[0x1000]',        'rom', ''),
    (3,  'mov r1,[8000] BRAM word',    'mov r1,[0x8000]',        'rom', ''),
    (4,  'st  r1,[8000] BRAM word',    'st r1,[0x8000]',         'rom', ''),
    (5,  'ldb r1,[8001] BRAM byte',    'ldb r1,[0x8001]',        'rom', ''),
    (6,  'stb r1,[8001] BRAM byte',    'stb r1,[0x8001]',        'rom', ''),
    (7,  'ldb r1,[FC84] I/O read',     'ldb r1,[0xFC84]',        'rom', ''),
    (8,  'stb r1,[FCC4] I/O write',    'stb r1,[0xFCC4]',        'rom', 'mov r1,#3'),
    (9,  'mov r1,[C000] RAM word',     'mov r1,[0xC000]',        'rom', ''),
    (10, 'st  r1,[C000] RAM word',     'st r1,[0xC000]',         'rom', ''),
    (11, 'ldb r1,[C001] RAM byte',     'ldb r1,[0xC001]',        'rom', ''),
    (12, 'stb r1,[C001] RAM byte',     'stb r1,[0xC001]',        'rom', ''),
    (13, 'add r1,r2 (RAM code)',       'add r1,r2',              'ram', ''),
    (14, 'mov r1,[C000] (RAM code)',   'mov r1,[0xC000]',        'ram', ''),
    (15, 'add r1,[r2] (RAM code, RAM data)', 'add r1,[r2]',      'ram', 'mov r2,#0xC000'),
    (16, 'beq not taken (short)',      'beq 1f\n1:',             'rom', 'mov r1,#1\n        cmp r1,#2'),
    (17, 'bne taken (short)',          'bne 1f\n1:',             'rom', 'mov r1,#1\n        cmp r1,#2'),
    (18, 'bra taken (short)',          'bra 1f\n1:',             'rom', ''),
    (19, 'jmp taken (long)',           'jmp 1f\n1:',             'rom', ''),
    (20, 'jeq not taken (long)',       'jeq 1f\n1:',             'rom', 'mov r1,#1\n        cmp r1,#2'),
    (21, 'call + ret',                 'call .Lsub21',           'rom', 'bra .Lj21\n.Lsub21: ret\n.Lj21:'),
    (22, 'push + pop (st -[sp], mov [sp]+)', 'st r1,-[sp]\n        mov r1,[sp]+', 'rom', ''),
    (23, 'shl r1,#3',                  'shl r1,#3',              'rom', ''),
    (24, 'mul r1,r2',                  'mul r1,r2',              'rom', 'mov r1,#123\n        mov r2,#45'),
    (25, 'divu r1,r3',                 'divu r1,r3',             'rom', 'mov r1,#30000\n        mov r3,#7'),
    (26, 'add r1,[r2] ROM data',       'add r1,[r2]',            'rom', 'mov r2,#0x1000'),
    (27, 'mov r1,[r2]+ RAM word',      'mov r1,[r2]+',           'rom', 'mov r2,#0xC000'),
    (28, 'st r1,[r2]+ RAM word',       'st r1,[r2]+',            'rom', 'mov r2,#0xC000'),
    (29, 'ldb r1,[r2]+ RAM byte',      'ldb r1,[r2]+',           'rom', 'mov r2,#0xC000'),
    (30, 'pushm {r8-r10} + popm',      'pushm {r8-r10}\n        popm {r8-r10}', 'rom', ''),
    (31, 'pushm {r8} + popm',          'pushm {r8}\n        popm {r8}', 'rom', ''),
    (32, 'ldb r1,[r2+3] (indexed)',    'ldb r1,[r2+3]',          'rom', 'mov r2,#0xC000'),
    (33, 'add r1,#1000 (imm16)',       'add r1,#1000',           'rom', ''),
    (34, 'cmp r1,#5 (imm4)',           'cmp r1,#5',              'rom', ''),
    (35, 'lea r1,[r2+4]',              'lea r1,[r2+4]',          'rom', 'mov r2,#0xC000'),
    (36, 'ldbs r1,[r2]',               'ldbs r1,[r2]',           'rom', 'mov r2,#0xC000'),
    (37, 'neg r1 (unary)',             'neg r1',                 'rom', ''),
    (38, 'scc: seteq r1',              'seteq r1',               'rom', ''),
    (39, 'xchg r1,[r2]',               'xchg r1,[r2]',           'rom', 'mov r2,#0xC000'),
]
import sys
sel = [int(a) for a in sys.argv[1:]]
if sel: tests = [t for t in tests if t[0] in sel]
out = []
w = out.append
w('; ============================================================\n; YSD9000_poc  tests/mem/mtime.s  (made by gen_mtime.py: do not edit)\n; Version : 0.1.0\n; Date    : 2026-10-20\n; ============================================================')
w('        .text\n        .global _main\n_main:')
w('        mov   r0,#0xA000\n        clr   r2\n.Lmap:  mov   r3,r2\n        or    r3,#16\n        mov   r4,r2\n        add   r4,#0xF0\n        cmp   r2,#8\n        jhs   .Lm2\n        or    r4,#0xA000\n        bra   .Lm3\n.Lm2:   or    r4,#0xC000\n.Lm3:   mapw  r3,r4\n        inc   r2\n        cmp   r2,#12\n        jne   .Lmap')
w('        mov   r3,#0x1C\n        mov   r4,#0xC010\n        mapw  r3,r4              ; page C -> RAM frame 10 (RW)\n        mov   r3,#0x1D\n        mov   r4,#0xE020\n        mapw  r3,r4              ; page D -> RAM frame 20 (RWX)\n        mov   r3,#0x1F\n        mov   r4,#0xC0FF\n        mapw  r3,r4              ; page F: I/O\n        mov   r0,#1\n        mtsr  mmuctl,r0')
w('        mov   sp,#0xBFFE\n        mov   r2,#0xC000\n        mov   r1,#0x1234\n        st    r1,[0xC000]')
for tid, name, body, where, setup in tests:
    if where == 'rom':
        w('; ---- %02d %s' % (tid, name))
        if setup: w('        ' + setup)
        w('        mfsr  r6,cyclo\n        mov   r7,#%d\n.L%d:' % (NN.get(tid, N), tid))
        w('        .rept 16\n        %s\n        .endr' % body if body else '')
        w('        dec   r7\n        bne   .L%d\n        mfsr  r5,cyclo\n        sub   r5,r6\n        mov   r0,#%d\n        call  report' % (tid, tid))
    else:
        w('; ---- %02d %s' % (tid, name))
        if setup: w('        ' + setup)
        w('        mov   r1,#.Lrs%d\n        mov   r2,#0xD000\n        mov   r3,#(.Lre%d-.Lrs%d)/2\n.Lcp%d: mov   r0,[r1]+\n        st    r0,[r2]+\n        dec   r3\n        bne   .Lcp%d' % (tid, tid, tid, tid, tid))
        if setup: w('        ' + setup)
        w('        mov   r5,#0xD000\n        mov   r0,#%d\n        call  r5' % tid)
        w('        bra   .Lnx%d\n        .align 2\n.Lrs%d:' % (tid, tid))
        w('        mov   r4,r0\n        mfsr  r6,cyclo\n        mov   r7,#%d\n.R%d:' % (NN.get(tid, N), tid))
        w('        .rept 16\n        %s\n        .endr' % body)
        w('        dec   r7\n        bne   .R%d\n        mfsr  r5,cyclo\n        sub   r5,r6\n        mov   r0,r4\n        call  report\n        ret\n        .align 2\n.Lre%d:' % (tid, tid))
        w('.Lnx%d:' % tid)
w('        mov   r2,#6\n.Lend:  mov   r3,#0\n.Lend2: dec   r3\n        bne   .Lend2\n        dec   r2\n        bne   .Lend\n        clr   r0\n        ret')    # (the UART sends the last line before the program exits)
w('''; report: r0 = test number (decimal 0..99), r5 = clocks -> "TT HHHH\\n" on the UART
report: mov   r2,r0
        mov   r3,#10
        mov   r1,r2
        divu  r1,r3
        mov   r0,r1
        add   r0,#0x30
        call  putc
        mov   r0,r2
        modu  r0,r3
        add   r0,#0x30
        call  putc
        mov   r0,#0x20
        call  putc
        mov   r3,#12
.Lhx:   mov   r0,r5
        shr   r0,r3
        and   r0,#15
        cmp   r0,#10
        jlo   .Ld
        add   r0,#7
.Ld:    add   r0,#0x30
        call  putc
        sub   r3,#4
        jge   .Lhx
        mov   r0,#10
putc:   ldb   r1,[0xFC84]
        and   r1,#1
        jeq   putc
        stb   r0,[0xFC80]
        ret''')
print('\n'.join(x for x in out if x != ''))
