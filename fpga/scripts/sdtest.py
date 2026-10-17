#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  fpga/scripts/sdtest.py
# Version : 0.1.0
# Date    : 2026-10-17
# History :
#   0.1.0  2026-10-17  Initial release.
# ============================================================
"""sdtest.py fuzix|mk09 [--no-program] [--reload] [--bit FILE]: write test of the YSD8003A on the Tang Nano 9K, with a SCRATCH SD card in the slot.

The card must hold the image of the OS that is tested (the OS boots from it):
    FUZIX:  build/fuzix/fuzix.img     MK09:  mk09/build/mk09.img          (sudo dd if=IMAGE of=/dev/sdX bs=1M conv=fsync)
The bitstream is the normal one (`make fpga-bit`: the YSD8003A writes to the card).  Use a scratch card.
Steps: (1) program the FPGA (SRAM only) -> the OS boots from the card;  (2) create files, a directory, a copy and a big file on the card, sync;
(3) program the FPGA again (= a reset: the OS boots again from the card);  (4) read everything back and compare.  Exit code 0 when all hold."""
import os, re, select, subprocess, sys, termios, time, tty

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.argv, _argv = ['x'], sys.argv
exec(open(os.path.join(HERE, 'uartboot.py')).read().split('def main')[0])      # find_port()
sys.argv = _argv

OS = {
    'fuzix': dict(prompt=r'\n# $', mount='/mnt', pace=0.010, ready=r'init: /mnt is the SD card \(read-write\)',
                  write=['echo hello-fuzix > /mnt/f.txt', 'mkdir /mnt/dir', 'cp /mnt/doc/README /mnt/dir/r2', 'cat /bin/sh > /mnt/big', 'sync', 'ls /mnt /mnt/dir'],
                  read=['cat /mnt/f.txt', 'cat /mnt/dir/r2', 'wc -c /bin/sh /mnt/big', 'cat /mnt/big | wc -c', 'ls /mnt'],
                  checks=[('hello-fuzix', 'cat /mnt/f.txt'), ('file system of the SD card', 'cat /mnt/dir/r2'),
                          ('f.txt', 'ls /mnt'), ('dir', 'ls /mnt')]),
    'mk09': dict(prompt=r'\n/[A-Z0-9_./]*> $', mount='/', pace=0.03, ready=r'FAT16 mounted',
                 write=['echo hello-mk09 >/w.txt', 'mkdir /d', 'cp /w.txt /d/c.txt', 'cp /bin/sh.mx /big.mx', 'wc /bin/sh.mx', 'wc /big.mx', 'ls /', 'shutdown'],
                 read=['cat /w.txt', 'cat /d/c.txt', 'wc /bin/sh.mx', 'wc /big.mx', 'ls /'],
                 checks=[('hello-mk09', 'cat /w.txt'), ('hello-mk09', 'cat /d/c.txt'), ('W.TXT', 'ls /'), ('BIG.MX', 'ls /')]),
}

RELOAD = False                                          # --reload: the design is in the flash; "programming" is a reload from it (the real power-on path)

def program(bit):
    cmd = ['openFPGALoader', '-b', 'tangnano9k', '-r'] if RELOAD else ['openFPGALoader', '-b', 'tangnano9k', bit]
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if r.returncode:
        sys.exit('openFPGALoader failed:\n' + r.stdout.decode(errors='replace')[-400:])

class Port:
    def __init__(self):
        for _ in range(60):
            try:
                self.fd = os.open(find_port(), os.O_RDWR | os.O_NOCTTY); break
            except OSError:
                time.sleep(0.5)
        else:
            sys.exit('no serial port')
        tty.setraw(self.fd)
        a = termios.tcgetattr(self.fd)
        a[4] = a[5] = termios.B115200
        a[2] = (a[2] & ~(termios.CSIZE | termios.PARENB | termios.CSTOPB | termios.CRTSCTS)) | termios.CS8 | termios.CLOCAL | termios.CREAD
        termios.tcsetattr(self.fd, termios.TCSANOW, a)
        self.buf = ''
    def read_until(self, pat, timeout):
        """read until the regexp matches the end of the output (or the timeout); returns what came in"""
        end = time.time() + timeout
        out = ''
        while time.time() < end:
            r, _, _ = select.select([self.fd], [], [], 0.2)
            if r:
                out += os.read(self.fd, 4096).decode('latin-1').replace('\r', '')
                if re.search(pat, out): break
        return out
    def run(self, cmd, prompt, pace, timeout=60):
        for ch in cmd + '\r':
            os.write(self.fd, ch.encode('latin-1')); time.sleep(pace)
        return self.read_until(prompt, timeout)

