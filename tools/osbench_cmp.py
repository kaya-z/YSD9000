#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""osbench_cmp 1.1 (2026-12-24): the figures of osbench on SORA and on MK09, side by side (docs/OSBENCH.md)

  tools/osbench_cmp.py                      runs both systems in the simulator at the same time (needs: make build/disk.img; make mk09)
  tools/osbench_cmp.py SORA.log MK09.log    reads two logs of the console, for example of the board
  -k DIR   keeps the output of the simulator runs in DIR (sora.log, mk09.log)
  -m FILE  the memory timing of the simulator (default fpga/timing/tn9k.tim; "none": no wait states)

The exit code is 1 when a run did not end with "osbench: OK"."""
import argparse, os, re, subprocess, sys, tempfile, threading

TOP = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIMIT = 280                                                 # seconds for one run


def simulate(name, tim):
    sora = name == 'SORA'
    img = 'build/disk.img' if sora else 'mk09/build/mk09.img'
    with tempfile.NamedTemporaryFile('w', suffix='.txt') as f:
        f.write('run osbench\r' if sora else 'osbench\r')
        f.flush()
        cmd = ['stdbuf', '-oL', 'bin/ysd-sim', '-q', '-sd', '8003a'] + ([] if tim == 'none' else ['-mem', tim]) + \
              ['-i', f.name, '-R', '30000000', '-c', '2000000000', '-S', img, 'build/os/kernel.hex']
        p = subprocess.Popen(cmd, cwd=TOP, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        t = threading.Timer(LIMIT, p.kill)
        t.start()
        out = b''
        for line in p.stdout:                               # (the last line of osbench ends the run)
            out += line
            if line.startswith(b'osbench: '):
                break
        t.cancel()
        p.kill()
        p.wait()
    return out.decode('utf-8', 'replace')


def parse(text):
    """-> clock in kHz, {test: (times, clocks, us) or None}, ended well"""
    text = text.replace('\r', '')
    text = text[max(text.rfind('osbench 1.'), 0):]          # (the last run of a log)
    m = re.search(r'clock (\d+) kHz', text)
    rows = {}
    for line in text.split('\n'):
        r = re.match(r'([a-z]+\.\w+) +(?:(\d+) +(\d+) +(\d+)|n/a)( +ERROR)?\s*$', line)
        if r:
            rows[r.group(1)] = tuple(int(r.group(i)) for i in (2, 3, 4)) if r.group(2) else None
    khz = int(m.group(1)) if m else 0
    for nominal in (4000, 33750):                           # (osbench 1.0 could measure the clock 8 % too high: the microseconds again from the clocks)
        if khz != nominal and abs(khz - nominal) < nominal // 10:
            khz = nominal
            rows = {k: v and (v[0], v[1], (v[1] * 1000 + khz // 2) // khz) for k, v in rows.items()}
    return khz, rows, 'osbench: OK' in text


def us(v):
    return 'n/a' if v is None else '%.2f ms' % (v[2] / 1000) if v[2] >= 10000 else '%d us' % v[2]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('logs', nargs='*')
    ap.add_argument('-k')
    ap.add_argument('-m', default='fpga/timing/tn9k.tim')
    a = ap.parse_args()
    names = ['SORA', 'MK09']
    if len(a.logs) == 2:
        out = [open(f, encoding='utf-8', errors='replace').read() for f in a.logs]
    elif a.logs:
        ap.error('two logs: SORA, then MK09')
    else:
        out = [None, None]

        def job(i):
            out[i] = simulate(names[i], a.m)
        th = [threading.Thread(target=job, args=(i,)) for i in (0, 1)]
        [t.start() for t in th]
        [t.join() for t in th]
        if a.k:
            for n, o in zip(names, out):
                open(os.path.join(a.k, n.lower() + '.log'), 'w', encoding='utf-8').write(o)
    (ka, s, oka), (kb, m, okb) = map(parse, out)
    print('clock: SORA %d kHz, MK09 %d kHz\n' % (ka, kb))
    print('| %-12s | %12s | %12s | %9s |' % ('test', 'SORA', 'MK09', 'MK09/SORA'))
    print('|--------------|--------------|--------------|-----------|')
    for t in list(s) + [t for t in m if t not in s]:
        x, y = s.get(t), m.get(t)
        print('| %-12s | %12s | %12s | %9s |' % (t, us(x), us(y), '%.2f' % (y[1] / x[1]) if x and y and x[1] else '-'))
    rc = 0
    for n, ok, o in zip(names, (oka, okb), out):
        if not ok:
            rc = 1
            print('\n%s: osbench did not end with OK; the end of its output:\n%s' % (n, o[-600:]))
    return rc


if __name__ == '__main__':
    sys.exit(main())
