#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  fpga/scripts/lutreport.py
# Version : 0.1.0
# Date    : 2026-10-17
# History :
#   0.1.0  2026-10-17  Initial release.
#   0.1.0  2026-10-19  The kanji parts of the YSD8005 (decoder, glyph engine, look-up transfer), the kanji loader and the PSRAM arbiter.
#   0.1.0  2026-12-25  Modules inside a generate block (gh.hdmi) are found again.
# ============================================================
"""lutreport.py [BUILD_DIR]: the resource table of the FPGA design, per module, from the Gowin synthesis report
(build/fpga/tn9k/impl/gwsynthesis/ysd9000_tn9k_syn_rsc.xml) and the totals of the place & route report (…/pnr/ysd9000_tn9k.rpt.txt).
Prints a Markdown table (the table in docs/FPGA.md section "資源" is this output).  Run after `make fpga-bit`."""
import os, re, sys
import xml.etree.ElementTree as ET

root = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'build', 'fpga', 'tn9k', 'impl')
rsc = ET.parse(os.path.join(root, 'gwsynthesis', 'ysd9000_tn9k_syn_rsc.xml')).getroot()

def num(v):
    """'1851(177)' -> (1851, 177): total, own"""
    if v is None: return (0, 0)
    m = re.match(r'(\d+)(?:\((\d+)\))?', v)
    return (int(m.group(1)), int(m.group(2)) if m.group(2) else int(m.group(1)))

def fig(node, own):
    k = 1 if own else 0
    g = lambda n: num(node.get('T_' + n))[k]
    return g('Lut'), g('Alu'), g('Register'), g('Bsram'), g('Ssram'), g('MULT18X18')

def find(node, name):
    for sub in node.iter('SubModule'):
        if sub.get('name') == name or sub.get('name', '').endswith('.' + name): return sub      # (a generate block gives gh.hdmi)
    return None

soc = find(rsc, 'soc')
rows = []
def add(label, node, own=False):
    l, a, r, b, s, d = fig(node, own)
    rows.append((label, l, a, r, b, s, d))
add('CPU YSD9000 (`ysd9000_cpu.v`)', find(soc, 'cpu'))
add('YSD8001 UART (`ysd8001.v`)', find(soc, 'uart'))
add('YSD8002 timer (`ysd8002.v`)', find(soc, 'timer'))
add('YSD8003A SD controller (`ysd8003.v`, `ysd8003_spi.v`)', find(soc, 'sd'))
add('YSD8004 interrupt controller (`ysd8004.v`)', find(soc, 'intc'))
hd = find(soc, 'hdmi')
add('YSD8005 HDMI text display (`ysd8005*.v`)', hd)
for n, lab in (('term', '  terminal (`ysd8005_term.v`)'), ('video', '  display timing (`ysd8005_video.v`)')):
    add(lab, find(hd, n))
l = sum(fig(find(hd, e), False)[0] for e in ('enc_b', 'enc_g', 'enc_r'))
a = sum(fig(find(hd, e), False)[1] for e in ('enc_b', 'enc_g', 'enc_r'))
r = sum(fig(find(hd, e), False)[2] for e in ('enc_b', 'enc_g', 'enc_r'))
rows.append(('  TMDS encoders x3 (`ysd8005_tmds.v`)', l, a, r, 0, 0, 0))
for n, lab in (('decode', '  character decoder (`ysd8005_decode.v`)'), ('glyph', '  glyph engine (`ysd8005_glyph.v`)'), ('xfer', '  look-up transfer (`ysd8005_xfer.v`)')):
    add(lab, find(hd, n))
add('  of YSD8005 itself: CDC, registers, VRAM (3 copies), line buffer, font ROM', hd, own=True)
add('SoC glue (`ysd_soc.v`: bus, address decode, boot ROM / boot RAM)', soc, own=True)
add('PSRAM interface (`psram_if.v`)', find(rsc, 'ram'))
add('PSRAM arbiter (`ysd_psram_arb.v`)', find(rsc, 'arb'))
add('kanji loader (`ysd8005_loader.v`: SPI flash -> PSRAM)', find(rsc, 'loader'))
add('PSRAM controller (`psram_controller.v`)', find(rsc, 'psram'))
add('top (`tn9k_top.v`: reset, LEDs, clock domains)', rsc, own=True)
print('| 部分 | LUT | ALU | LUT+ALU | FF | BSRAM | SSRAM | DSP |')
print('|---|--:|--:|--:|--:|--:|--:|--:|')
for lab, l, a, r, b, s, d in rows:
    print('| %s | %d | %d | %d | %d | %d | %d | %s |' % (lab, l, a, l + a, r, b, s, d if d else '-'))
tl, ta, tr, tb, ts, td = fig(rsc, False)
print('| **合成の合計(配置配線の前)** | %d | %d | %d | %d | %d | %d | %s |' % (tl, ta, tl + ta, tr, tb, ts, td if td else '-'))
rpt = open(os.path.join(root, 'pnr', 'ysd9000_tn9k.rpt.txt'), encoding='utf-8', errors='replace').read()
def pick(pat):
    m = re.search(pat, rpt)
    return m.group(1).strip() if m else '?'
print()
print('配置配線の後(`ysd9000_tn9k.rpt.txt`、Resource Usage Summary):')
print('* Logic: %s(%s)' % (pick(r'\n\s*Logic\s*\|\s*([^|]+)\|'), pick(r'\n\s*Logic\s*\|[^|]+\|\s*([^|\n]+)')))
print('* LUT / ALU / ROM16: %s' % pick(r'--LUT,ALU,ROM16\s*\|\s*([^|]+)\|'))
print('* SSRAM(RAM16): %s' % pick(r'--SSRAM\(RAM16\)\s*\|\s*([^|]+)\|'))
print('* レジスタ(FF): %s' % pick(r'--Logic Register as FF\s*\|\s*([^|]+)\|'))
print('* CLS(スライス): %s(%s)' % (pick(r'\n\s*CLS\s*\|\s*([^|]+)\|'), pick(r'\n\s*CLS\s*\|[^|]+\|\s*([^|\n]+)')))
print('* BSRAM: %s(%s)' % (pick(r'\n\s*BSRAM\s*\|\s*([^|]+)\|'), pick(r'\n\s*BSRAM\s*\|[^|]+\|\s*([^|\n]+)')))
print('* DSP: %s' % pick(r'\n\s*DSP\s*\|\s*([^|]+)\|'))
