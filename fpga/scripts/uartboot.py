#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  fpga/scripts/uartboot.py
# Version : 0.1.0
# Date    : 2026-10-12
# History :
#   0.1.0  2026-10-12  Initial release.
# ============================================================
"""uartboot.py IMAGE [-p PORT] [--make-input OUT]: boot the FPGA board from an SD card image over the UART.

The boot loader (build with UARTBOOT, see fpga/boot) waits 5 s after "no OS found" for the byte A5, then reads the image from
LBA 0: the header sector, the kernel, the program archive (or the FUZIX root file system).  The loader sends '.' when it is
ready for each 512-byte sector.  Only the sectors the loader needs are sent (taken from the YOS1 header).  After the last one the
script becomes a terminal: what you type goes to the board, what the board prints goes to the screen (Ctrl-] to quit)."""
import os, sys, time, select, termios, tty, struct

def sectors_needed(img):
    h = img[:512]
    if h[:4] != b'YOS1':
        sys.exit('uartboot: not a YOS1 image')
    ks, ps = struct.unpack_from('<H', h, 12)[0], struct.unpack_from('<H', h, 24)[0]
    return 1 + ks + ps

def main():
    args = sys.argv[1:]
    port = '/dev/ttyUSB1'
    mk = None
    if '-p' in args:
        i = args.index('-p'); port = args[i + 1]; del args[i:i + 2]
    secs = None; waitpat = None; sendtxt = ''
    if '-t' in args:
        i = args.index('-t'); secs = float(args[i + 1]); del args[i:i + 2]
    if '--wait' in args:
        i = args.index('--wait'); waitpat = args[i + 1].encode(); del args[i:i + 2]
    if '--send' in args:
        i = args.index('--send'); sendtxt = args[i + 1].encode().decode('unicode_escape'); del args[i:i + 2]
    if '--make-input' in args:
        i = args.index('--make-input'); mk = args[i + 1]; del args[i:i + 2]
    img = open(args[0], 'rb').read()
    n = sectors_needed(img)
    data = b'\xa5' + img[:n * 512]
    if mk:
        open(mk, 'wb').write(data); return
    fd = os.open(port, os.O_RDWR | os.O_NOCTTY)
    attr = termios.tcgetattr(fd)
    tty.setraw(fd)
    a = termios.tcgetattr(fd)
    a[4] = a[5] = termios.B115200
    a[2] = (a[2] & ~(termios.CSIZE | termios.PARENB | termios.CSTOPB | termios.CRTSCTS)) | termios.CS8 | termios.CLOCAL | termios.CREAD
    termios.tcsetattr(fd, termios.TCSANOW, a)
    buf = b''
    print('uartboot: waiting for the board (press S1 to restart it) ...', file=sys.stderr)
    t0 = time.time()
    while b'send the image now' not in buf:
        r, _, _ = select.select([fd], [], [], 0.5)
        if r: buf += os.read(fd, 4096)
        if time.time() - t0 > 60: sys.exit('uartboot: no prompt from the board')
    sys.stdout.write(buf.decode('latin1').split('\n  UART boot')[0] + '\n  UART boot : sending %d sectors\n' % n); sys.stdout.flush()
    os.write(fd, b'\xa5')
    for s in range(n):
        got = b''
        t1 = time.time()
        while b'.' not in got:                      # the loader sends '.' when it is ready for sector s
            r, _, _ = select.select([fd], [], [], 0.5)
            if r: got += os.read(fd, 4096)
            if time.time() - t1 > 10: sys.exit('\nuartboot: the loader does not ask for sector %d' % s)
        os.write(fd, img[s * 512:(s + 1) * 512])
        if s % 64 == 0:
            sys.stderr.write('\r  sector %d/%d' % (s, n)); sys.stderr.flush()
    sys.stderr.write('\r  sector %d/%d done\n' % (n, n))
    if secs is not None:                           # non-interactive: optionally wait for a prompt, type a script, show the output for SECS
        out = b''
        t_end = time.time() + secs
        sent = not sendtxt
        while time.time() < t_end:
            r, _, _ = select.select([fd], [], [], 0.2)
            if r:
                d = os.read(fd, 4096); out += d; os.write(1, d)
            if not sent and (waitpat is None or waitpat in out):
                for ch in sendtxt.encode('latin1'):
                    os.write(fd, bytes([ch])); time.sleep(0.03)
                sent = True
        return
    # terminal
    old = termios.tcgetattr(0)
    try:
        tty.setraw(0)
        while True:
            r, _, _ = select.select([fd, 0], [], [])
            if fd in r:
                d = os.read(fd, 4096)
                os.write(1, d)
            if 0 in r:
                d = os.read(0, 1024)
                if b'\x1d' in d: break
                os.write(fd, d)
    finally:
        termios.tcsetattr(0, termios.TCSADRAIN, old)
main()
