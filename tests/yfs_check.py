#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  tests/yfs_check.py
# Version : 0.1.0
# Date    : 2026-10-18
# History :
#   0.1.0  2026-10-18  Initial release.
# ============================================================
# Consistency check of a YFS version 2 volume in a card image (docs/FS.md): the superblock, the bitmap, every directory entry,
# every extent (inside the volume, no two overlap, marked in the bitmap) and no sector marked that nobody owns.
#   yfs_check.py IMAGE [--expect /path=text]... [--list]
# Exit status 0 = consistent.  An OS disk (a "YOS1" boot block) is found through its volume fields (+64 LBA, +68 sectors).
import struct, sys

def main():
    args = sys.argv[1:]
    if not args: sys.exit(__doc__)
    img = open(args[0], 'rb').read()
    expect = {}
    lst = False
    i = 1
    while i < len(args):
        if args[i] == '--expect': k, v = args[i + 1].split('=', 1); expect[k] = v.encode().decode('unicode_escape').encode('latin1'); i += 2
        elif args[i] == '--list': lst = True; i += 1
        else: sys.exit('bad argument ' + args[i])
    base = 0
    if img[:4] == b'YOS1':
        base = struct.unpack_from('<HH', img, 64)[0] | (struct.unpack_from('<HH', img, 64)[1] << 16)
    def sector(rel): return img[(base + rel) * 512:(base + rel + 1) * 512]
    sb = sector(0)
    errs = []
    def err(m): errs.append(m)
    if sb[:4] != b'YFS1': sys.exit('no YFS volume')
    ver, = struct.unpack_from('<H', sb, 4)
    total = struct.unpack_from('<I', sb, 8)[0]
    root_start = struct.unpack_from('<I', sb, 12)[0]
    root_secs, = struct.unpack_from('<H', sb, 16)
    if ver != 2: sys.exit('version %d (only version 2 has a bitmap)' % ver)
    bm_start = struct.unpack_from('<I', sb, 20)[0]
    bm_secs, = struct.unpack_from('<H', sb, 24)
    if (base + total) * 512 > len(img): err('volume extends past the image (%d sectors, image has %d)' % (base + total, len(img) // 512))
    bm = b''.join(sector(bm_start + k) for k in range(bm_secs))
    def bit(n): return (bm[n >> 3] >> (n & 7)) & 1
    owner = {}
    def claim(start, n, what):
        if start + n > total or start < 0: err('%s: extent %d+%d outside the volume' % (what, start, n)); return
        for s in range(start, start + n):
            if s in owner: err('%s: sector %d also owned by %s' % (what, s, owner[s]))
            else: owner[s] = what
            if not bit(s): err('%s: sector %d is in use but free in the bitmap' % (what, s))
    claim(0, 1, 'superblock'); claim(bm_start, bm_secs, 'bitmap'); claim(root_start, root_secs, 'root')
    files = {}
    def walk(path, start, nsec, size, root):
        nbytes = nsec * 512 if root else size
        if not root and size > nsec * 512: err('%s: size %d > %d allocated sectors' % (path, size, nsec))
        names = set()
        end_seen = False
        for off in range(0, nbytes, 32):
            e = sector(start + off // 512)[off % 512:off % 512 + 32]
            typ, flags = struct.unpack_from('<HH', e, 16)
            if typ == 0:
                if not any(e): end_seen = True;
                if not root and off < size: err('%s: terminator inside the directory at %d' % (path, off))
                break
            if end_seen: err('%s: entry after the terminator' % path)
            if typ == 3:
                if any(e[:16]) : err('%s: deleted slot %d has a name' % (path, off // 32))
                continue
            name = e[:16].split(b'\0')[0].decode('latin1')
            if not name or '/' in name or len(e[:16].split(b'\0')[0]) > 15: err('%s: bad name %r' % (path, name))
            if name in names: err('%s: duplicate %s' % (path, name))
            names.add(name)
            st = struct.unpack_from('<I', e, 20)[0]; sz = struct.unpack_from('<I', e, 24)[0]; al, = struct.unpack_from('<H', e, 30)
            p = path.rstrip('/') + '/' + name
            if al < (sz + 511) // 512 and typ == 1: err('%s: %d allocated sectors for %d bytes' % (p, al, sz))
            if al: claim(st, al, p)
            elif sz: err('%s: size %d but nothing allocated' % (p, sz))
            if typ == 2:
                if al < 1: err('%s: directory without a sector' % p)
                else: walk(p, st, al, sz, False)
            elif typ == 1:
                files[p] = (st, sz)
            else: err('%s: bad type %d' % (p, typ))
    walk('', root_start, root_secs, 0, True)
    for s in range(total):
        if bit(s) and s not in owner: err('sector %d marked used but owned by nothing' % s)
    for s in range(total, bm_secs * 4096):
        if not bit(s): err('bit %d past the end of the volume is free' % s)
    for p, want in expect.items():
        if p not in files: err('%s is missing' % p); continue
        st, sz = files[p]
        data = b''.join(sector(st + k) for k in range((sz + 511) // 512))[:sz]
        if data != want: err('%s: content %r, expected %r' % (p, data[:40], want))
    if lst:
        for p in sorted(files): print(p, files[p][1])
    used = sum(1 for s in range(total) if bit(s))
    if errs:
        print('yfs_check: %d error(s)' % len(errs))
        for m in errs[:20]: print('  ' + m)
        sys.exit(1)
    print('yfs_check: OK (%d sectors, %d used, %d files)' % (total, used, len(files)))

main()
