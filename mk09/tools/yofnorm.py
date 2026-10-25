#!/usr/bin/env python3
"""yofnorm.py - a canonical text form of a YOF1 object (symbols and relocations sorted), to compare the objects of two assemblers."""
import struct, sys

def norm(path):
    d = open(path, 'rb').read()
    assert d[:4] == b'YOF1', 'not a YOF1 object'
    nsec, nsym, nrel, strsz = struct.unpack_from('<4I', d, 4)
    pos = 20
    secs = []
    for _ in range(nsec):
        soff, fl, al, size = struct.unpack_from('<4I', d, pos); pos += 16
        data = b''
        if not fl & 4:
            data = d[pos:pos + size]; pos += size
        secs.append((soff, fl, al, size, data))
    syms = []
    for _ in range(nsym):
        yoff, sect, val, bind, size = struct.unpack_from('<IiIII', d, pos); pos += 20
        syms.append((yoff, sect, val, bind, size))
    rels = []
    for _ in range(nrel):
        sect, off, typ, sym, add = struct.unpack_from('<iIIii', d, pos); pos += 20
        rels.append((sect, off, typ, sym, add))
    strs = d[pos:pos + strsz]
    def name(o): return strs[o:strs.index(b'\0', o)].decode()
    out = []
    for i, (soff, fl, al, size, data) in enumerate(secs):
        out.append('section %d %s flags=%d align=%d size=%d' % (i, name(soff), fl, al, size))
        for j in range(0, len(data), 16):
            out.append('  %04x %s' % (j, data[j:j + 16].hex()))
    sl = sorted('sym %s sect=%d val=%d bind=%d size=%d' % (name(y[0]), y[1], y[2], y[3], y[4]) for y in syms)
    rl = sorted('rel sect=%d off=%d type=%d sym=%s(sect=%d) add=%d' % (r[0], r[1], r[2], name(syms[r[3]][0]), syms[r[3]][1], r[4]) for r in rels)
    return '\n'.join(out + sl + rl)

if __name__ == '__main__':
    print(norm(sys.argv[1]))
