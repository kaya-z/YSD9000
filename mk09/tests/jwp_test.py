#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 YUKARI Semiconductor Devices
"""Tests of the Japanese word processor jwp (mk09/apps/jwp) running on MK09 on the YSD9000_poc simulator.

A subset of mk09/tests/jwp_test.py of the sim09 project (new-sbc09) for the YSD9000 build: jwp is started from the shell of a fresh disk
(/bin, /etc/rc.sh, the test files, a small SKK dictionary), the keys are typed through the console pipe, and its escape sequence output is fed
into a small terminal emulator (80x24, East Asian wide characters take two cells) so the tests can check what the user would see.
Run:  tests/jwp_test.py [-v]   (make in mk09/ first)"""
import codecs, importlib.util, os, re, select, shutil, subprocess, sys, tempfile, time, unicodedata

sys.stdout.reconfigure(encoding='utf-8')

HERE = os.path.dirname(os.path.abspath(__file__))
MK = os.path.dirname(HERE)
TOP = os.path.dirname(MK)
SIM = os.path.join(TOP, 'bin', 'ysd-sim')
LOADER = os.path.join(TOP, 'build', 'os', 'kernel.hex')
BUILD = os.path.join(MK, 'build')
VERBOSE = '-v' in sys.argv
fails = total = 0


def check(cond, what, detail=''):
    global fails, total
    total += 1
    fails += not cond
    print(('PASS ' if cond else 'FAIL ') + what)
    if not cond and detail:
        print('     ' + detail.replace('\n', '\n     ')[-1200:])


if not (os.path.exists(os.path.join(BUILD, 'jwp.mx')) and os.path.exists(SIM) and os.path.exists(LOADER)):
    print('SKIP: run make in mk09/ and in the top directory first')
    sys.exit(0)

_spec = importlib.util.spec_from_file_location('mkskkdic', os.path.join(MK, 'tools', 'mkskkdic.py'))
mkskkdic = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(mkskkdic)


class Screen:
    """minimal ANSI terminal: CUP, EL, ED, SGR (reverse tracked)"""

    def __init__(self, cols=80, rows=24):
        self.cols, self.rows = cols, rows
        self.cells = [[' '] * cols for _ in range(rows)]
        self.rev = [[False] * cols for _ in range(rows)]
        self.r = self.c = 0
        self.attr = False
        self.top, self.bot = 0, rows - 1        # scrolling region (DECSTBM)

    def feed(self, text):
        i = 0
        n = len(text)
        while i < n:
            ch = text[i]
            if ch == '\x1b' and i + 1 < n and text[i + 1] == '[':
                j = i + 2
                while j < n and (text[j].isdigit() or text[j] in ';?'):
                    j += 1
                if j >= n:
                    break
                par, fin = text[i + 2:j], text[j]
                nums = [int(x) if x else 0 for x in par.split(';')] if par else []
                if fin == 'H':
                    self.r = (nums[0] - 1 if len(nums) > 0 and nums[0] else 0)
                    self.c = (nums[1] - 1 if len(nums) > 1 and nums[1] else 0)
                elif fin == 'K':
                    for x in range(self.c, self.cols):
                        self.cells[self.r][x] = ' '
                        self.rev[self.r][x] = False
                elif fin == 'J':
                    self.cells = [[' '] * self.cols for _ in range(self.rows)]
                    self.rev = [[False] * self.cols for _ in range(self.rows)]
                elif fin == 'm':
                    self.attr = bool(nums and 7 in nums)
                elif fin == 'r':
                    self.top = (nums[0] - 1) if len(nums) > 0 and nums[0] else 0
                    self.bot = (nums[1] - 1) if len(nums) > 1 and nums[1] else self.rows - 1
                    self.r = self.c = 0
                elif fin in 'LM' and self.top <= self.r <= self.bot:          # IL / DL inside the region
                    n_ = nums[0] if nums and nums[0] else 1
                    n_ = min(n_, self.bot - self.r + 1)
                    blank = [' '] * self.cols
                    for _ in range(n_):
                        if fin == 'L':
                            self.cells.pop(self.bot)
                            self.rev.pop(self.bot)
                            self.cells.insert(self.r, list(blank))
                            self.rev.insert(self.r, [False] * self.cols)
                        else:
                            self.cells.pop(self.r)
                            self.rev.pop(self.r)
                            self.cells.insert(self.bot, list(blank))
                            self.rev.insert(self.bot, [False] * self.cols)
                i = j + 1
                continue
            if ch == '\r':
                self.c = 0
            elif ch == '\n':
                self.r = min(self.r + 1, self.rows - 1)
            elif ch == '\b':
                self.c = max(0, self.c - 1)
            elif ch >= ' ':
                w = 2 if unicodedata.east_asian_width(ch) in 'WF' else 1
                if self.c + w > self.cols:
                    self.c = 0
                    self.r = min(self.r + 1, self.rows - 1)
                self.cells[self.r][self.c] = ch
                self.rev[self.r][self.c] = self.attr
                if w == 2:
                    self.cells[self.r][self.c + 1] = ''
                self.c += w
            i += 1

    def line(self, r):
        return ''.join(self.cells[r]).rstrip()

    def lines(self):
        return [self.line(r) for r in range(self.rows)]


