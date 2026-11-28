#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  fpga/hwtest/runimg.py
# Version : 0.1.0
# Date    : 2026-10-25
# History :
#   0.1.0  2026-10-25  Initial release.
#   0.1.0  2026-11-28  YSD_PORT (the serial port, default /dev/ttyUSB2) and YSD_RESET (the command that resets the board, default the 9K's; empty: you reset the board by hand, the script waits for the prompt); stops at PASS / FAILURES.
# ============================================================
# run_img.py IMAGE [seconds]: reset the board, boot it over the UART from an SD card image (the card must be out), print what the board says
#   YSD_PORT=/dev/ttyUSB1  YSD_RESET='openFPGALoader -c ft2232 -r'  (Tang Nano 20K: -r loads the bitstream in the FLASH, so write ours there first, or reload the SRAM image instead; YSD_RESET='' = reset the board yourself: start this script first, then press the reset / power-cycle)
def rd(fd):
    try: return os.read(fd, 4096)
    except BlockingIOError: return b''
import os, sys, time, select, termios, tty, struct, subprocess
img = open(sys.argv[1], 'rb').read()
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 30
h = img[:512]
n = 1 + struct.unpack_from('<H', h, 12)[0] + struct.unpack_from('<H', h, 24)[0]
port = os.environ.get('YSD_PORT', '/dev/ttyUSB2')
subprocess.run(['stty','-F',port,'9600','raw','-echo','clocal','-hupcl','cs8','-cstopb','-parenb','-crtscts','-ixon','-ixoff'])
fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
termios.tcflush(fd, termios.TCIFLUSH)
import shlex
reset = os.environ.get('YSD_RESET', 'openFPGALoader -b tangnano9k -r')
if reset.strip():
    rc = subprocess.run(shlex.split(reset), capture_output=True).returncode; print('reset rc', rc, file=sys.stderr)
else:
    print('reset the board now (the loader waits 5 s for the image after it prints the prompt)', file=sys.stderr)
buf = b''; t0 = time.time()
while b'send the image now' not in buf:
    r, _, _ = select.select([fd], [], [], 0.5)
    if r: buf += rd(fd)
    if time.time() - t0 > 60: print(buf.decode('latin1')); sys.exit('no prompt')
os.write(fd, b'\xa5')
for s in range(n):
    got = b''; t1 = time.time()
    while b'.' not in got:
        r, _, _ = select.select([fd], [], [], 0.5)
        if r: got += rd(fd)
        if time.time() - t1 > 10: sys.exit('no request for sector %d' % s)
    os.write(fd, img[s * 512:(s + 1) * 512])
out = b''; t_end = time.time() + secs
while time.time() < t_end:
    r, _, _ = select.select([fd], [], [], 0.2)
    if r: out += rd(fd)
    if b'END' in out[-8:] or b': PASS' in out or b'FAILURES' in out: break
sys.stdout.write((buf.decode('latin1').split('\n  UART boot')[0] + out.decode('latin1')).replace('\r', ''))
