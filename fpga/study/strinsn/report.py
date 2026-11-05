#!/usr/bin/env python3
"""report.py DIR... : logic / CLS / registers and the Fmax of the clocks of a build in build/fpga_study/DIR (written by build_study.sh)"""
import re, sys, glob, html
for d in sys.argv[1:]:
    p = glob.glob('/export/nas/archives/YSD9000/poc/build/fpga_study/%s/impl/pnr/*.rpt.txt' % d)
    t = open(p[0], errors='ignore').read()
    g = lambda k: re.search(k + r'\s*\|\s*(\d+)/(\d+)', t)
    logic, cls, ff = g(r'Logic '), g(r'CLS '), g(r'--Logic Register as FF')
    q = glob.glob('/export/nas/archives/YSD9000/poc/build/fpga_study/%s/impl/pnr/*_tr_content.html' % d)
    s = re.sub(r'\s+', ' ', html.unescape(re.sub(r'<[^>]+>', ' ', open(q[0], errors='ignore').read())))
    i = s.find('Max Frequency Summary'); m = re.findall(r'(clk_\w+) ([\d.]+)\(MHz\) ([\d.]+)\(MHz\) (\d+)', s[i:i + 600])
    print('%-12s logic %s/%s  CLS %s/%s  FF %s   %s' % (d, logic.group(1), logic.group(2), cls.group(1), cls.group(2), ff.group(1),
          '  '.join('%s %s->%s MHz (%s levels)' % x for x in m)))