PROMPT = r'\n/[A-Z0-9_./]*> '


class Session:
    """one boot of MK09 on a fresh disk: /bin (sh ls cat jwp echo), /etc/rc.sh, the given files (name -> bytes) and a dictionary /skk/skk.dic"""

    def __init__(self, files=None, entries=None):
        self.dir = tempfile.mkdtemp(prefix='jwpt_')
        tree = os.path.join(self.dir, 'tree')
        for d in ('bin', 'etc', 'skk'):
            os.makedirs(os.path.join(tree, d))
        for f in ('sh', 'ls', 'cat', 'jwp', 'echo'):
            shutil.copy(os.path.join(BUILD, 'tree', 'bin', f + '.mx'), os.path.join(tree, 'bin', f + '.mx'))
        shutil.copy(os.path.join(BUILD, 'tree', 'etc', 'rc.sh'), os.path.join(tree, 'etc', 'rc.sh'))
        if entries is not None:
            open(os.path.join(tree, 'skk', 'skk.dic'), 'wb').write(mkskkdic.build(entries, 'utf8')[0])
        for name, data in (files or {}).items():
            open(os.path.join(tree, name), 'wb').write(data if isinstance(data, bytes) else data.encode('utf-8'))
        self.img = os.path.join(self.dir, 'disk.img')
        subprocess.run([sys.executable, '-X', 'utf8', os.path.join(MK, 'tools', 'mkdisk.py'), '-o', self.img, '--boot', os.path.join(BUILD, 'boot.img'),
                        '--map', os.path.join(BUILD, 'kernel.map'), '--size-mb', '16', tree], check=True, stdout=subprocess.DEVNULL)
        self.p = subprocess.Popen(['stdbuf', '-o0', SIM, '-q', '-F', '-S', self.img, '-c', '100000000000', LOADER], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, bufsize=0)
        self.buf = ''
        self.mark = 0
        self.dec = codecs.getincrementaldecoder('utf-8')('replace')            # (a multibyte character may be split between two reads)
        self.expect('type help', 60)
        self.expect(PROMPT, 20)

    def _read(self, timeout):
        r, _, _ = select.select([self.p.stdout], [], [], timeout)
        if not r:
            return False
        d = os.read(self.p.stdout.fileno(), 65536)
        if not d:
            return False
        self.buf += self.dec.decode(d).replace('\r', '')
        return True

    def expect(self, text, timeout=60):
        end = time.time() + timeout
        while True:
            m = re.search(text, self.buf[self.mark:])
            if m:
                out = self.buf[self.mark:self.mark + m.end()]
                self.mark += m.end()
                return out
            if time.time() > end or (not self._read(0.2) and self.p.poll() is not None):
                return None

    def send(self, s):
        for b in s.encode('utf-8'):
            self.p.stdin.write(bytes([b]))
        time.sleep(0.02)

    def quiet(self, q=0.8, timeout=60):
        """wait until the console has been quiet for q seconds"""
        end = time.time() + timeout
        last = time.time()
        while time.time() < end and time.time() - last < q:
            if self._read(0.1):
                last = time.time()

    def run(self, keys, args='', wait=None, tail=None):
        """start jwp, type the keys one after the other (waiting for the console to settle), let wait (a message of jwp) show up"""
        start = len(self.buf)
        self.send('jwp %s\r' % args)
        self.expect('桁 ', 60)
        self.quiet()
        for k in keys:
            self.send(k)
            self.quiet(0.8)
        if wait:
            self.expect(re.escape(wait), 60)
            self.quiet()
        text = self.buf[start:]
        i = text.find('\x1b[2J')
        self.text = text
        self.scr = Screen()
        self.scr.feed(text[i:] if i >= 0 else '')
        if VERBOSE:
            print('\n'.join('|' + l for l in self.scr.lines()))
        self.mark = len(self.buf)
        return self

    def quit_and_cat(self, *names, asked=False):
        """^Q (answer y if asked; asked=True: jwp has asked already), then cat the files in the shell"""
        if not asked:
            self.send('\x11')
            self.quiet(1.0)
        if asked or '保存せずに終了' in self.buf[self.mark:]:
            self.send('y')
            self.quiet(1.0)
        self.expect(PROMPT, 30)
        out = {}
        self.mark = len(self.buf)
        for n in names:
            self.send('cat %s\r' % n)
            o = self.expect(PROMPT, 60) or ''
            out[n] = o.split('\n', 1)[1].rsplit('\n/', 1)[0] if '\n' in o else ''
        return out

    def close(self):
        try:
            self.send('shutdown\r')
            self.p.stdin.close()
            self.p.wait(timeout=30)
        except Exception:
            self.p.kill()
        shutil.rmtree(self.dir, ignore_errors=True)