def boot(osd, bit, prog):
    if prog: program(bit)
    p = Port()
    out = p.read_until(osd['prompt'], 120)
    return p, out

def main():
    args = sys.argv[1:]
    if not args or args[0] not in OS:
        sys.exit(__doc__)
    name = args[0]; osd = OS[name]
    bit = os.path.join(ROOT, 'build', 'fpga', 'tn9k', 'impl', 'pnr', 'ysd9000_tn9k.fs')
    if '--bit' in args: bit = args[args.index('--bit') + 1]
    prog = '--no-program' not in args
    global RELOAD
    RELOAD = '--reload' in args
    fails = 0
    def check(ok, what, detail=''):
        nonlocal fails
        fails += not ok
        print(('PASS ' if ok else 'FAIL ') + what)
        if not ok and detail: print('     ' + detail.replace('\n', '\n     ')[-600:])
    print('== %s: first boot from the card' % name)
    p, out = boot(osd, bit, prog)
    check(re.search(osd['ready'], out) is not None, 'the OS booted from the card and the card is writable (%s)' % osd['ready'], out[-500:])
    print('== write')
    for _ in range(2):                                  # a clean line first: a stray byte from the serial port at the start made the shell see garbage
        p.run('\x15', osd['prompt'], osd['pace'], 5)
    wout = ''
    for c in osd['write']:
        o = p.run(c, osd['prompt'], osd['pace'])
        wout += o
        if name == 'mk09' and c == 'shutdown': break
    print(wout[-900:])
    check('rror' not in wout.replace('Error', 'rror').replace('error', 'rror') or False, 'no error message while writing', wout[-400:])
    if name == 'mk09':
        time.sleep(2)
    os.close(p.fd)
    print('== reset (program again) and read back')
    p, out = boot(osd, bit, True)
    check(re.search(osd['ready'], out) is not None, 'the OS booted again from the card', out[-500:])
    for _ in range(2):
        p.run('\x15', osd['prompt'], osd['pace'], 5)
    rout = {}
    for c in osd['read']:
        rout[c] = p.run(c, osd['prompt'], osd['pace'])
    print(''.join(rout.values())[-900:])
    for want, cmd in osd['checks']:
        if cmd:
            check(want in rout.get(cmd, ''), 'after the reset: %s shows %r' % (cmd, want), rout.get(cmd, ''))
    wc_cmds = [c for c in osd['read'] if c.startswith('wc')]
    body = '\n'.join(rout[c].split('\n', 1)[-1] for c in wc_cmds)
    if name == 'mk09':                                  # wc prints  lines words bytes  for each file
        sizes = [tuple(int(x) for x in m) for m in re.findall(r'(\d+) (\d+) (\d+)', body)]
    else:                                               # wc -c prints  bytes name
        sizes = [int(m) for m in re.findall(r'(\d+) /', body)]
    check(len(sizes) >= 2 and sizes[0] == sizes[1], 'the big file is as big as the original (and has the same lines and words): %s' % sizes[:4], body)
    if name == 'fuzix':                                 # a clean unmount marks the file system clean (the next boot needs no fsck)
        o = p.run('umount /dev/hd1', osd['prompt'], osd['pace'])
        check(not re.search(r'rror|Block|cannot|No such|denied', o.split('\n', 1)[-1]), 'umount /dev/hd1 works', o)
    print('sdtest %s: %s' % (name, 'PASS' if not fails else '%d FAILED' % fails))
    return 1 if fails else 0

sys.exit(main())
