#!/usr/bin/env python3
"""fatget.py image.img /PATH/FILE [out] - copy a file out of the FAT16 partition of a disk image of MK09 (or list a directory with a trailing /).
As a module: fat_read(image_bytes, '/PATH/FILE') returns the contents (None if the file is not there)."""
import struct, sys


def fat_read(img, path, list_dir=False):
    lba = struct.unpack_from('<I', img, 0x1BE + 8)[0]
    b = lba * 512
    bps, spc, rsvd, nfats, rootents, tot16, _, fatsz = struct.unpack_from('<HBHBHHBH', img, b + 11)
    fat = b + rsvd * bps
    root = fat + nfats * fatsz * bps
    data = root + rootents * 32

    def chain(cl):
        out = []
        while 2 <= cl < 0xFFF8:
            out.append(cl)
            cl = struct.unpack_from('<H', img, fat + cl * 2)[0]
        return out

    def read_dir(raw):
        ents = []
        for i in range(0, len(raw), 32):
            e = raw[i:i + 32]
            if e[0] == 0:
                break
            if e[0] == 0xE5 or e[11] == 0x0F:
                continue
            name = e[:8].decode('latin1').rstrip() + ('.' + e[8:11].decode('latin1').rstrip() if e[8:11].strip() else '')
            ents.append((name, e[11], struct.unpack_from('<H', e, 26)[0], struct.unpack_from('<I', e, 28)[0]))
        return ents

    def clusters(cl):
        return b''.join(img[data + (c - 2) * spc * bps: data + (c - 1) * spc * bps] for c in chain(cl))

    ents = read_dir(img[root:data])
    for p in [p for p in path.split('/') if p]:
        hit = [e for e in ents if e[0].upper() == p.upper()]
        if not hit:
            return None
        name, attr, cl, size = hit[0]
        if attr & 0x10:
            ents = read_dir(clusters(cl))
        else:
            return clusters(cl)[:size]
    return ents if list_dir else None


def main():
    img = open(sys.argv[1], 'rb').read()
    path = sys.argv[2]
    r = fat_read(img, path, list_dir=True)
    if r is None:
        sys.exit('fatget: %s not found' % path)
    if isinstance(r, bytes):
        if len(sys.argv) > 3:
            open(sys.argv[3], 'wb').write(r)
        else:
            sys.stdout.buffer.write(r)
    else:
        for e in r:
            print('%-12s %s %d' % (e[0], 'DIR' if e[1] & 0x10 else '   ', e[3]))


if __name__ == '__main__':
    main()