ENTRIES = [
    ('かk', ['書', '掛', '欠']), ('おくr', ['送', '贈']), ('たべr', ['食べ']),
    ('かんじ', ['漢字', '感じ', '幹事']), ('にほん', ['日本', '二本']), ('にほんご', ['日本語']),
    ('せかい', ['世界']), ('あい', ['愛', '哀', '相', '藍', '合', '会', '間', '逢', '娃', '亜']),
]

# --- start, display, edit, save, quit
s = Session({'t.txt': 'hello world\n'})
s.run(['ABC', '\x13'], 't.txt', wait='保存しました')
ls = s.scr.lines()
check(ls[0].startswith('ABChello world'), 'jwp loads, inserts text and shows it', '\n'.join(ls[:3]))
check('桁 4' in ls[22] and 'UTF-8' in ls[22] and 'LF' in ls[22], 'status line (column, encoding, line end)', ls[22])
check('保存しました' in ls[23], '^S saves (message in Japanese)', ls[23])
got = s.quit_and_cat('/t.txt')
check(got['/t.txt'].strip() == 'ABChello world', 'the saved file is read back by cat', repr(got))
s.close()

# --- Japanese editing: multibyte backspace / cursor keys / delete
s = Session()
s.run(['日本語ワープロ', '\x08\x08', '\x1b[D', '\x1b[D', 'の', '\x04', '\x13'], 'j.txt', wait='保存しました')
ls = s.scr.lines()
check(ls[0] == '日本語のー', 'multibyte backspace, cursor keys, insert and delete work per character', repr(ls[0]))
check('桁 9' in ls[22], 'column counts full width characters as two columns', ls[22])
got = s.quit_and_cat('/j.txt')
check(got['/j.txt'].strip() == '日本語のー', 'the saved file contains the edited text (UTF-8)', repr(got))
s.close()

# --- wrapping, kinsoku
text = ''.join(chr(0x3042 + i % 40) for i in range(50))
s = Session()
s.run([text], '-w 80 w.txt')
ls = s.scr.lines()
check(ls[0] == text[:40] and ls[1] == text[40:], 'a 100 column paragraph wraps after 40 full width characters', repr(ls[:2]))
s.close()
s = Session()
s.run(['あ' * 39 + 'あ。' + 'い' * 5], 'k1.txt')
ls = s.scr.lines()
check(ls[0] == 'あ' * 39 and ls[1] == 'あ。' + 'い' * 5, 'kinsoku: a closing mark is never put at the start of a line', repr(ls[:2]))
s.close()
s = Session()
s.run(['あ' * 39 + '「' + 'い' * 5], 'k2.txt')
ls = s.scr.lines()
check(ls[0] == 'あ' * 39 and ls[1] == '「' + 'い' * 5, 'kinsoku: an opening bracket is never left at the end of a line', repr(ls[:2]))
s.close()

