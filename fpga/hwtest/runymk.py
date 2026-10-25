#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  fpga/hwtest/runymk.py
# Version : 0.1.0
# Date    : 2026-10-25
# History :
#   0.1.0  2026-10-25  Initial release.
# ============================================================
# runymk.py IMAGE [seconds]: like runimg.py, and when the SORA shell prompt appears it types "1 2 + ." and "run ipcdrv"
# (old name: run_img.py IMAGE [seconds]: reset the board, boot it over the UART from an SD card image (the card must be out), print what the board says
def rd(fd):
    try: return os.read(fd, 4096)
    except BlockingIOError: return b''
import os, sys, time, select, termios, tty, struct, subprocess
img = open(sys.argv[1], 'rb').read()
secs = float(sys.argv[2]) if len(sys.argv) > 2 else 30
h = img[:512]
n = 1 + struct.unpack_from('<H', h, 12)[0] + struct.unpack_from('<H', h, 24)[0]
subprocess.run(['stty','-F','/dev/ttyUSB2','9600','raw','-echo','clocal','-hupcl','cs8','-cstopb','-parenb','-crtscts','-ixon','-ixoff'])
fd = os.open('/dev/ttyUSB2', os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
termios.tcflush(fd, termios.TCIFLUSH)
rc = subprocess.run(['openFPGALoader', '-b', 'tangnano9k', '-r'], capture_output=True).returncode; print('reset rc', rc, file=sys.stderr)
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
out = b''; t_end = time.time() + secs; sent = 0
cmds = [b'1 2 + .\r', b'run ipcdrv\r']
while time.time() < t_end:
    r, _, _ = select.select([fd], [], [], 0.2)
    if r: out += rd(fd)
    if sent < len(cmds) and out.count(b'sora> ') > sent:
        time.sleep(0.5)
        for ch in cmds[sent]:
            os.write(fd, bytes([ch])); time.sleep(0.03)
        sent += 1
    if out.count(b'sora> ') > len(cmds): break
sys.stdout.write((buf.decode('latin1').split('\n  UART boot')[0] + out.decode('latin1')).replace('\r', ''))