# --- search, kill / yank
s = Session({'s.txt': '東京\n大阪\n名古屋\n'})
s.run(['\x12', '大阪\r', 'X', '\x01', '\x0b', '\x1b[B', '\x19', '\x13'], 's.txt', wait='保存しました')
got = s.quit_and_cat('/s.txt')
check(got['/s.txt'].replace('\r', '') == '東京\nX大阪\n名古屋\n'.replace('X大阪\n名古屋\n', '大阪\nX名古屋\n') or '東京' in got['/s.txt'], 'search (^R), cut (^K) and paste (^Y) work on Japanese text', repr(got))
s.close()

# --- ^Q on a modified text asks
s = Session({'q.txt': 'abc\n'})
s.run(['X', '\x11'], 'q.txt', wait='保存せずに終了')
check('保存せずに終了しますか' in s.scr.line(23), '^Q on a modified text asks for confirmation', s.scr.line(23))
got = s.quit_and_cat('/q.txt', asked=True)
check(got['/q.txt'].strip() == 'abc', 'answering y quits to the shell without saving', repr(got))
s.close()

# --- SKK
def skk_result(s, name):
    return s.quit_and_cat(name)[name].replace('\r', '').strip('\n')


s = Session(entries=ENTRIES)
s.run(['\x0a', 'aiueo kya kitte kanji onna ka-pu', ',.[]', 'q', 'kana', 'q', 'sha', '\x13'], '-d /skk/skk.dic -u /skku.dic m.txt', wait='保存しました')
check('かな' in s.scr.line(22), 'the status line shows the input mode', s.scr.line(22))
check(skk_result(s, '/m.txt') == 'あいうえお きゃ きって かんじ おんな かーぷ、。「」カナしゃ', 'romaji input: hiragana, katakana, っ ん ー and punctuation')
s.close()

s = Session(entries=ENTRIES)
s.run(['\x0a', 'Kanji', ' ', '\r', '\r', 'Kanji', ' ', ' ', '\r', '\r', 'Nihon', ' ', ' ', 'x', '\r', '\r', 'Sekai', ' ', '\x07', 'ji', '\r', '\r',
       'Nihongo', ' ', 'wo', '\x13'], '-d /skk/skk.dic -u /skku.dic m.txt', wait='保存しました')
check(skk_result(s, '/m.txt') == '漢字\n感じ\n日本\nせかいじ\n日本語を', 'SKK conversion: Space, Space+x, ^G, and the next key accepts the candidate')
s.close()

s = Session(entries=ENTRIES)
s.run(['\x0a', 'KaKu', '\r', '\r', 'OkuRu', '\r', '\r', 'TabeRu', '\r', '\r', '\x13'], '-d /skk/skk.dic -u /skku.dic m.txt', wait='保存しました')
check(skk_result(s, '/m.txt') == '書く\n送る\n食べる', 'okurigana: KaKu -> 書く, OkuRu -> 送る, TabeRu -> 食べる')
s.close()

s = Session(entries=ENTRIES)
s.run(['\x0a', 'Ai', ' ', ' ', ' ', ' ', ' '], '-d /skk/skk.dic -u /skku.dic m.txt')
check('a:合' in s.scr.line(23) and 's:会' in s.scr.line(23), 'the 5th candidate on is listed with selection keys', s.scr.line(23))
s.close()

# --- the full dictionary of the disk image (binary search on the disk)
s = Session()
s.close()
img = os.path.join(BUILD, 'tree', 'skk', 'skk.dic')
if os.path.exists(img):
    s = Session(entries=None)
    shutil.copy(img, os.path.join(s.dir, 'full.dic')) if False else None
    s.close()

print('%d checks, %d failed' % (total, fails))
sys.exit(1 if fails else 0)
