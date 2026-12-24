#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Tests of MK09 on the YSD9000_poc simulator (ysd-sim).  Run `make` in mk09/ first (and `make` in the top directory).

Boots build/mk09.img (SORA boot loader of ../os/hal/sdboot.s), drives the console through a pipe (one command at a time, waiting for the prompt) and checks the shell,
the programs, the file system (the writes of the disk server go to a RAM overlay, so the checks read the files back)
and the kernel's treatment of wrong system calls.      Run:  tests/mk09_test.py [-v]"""
import os, re, select, shutil, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
MK = os.path.dirname(HERE)
TOP = os.path.dirname(MK)
SIM = os.path.join(TOP, 'bin', 'ysd-sim')
LOADER = os.path.join(TOP, 'build', 'os', 'kernel.hex')
IMG = os.path.join(MK, 'build', 'mk09.img')
VERBOSE = '-v' in sys.argv
fails = total = 0


def check(cond, what, detail=''):
    global fails, total
    total += 1
    fails += not cond
    print(('PASS ' if cond else 'FAIL ') + what)
    if not cond and detail:
        print('     ' + detail.replace('\n', '\n     ')[-1200:])


if not (os.path.exists(IMG) and os.path.exists(SIM) and os.path.exists(LOADER)):
    print('SKIP: run make in mk09/ and in the top directory first')
    sys.exit(0)


PROMPT = r'\n/[A-Z0-9_./]*> '                      # (the prompt shows the current directory)


class Sim:
    def __init__(self, cycles=100000000000, img=IMG, extra=()):
        # (stdbuf: the simulator writes through stdio, which buffers a pipe)
        self.p = subprocess.Popen(['stdbuf', '-o0', SIM, '-q', '-F', '-S', img, '-c', str(cycles)] + list(extra) + [LOADER], stdin=subprocess.PIPE,
                                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT, bufsize=0)
        self.buf = ''
        self.mark = 0

    def _read(self, timeout):
        r, _, _ = select.select([self.p.stdout], [], [], timeout)
        if not r:
            return False
        d = os.read(self.p.stdout.fileno(), 65536)
        if not d:
            return False
        self.buf += d.decode('utf-8', 'replace').replace('\r', '')
        return True

    def expect(self, text, timeout=60):
        """wait for the regular expression text; returns the output since the last match, up to and including text (None on timeout)"""
        end = time.time() + timeout
        while True:
            m = re.search(text, self.buf[self.mark:])
            if m:
                out = self.buf[self.mark:self.mark + m.end()]
                self.mark += m.end()
                return out
            if time.time() > end:
                return None
            if not self._read(0.2) and self.p.poll() is not None:
                return None

    def send(self, s):
        for ch in s:                                    # (the receiver FIFO is 16 characters deep: -F makes the simulator wait)
            self.p.stdin.write(ch.encode('utf-8'))
        time.sleep(0.01)

    def cmd(self, line, timeout=60):
        """type a line, return everything up to the next prompt (the echo of the line is the first line)"""
        self.send(line + '\r')
        return self.expect(PROMPT, timeout) or ''

    def close(self):
        try:
            self.p.stdin.close()
        except Exception:
            pass
        try:
            self.p.wait(timeout=20)
        except Exception:
            self.p.kill()
        self._read(0.1)
        if VERBOSE:
            print(self.buf)
        return self.p.returncode


def boot_sim(s):
    return s.expect('type help', 60) and s.expect(PROMPT, 20)


s = Sim()
boot = s.expect('type help', 60) and s.expect(PROMPT, 20)

# ---- boot, the shell and the programs
check(s.buf.find('MK09: kernel 1.9  TTY DISK FS PM MM started') >= 0 and 'FAT16 mounted' in s.buf, 'the system boots from the SD image: kernel, TTY DISK FS PM start, FAT16 is mounted', s.buf[:400])
o = s.cmd('ls /')
check(re.search(r'BIN/\s+DEV/\s+DOC/\s+ETC/\s+INC/\s+LIB/', o) is not None, 'ls / shows the directories of the volume', o)
o = s.cmd('ls /bin')
check(all(n in o for n in ('SH.MX', 'LS.MX', 'CAT.MX', 'GREP.MX')), 'ls /bin lists the programs', o)
check('stty utf8' in s.cmd('cat /etc/rc.sh'), 'cat reads /etc/rc.sh')
check(re.search(r'20\d\d-\d\d-\d\d \d\d:\d\d:\d\d', s.cmd('date')) is not None, 'date shows the clock')
o = s.cmd('date -s 2027-03-04 12:34:56')
check(re.search(r'2027-03-04 12:34:5\d', o) is not None, 'date -s sets the clock', o)
check(re.search(r'2027-03-04 12:3[45]:\d\d', s.cmd('date')) is not None, 'the clock goes on from the date that was set')
check('bad date' in s.cmd('date -s 2027-02-30 10:00') and 'bad date' in s.cmd('date -s 2027-13-01'), 'date -s refuses a date that does not exist')
o = s.cmd('date -s 2028-02-29 23:59:58')
o = s.cmd('date')
check(re.search(r'2028-02-29 23:59:5\d|2028-03-01 00:00:0\d', o) is not None, 'the calendar knows the leap day of 2028', o)
o = s.cmd('time echo hello')
check('hello' in o and re.search(r'real\s+0m0\.\d\ds', o) is not None, 'time runs a command and shows the elapsed time', o)
check('command not found' in s.cmd('time nosuchprogram'), 'time: a missing program is reported')
check('usage: more' in s.cmd('more'), 'more without a file name prints the usage (it does not wait for keys)')
o = s.cmd('ps')
check(re.search(r'\n\s*1\s+receive', o) is not None and re.search(r'\n\s*\d+\s+running', o) is not None, 'ps lists the tasks (TTY, DISK, FS, PM, the shell and ps)', o)
check(re.search(r'\n\s*1\s+receive\s+0\s+1000-4000\s+[0-9a-f]{4}\s', o) is not None, 'ps shows the address space of a server and its user stack pointer', o)
check(re.search(r'cluster \d+ bytes, \d+ clusters, \d+ free', s.cmd('df')) is not None, 'df reports the clusters')
check('utf8 cooked 80x24 echo' in s.cmd('stty'), 'stty shows the console mode')
check('nosuch: command not found' in s.cmd('nosuch'), 'an unknown command is reported')
check('name > file' in s.cmd('help'), 'help prints the usage')

# ---- file system operations (the writes of DISK go to its RAM overlay and are read back)
o = s.cmd('echo hello world >/t1.txt') + s.cmd('cat /t1.txt') + s.cmd('echo second >>/t1.txt') + s.cmd('cat < /t1.txt')
check('hello world' in o and 'second' in o, 'redirection with > and >> creates and extends a file', o)
o = s.cmd('cat /t1.txt | grep second')
check('second' in o and 'hello' not in o, 'a pipe: cat | grep passes only the matching line', o)
o = s.cmd('cat /t1.txt | more')
check('hello world' in o and 'second' in o and 'more' not in o.replace('cat /t1.txt | more', ''), 'a pipe into more: more reads its standard input', o)
o = s.cmd('cat /t1.txt | grep -v zzz | wc') + s.cmd('ls /')
check('PIPE' not in o and 'error' not in o, 'a pipe of three programs; the temporary files are gone afterwards', o)
o = s.cmd('echo piped | nosuch') + s.cmd('echo a | cat > /t2.txt') + s.cmd('cat /t2.txt') + s.cmd('echo x | cat < /t1.txt')
check('nosuch: command not found' in o and 'ambiguous' in o, 'a pipe with an unknown program or a second redirection is reported', o)
s.cmd('mkdir /d1')
s.cmd('mkdir /d1/sub')
s.cmd('cp /t1.txt /d1/sub/copy.txt')
check('COPY.TXT' in s.cmd('ls /d1/sub'), 'cp into a new subdirectory')
s.cmd('mv /d1/sub/copy.txt /d1/moved.txt')
check(re.search(r'MOVED\.TXT\s+\d+', s.cmd('ls -l /d1')) is not None, 'mv renames across directories, ls -l shows the size')
s.cmd('rm /d1/moved.txt')
s.cmd('cd /d1')
o = s.cmd('pwd')
s.cmd('cd ..')
s.cmd('rm /d1/sub')
s.cmd('rm /d1')
check('/D1' in o and 'D1/' not in s.cmd('ls /'), 'cd and pwd; rm removes files and empty directories', o)
check('mkdir: /d1/x: not found' in s.cmd('mkdir /d1/x'), 'mkdir in a missing directory fails')
check('rm: /nofile: not found' in s.cmd('rm /nofile'), 'rm of a missing file fails')
check(s.cmd('cat /t1.txt /t1.txt').count('hello world') == 2, 'cat of two files in a row')

# ---- grep
for c in ('echo apple pie >/g1.txt', 'echo banana split >>/g1.txt', 'echo Apple tart >>/g1.txt'):
    s.cmd(c)
o = s.cmd('grep apple /g1.txt').split('\n', 1)[1]
check('apple pie' in o and 'banana' not in o and 'Apple' not in o, 'grep finds a fixed string', o)
o = s.cmd('grep -i -n apple /g1.txt')
check('1:apple pie' in o and '3:Apple tart' in o, 'grep -i -n ignores the case and numbers the lines', o)
o = s.cmd('grep -v an /g1.txt').split('\n', 1)[1]
check('apple pie' in o and 'Apple tart' in o and 'banana' not in o, 'grep -v prints the lines that do not match', o)
check(re.search(r'\n3\s', s.cmd('grep -c a /g1.txt')) is not None, 'grep -c counts the matching lines')
o = s.cmd('grep ^ban /g1.txt').split('\n', 1)[1]
check('banana split' in o and 'apple' not in o, 'grep ^ anchors at the start of the line', o)
o = s.cmd('grep a.*t$ /g1.txt').split('\n', 1)[1]
check('banana split' in o and 'Apple tart' in o and 'apple pie' not in o, 'grep with . * and $', o)
check('apple' not in s.cmd('grep zzz /g1.txt').split('\n', 1)[1], 'grep prints nothing when nothing matches')
o = s.cmd('grep apple /g1.txt /nofile')
check('/g1.txt:apple pie' in o and 'grep: /nofile: not found' in o, 'grep with several files prefixes the file name and reports a missing file', o)

# ---- the kernel refuses wrong system calls; a program whose stack pointer leaves its memory is stopped
o = s.cmd('faults')
want = ['send to task 99: 2', 'send to a task that is not there: 2', 'send to myself: 2', 'message outside my memory: 4',
        'grant outside my memory: 4', 'copyto without a client: 1', 'create a task: 1', 'kill a task: 1', 'hook the tick: 1',
        'receive from task 99: 2', 'frames from MM (not PM): 1', 'memory info from MM: 0']
check(all(w in o for w in want), 'the kernel returns the right errors for wrong system calls (bad task, bad address, no right)', o)
check('alive' in s.cmd('echo alive'), 'a wild stack pointer stops that program only: the system goes on')
o = s.cmd('ps')
check(len(re.findall(r'\n\s*\d+\s+(?:receive|ready|running)', o)) == 8, 'the faulty program\'s task is gone (8 tasks: idle, 5 servers, the shell and ps)', o)

# ---- several programs at the same time (MK09 1.1: & kill mem, the memory manager, the console owner)
# (while a program spins the simulator keeps the blank of a prompt back until the next input, and the program's own text comes at any time:
#  a command is done when the console has been quiet for a moment; the answer is all that came)
def bcmd(line, quiet=1.5, timeout=90):
    s.send(line + '\r')
    end = time.time() + timeout
    last = time.time()
    n = len(s.buf)
    while time.time() < end and time.time() - last < quiet:
        if s._read(0.2):
            last = time.time()
    out = s.buf[s.mark:]
    s.mark = len(s.buf)
    return out


def bg_start(cmdline):
    """start a background program; returns its task id"""
    o = bcmd(cmdline)
    m_ = re.search(r'\[(\d+)\]', o)
    return m_.group(1) if m_ else None


MEMRE = r'(\d+) frames of 4 KB: (\d+) free \((\d+) KB\); (\d+) programs'
o = s.cmd('mem')
m0 = re.search(MEMRE, o)
check(m0 is not None and m0.group(4) == '1', 'mem: the frames of the pool and the programs that run (only mem itself)', o)
tids = [bg_start('spin &') for i in range(3)]
check(None not in tids and len(set(tids)) == 3, '& starts programs in the background and prints their task ids', str(tids))
check('hello' in bcmd('echo hello'), 'a foreground program runs and exits while others run in the background')
o = bcmd('ps')
check(all(re.search(r'\n\s*%s\s+\w+' % t, o) for t in tids if t), 'ps lists the programs that run together', o)
m1 = re.search(MEMRE, bcmd('mem'))
check(m1 is not None and m0 is not None and int(m1.group(4)) >= 4 and int(m1.group(2)) < int(m0.group(2)), 'mem: programs running and fewer free frames while they run', str(m1))
check('kill: 99: ' in bcmd('kill 99'), 'kill of a task that is not a program is refused')
for t in tids:
    bcmd('kill ' + str(t))
m2 = re.search(MEMRE, bcmd('mem'))
check(m2 is not None and m2.group(4) == '1' and m0 is not None and m2.group(2) == m0.group(2), 'kill gives the frames back (all free again)', str(m2))
bg1 = bg_start('spin &')
s.send('spin\r')
check(s.expect('spinning', 20) is not None, 'a second spin runs in the foreground next to the background one')
time.sleep(0.3)
o = bcmd('\x03', 2.0)
check('^C' in o, '^C stops the foreground program only (the shell is back)', o)
o = bcmd('ps')
check(re.search(r'\n\s*%s\s+\w+' % bg1, o) is not None and len(re.findall(r'\n\s*\d+\s+(?:receive|ready|running)', o)) == 9, '^C left the background program running (idle, 5 servers, the shell, the background spin and ps)', o)
bcmd('cat &')
check('typed' in bcmd('echo typed') and 'cat:' not in bcmd('echo x'), 'a background program cannot read the console (the shell keeps the keyboard)')
bcmd('kill ' + str(bg1))
o = bcmd('ps')
check(len(re.findall(r'\n\s*\d+\s+(?:receive|ready|running)', o)) == 8, 'the background program is gone after kill (8 tasks again)', o)

# ---- stk: the unused stack of the system servers (the kernel looks at their memory: mk_tinfo with ti.stk)
o = s.cmd('stk')
rows = re.findall(r'\n\s*([1-5]) 1000-[0-9a-f]{4}\s+(\d+) \(the run ends (\d+) bytes below the top\)', o)
check(len(rows) == 5 and all(int(r[1]) > 500 for r in rows), 'stk: the five servers (TTY DISK FS PM MM) show a big unused stack', o)
check('MK09: mm      ' in s.buf and ' frames of 4 KB for programs' in s.buf, 'the boot messages say that the memory manager is up (MK09: mm ... frames)', s.buf[:600])

# ---- ^C stops the foreground program
s.send('spin\r')
check(s.expect('spinning', 20) is not None, 'spin starts')
time.sleep(0.2)
s.send('\x03')
check(s.expect(PROMPT, 20) is not None, '^C stops a running program: the shell is back')
o = s.cmd('ps')
check('spin' not in o and len(re.findall(r'\n\s*\d+\s+(?:receive|ready|running)', o)) == 8, 'the stopped program is gone from the task list', o)

# ---- the file system server as compiled for the YSD9000, with random operations (apps/fstest.c); a big file through the overlay
o = s.cmd('fstest 7 70', 300)
o += s.cmd('fstest 12 40', 300)
check(o.count('fstest: ok') == 2, 'fstest: random file operations, a 60 entry directory and a 70000 byte file, two runs', o[-600:])
check('FSTEST' not in s.cmd('ls /'), 'the test files of fstest are gone')

# ---- the soft floating point and the BASIC (taken over from sim09: the same checks)
o = s.cmd('sfptest', 600)
check('sfp ok' in o, 'sfptest: the soft floating point (C) agrees with the float of the PC on 300 vectors', o[-600:])


def basic_run(*cmds, args=''):
    start = len(s.buf)
    s.send('basic %s\r' % args)
    s.expect('Ok', 60)
    for c in cmds:
        s.send(c + '\r')
        s.expect('Ok', 120)
    s.send('bye\r')
    s.expect(PROMPT, 30)
    return s.buf[start:]


out = basic_run(
    'PRINT 1+2, 10/4, 2^10, -5, 0.0458*5, 1/3',
    'A=3:B=4:PRINT SQR(A*A+B*B), INT(-2.5), ABS(-7), SGN(-3)',
    'PRINT SIN(1), COS(1), ATN(1), EXP(1), LOG(10)',
    'PRINT "ab"+"cd"; LEN("hello"); ASC("A"); CHR$(66); LEFT$("abcdef",2); RIGHT$("abcdef",2); MID$("abcdef",3,2)',
    'IF 1<2 AND 2<3 THEN PRINT "yes" ELSE PRINT "no"',
    'FOR I=1 TO 3: PRINT I;: NEXT I',
    'DIM A(5): FOR I=0 TO 5: A(I)=I*I: NEXT I: PRINT A(4)',
    '10 FOR I=1 TO 3: GOSUB 100: NEXT I: END',
    '100 PRINT I*10;: RETURN',
    'RUN',
    'NEW', '20 DATA 5,6,7', '30 READ X: READ Y: PRINT X; Y', 'RUN',
    'PRINT 1E10, 123456789, 1.5E-7, 100000, 1000000, 10000000',
    'PRINT 1/0',
    'A = = 3',
    'SAVE "/t.bas"', 'NEW', 'LOAD "/t.bas"', 'LIST 10-20')
check(re.search(r'PRINT 1\+2.*\n 3\s+2\.5\s+1024\s+-5\s+0\.229\s+0\.333333', out) is not None, 'BASIC: arithmetic and the number format', out[-3000:])
check(re.search(r'\n 5\s+-3\s+7\s+-1\s', out) is not None, 'BASIC: SQR INT ABS SGN')
check('0.841471' in out and '0.540302' in out and '0.785398' in out and '2.71828' in out and '2.30259' in out, 'BASIC: SIN COS ATN EXP LOG')
check('abcd 5  65 Bab' in out or re.search(r'abcd 5\s+65\s+Babefcd', out) is not None, 'BASIC: string functions', out[-2500:])
check(re.search(r'\nyes\n', out) is not None, 'BASIC: IF ... THEN ... ELSE with AND')
check(re.search(r'\n 1\s+2\s+3\s*\n', out) is not None, 'BASIC: FOR / NEXT')
check(re.search(r'\n 16 \n', out) is not None, 'BASIC: arrays')
check(re.search(r'\n 10\s+20\s+30\s*\n', out) is not None, 'BASIC: GOSUB / RETURN and RUN')
check(re.search(r'\n 5  6 \n', out) is not None, 'BASIC: DATA / READ')
check('1E+10' in out and '1.23457E+08' in out and '1.5E-07' in out and ' 100000 ' in out and '1E+06' in out and '1E+07' in out, 'BASIC: big and small numbers')
check('?Division by zero' in out and '?Syntax error' in out, 'BASIC: error messages')
check(re.search(r'LIST 10-20\s+20 DATA 5,6,7', out) is not None, 'BASIC: SAVE, NEW, LOAD and LIST')
s.cmd('rm /t.bas')
o = s.cmd('basic /bas/tfor.bas', 120)
want = [' 5050', ' 55', ' 28  4', ' 4  5', ' 3', ' 1  6', ' 6', ' 820', ' 820', ' 7 -4', '-36', ' 70000  70001', ' 6', 'a', 'c', ' 1', 'two', ' 3', 'xs', 'ye']
got = [l.rstrip() for l in o.replace('\r', '').split('\n')]
i = got.index(want[0]) if want[0] in got else -1
check(i >= 0 and got[i:i + len(want)] == want, 'BASIC: FOR / NEXT (steps of 1 and -1 on whole numbers, a changed control variable, STEP .5, empty ranges, NEXT J,I), IF / ELSE and GOTO give the same answers as before the speed-ups', o[-900:])
start = len(s.buf)
s.send('basic /bas/mandel.bas\r')
s.expect('000111111111111111112222222233445C      643332222111110000000000000000000000000', 300)
mandel = s.buf[start:]
s.send('\x03')                                             # (BASIC 1.3: ^C breaks the program: ?Break in n; a program that was started from the command line ends there)
brk = s.expect('Break in \\d+', 30)
check(brk is not None and s.expect(PROMPT, 30) is not None, 'BASIC 1.3: ^C breaks a running program (?Break in n)')
# ... and in the interpreter the program stops and BASIC goes on at Ok (a ^C there ends BASIC as before)
s.send('basic\r')
s.expect('Ok', 30)
s.send('10 PRINT 1;\r20 GOTO 10\rRUN\r')
time.sleep(1)
s.send('\x03')
check(s.expect('Break in 20|Break in 10', 30) is not None and s.expect('Ok', 30) is not None, 'BASIC 1.3: ^C breaks a program and BASIC goes on at Ok')
s.send('PRINT 6*7\r')
check(s.expect(' 42', 20) is not None, 'BASIC: it works after the break')
s.send('bye\r')
s.expect(PROMPT, 30)
check('000000011111111111111111122222233347E7AB322222111100000000000000000000000000000' in mandel and
      '000001111111111111111122222222333557BF75433222211111000000000000000000000000000' in mandel, 'BASIC: mandel.bas draws the first rows of the Mandelbrot set correctly', mandel[-600:])

# ---- dhrystone, the numbers of the benchmark are the ones of Dhrystone 2.1
o = s.cmd('dhry 100', 300)
check('Dhrystone checks OK' in o and 'WRONG' not in o, 'dhry: the final values of Dhrystone 2.1 are right', o[-600:])

# ---- osbench, the benchmark that SORA has too: every test gives the right result
o = s.cmd('osbench', 300)
check('osbench: OK' in o and 'ERROR' not in o and 'n/a' not in o and 'proc.run' in o, 'osbench: all tests ran with the right results', o[-900:])
o = s.cmd('ps')
check(len(re.findall(r'^ *\d+ (?:ready|receive|running|send|sleep)', o, re.M)) == 8 and 'OSBENCH.TMP' not in s.cmd('ls /'), 'osbench: no server and no file is left', o)

# ---- shutdown
s.send('shutdown\r')
rc = s.close()
check(rc == 0, 'shutdown powers the simulator off (exit code 0)', 'rc=%s' % rc)

# ---- YSD8003A: DISK writes to the card; the changes are in the image file (-sdw) and survive a restart, also on a YSD8003
work = tempfile.mkdtemp(prefix='mk09t_')
img = os.path.join(work, 'card.img')
shutil.copy(IMG, img)
w = Sim(img=img, extra=['-sd', '8003a', '-sdw'])
boot_sim(w)
w.cmd('echo persistent data >/keep.txt')
w.cmd('mkdir /sub')
w.cmd('cp /keep.txt /sub/copy.txt')
check('persistent data' in w.cmd('cat /sub/copy.txt'), 'YSD8003A: files are created through DISK writes to the card')
w.send('shutdown\r')
w.close()
for mode in (['-sd', '8003'], ['-sd', '8003a']):
    w = Sim(img=img, extra=mode)
    boot_sim(w)
    o = w.cmd('cat /keep.txt') + w.cmd('cat /sub/copy.txt') + w.cmd('ls /sub')
    check(o.count('persistent data') == 2 and 'COPY.TXT' in o, 'the files written to the card are there after a restart (%s)' % mode[1], o)
    w.send('shutdown\r')
    w.close()
shutil.copy(IMG, os.path.join(work, 'card2.img'))
w = Sim(img=os.path.join(work, 'card2.img'), extra=['-sd', '8003a', '-sdro'])
boot_sim(w)
o = w.cmd('echo x >/ro.txt')
check('/ro.txt: error 1' in o, 'a write protected card refuses writes (E_PERM)', o)
check('RO.TXT' not in w.cmd('ls /'), 'nothing is created on a write protected card')
w.send('shutdown\r')
w.close()
shutil.rmtree(work, ignore_errors=True)

# ---- the disk server sleeps until the interrupt of the storage controller (MK09 1.19): a program that computes all the time (spin &) does not slow down
# a file copy.  With the disk server spinning on SD_STAT (1.18) the copy of /bin/jwp.mx took 8.7 s next to spin and 4.9 s alone; now 5.3 s next to spin.
aimg = os.path.join(tempfile.mkdtemp(prefix='mk09a_'), 'async.img')
shutil.copy(IMG, aimg)
w = Sim(img=aimg, extra=['-sd', '8003a', '-sdw'])
boot_sim(w)
w.send('spin &\r')
time.sleep(2)
w.send('time cp /bin/jwp.mx /x.tmp\r')
o = w.expect(r'real\s+\d+m\d+\.\d\ds', 300) or ''
m = re.search(r'real\s+(\d+)m(\d+)\.(\d\d)s', o)
t = int(m.group(1)) * 60 + int(m.group(2)) + int(m.group(3)) / 100.0 if m else 999
check(m is not None and t < 7.0, 'async disk: a file copy next to a program that spins takes %.2f s (< 7 s; with the disk server spinning on the card it took 8.7 s)' % t, o)
w.send('shutdown\r')
w.close()
sys.path.insert(0, os.path.join(MK, 'tools'))
import fatget as fatget_async                                         # noqa: E402
data = open(aimg, 'rb').read()
check(fatget_async.fat_read(data, '/x.tmp') == fatget_async.fat_read(data, '/bin/jwp.mx') != b'', 'async disk: the copy (written to the card while spin was running) is the same as the file')
shutil.rmtree(os.path.dirname(aimg), ignore_errors=True)

# ---- a volume of 128MB with a file of 36MB, copied to 72MB (the limits were 32MB for both: block numbers of 16 bit; MK09 1.18)
import random
sys.path.insert(0, os.path.join(MK, 'tools'))
import fatget as fatget_big                                           # noqa: E402
work = tempfile.mkdtemp(prefix='mk09b_')
bigdata = random.Random(6).randbytes(36 * 1024 * 1024 + 777)
tree = os.path.join(work, 'tree')
shutil.copytree(os.path.join(MK, 'build', 'tree'), tree, ignore=shutil.ignore_patterns('skk'))
open(os.path.join(tree, 'huge.bin'), 'wb').write(bigdata)
bimg = os.path.join(work, 'big.img')
subprocess.run([sys.executable, '-X', 'utf8', os.path.join(MK, 'tools', 'mkdisk.py'), '-o', bimg, '--boot', os.path.join(MK, 'build', 'boot.img'),
                '--map', os.path.join(MK, 'build', 'kernel.map'), '--size-mb', '128', tree], check=True, stdout=subprocess.DEVNULL)
shutil.rmtree(tree)
w = Sim(img=bimg, extra=['-sd', '8003a', '-sdw'])
boot_sim(w)
o = w.cmd('cp /huge.bin /huge2.bin', 3000) + w.cmd('ls /') + w.cmd('df')
check('HUGE2.BIN' in o and re.search(r'cluster 4096 bytes, \d+ clusters, \d+ free \(\d+ [KM]B free of 12\d MB\)', o) is not None,
      'a volume of 128MB: ls shows the copy of the 36MB file, df the size of the volume (in MB)', o[-500:])
w.send('shutdown\r')
w.close()
data = open(bimg, 'rb').read()
check(fatget_big.fat_read(data, '/huge.bin') == bigdata and fatget_big.fat_read(data, '/huge2.bin') == bigdata, 'cp copies a file of 36MB (more than 32MB) intact on a volume of 128MB')
vol = os.path.join(work, 'vol.img')
open(vol, 'wb').write(data[2048 * 512:])
fs = subprocess.run(['fsck.fat', '-n', vol], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=dict(os.environ, LC_ALL='C'))
check(fs.returncode == 0, 'fsck.fat finds the volume of 128MB consistent', fs.stdout.decode('latin-1'))
shutil.rmtree(work, ignore_errors=True)

# ---- the development tools on MK09 (dev/as9.c, ld9.c, ar9.c: as, ld, ar in /BIN): the files they write are compared with those of the cross tools
sys.path.insert(0, os.path.join(MK, 'tools'))
import yofnorm, fatget                                                  # noqa: E402
work = tempfile.mkdtemp(prefix='mk09d_')
img = os.path.join(work, 'card.img')
shutil.copy(IMG, img)
w = Sim(img=img, extra=['-sd', '8003a', '-sdw'])
boot_sim(w)
o = w.cmd('as -o /t1.o /dev/t1.s') + w.cmd('as -o /t2.o /dev/t2.s') + w.cmd('as -o /t3.o /dev/t3.s') + w.cmd('as -o /fpa.o /dev/fpa.s', 300)
check(o.count('stopped') == 0 and 'error' not in o and 'memory' not in o, 'as: assembles a small program, a call into a library and the soft floating point (11 KB of source)', o)
o = w.cmd('ar rc /libh.a /t3.o') + w.cmd('ar t /libh.a')
check('t3.o' in o and 'error' not in o, 'ar: makes an archive and lists it', o)
o = w.cmd('ld -T /dev/t1.ld -f bin -o /t2 -L/ -lh /t2.o') + w.cmd('ld -T /dev/t1.ld -f hex -o /t1 -m /t1.map /t1.o') + w.cmd('ld -T /dev/t1.ld -f yxe -o /t1.yxe /t1.o')
check('error' not in o and 'stopped' not in o, 'ld: links with a library (-L -l), writes bin, hex, yxe and a map', o)
o = w.cmd('source /dev/hello.sh', 120)
check('hello from MK09 (assembled and linked on MK09)' in o and 'error' not in o and 'stopped' not in o, 'as + ld -f mx make a program on MK09 and it runs', o)
o = w.cmd('cc -o /hi /dev/hi.c', 600) + w.cmd('/hi a b')
clean = sum(1 for ch in o if ord(ch) < 32 and ch not in '\r\n\t') == 0                  # (a pass that overran its stack once printed garbage to the console)
check(clean and 'arg 0: /hi' in o and 'arg 2: b' in o and 'fib(15) = 610' in o and 'cc:' not in o, 'cc compiles a C program on MK09 (cpp, cc1, cg, as, ld in turn) and the program runs', o)
o = w.cmd('cc -o /hip /dev/hip.pas', 600) + w.cmd('/hip')
check(sum(1 for ch in o if ord(ch) < 32 and ch not in '\r\n\t') == 0 and 'Pascal on MK09' in o and '10 primes up to 30' in o and 'fib(15) = 610' in o and 'cc:' not in o, 'cc compiles a Pascal program on MK09 (pas1, inl, cg, as, ld in turn) and the program runs', o)
o = w.cmd('cc -c /nosuch.c')
check('cc:' in o or 'cannot' in o, 'cc reports a missing source file', o)
o = w.cmd('ld -T /nosuch.ld -f bin -o /x /t1.o')
check('cannot read linker script' in o, 'ld reports a missing linker script', o)
o = w.cmd('as -o /bad.o /nosuch.s')
check("cannot open 'nosuch.s'" in o or 'cannot open' in o, 'as reports a missing source file', o)
w.send('shutdown\r')
w.close()
data = open(img, 'rb').read()
host = os.path.join(work, 'host')
os.makedirs(host)
BIN = os.path.join(TOP, 'bin')
def run_host(*a):
    return subprocess.run(list(a), capture_output=True).returncode
ok = True
detail = ''
for name, src in (('t1', 'dev/t1.s'), ('t2', 'dev/t2.s'), ('t3', 'dev/t3.s'), ('fpa', 'dev/fpa.s')):
    run_host(os.path.join(BIN, 'ysd-as'), '-o', os.path.join(host, name + '.o'), os.path.join(MK, 'disk', src))
    mine = fatget.fat_read(data, '/%s.o' % name)
    if mine is None:
        ok = False; detail += name + '.o missing\n'; continue
    open(os.path.join(work, 'm_%s.o' % name), 'wb').write(mine)
    if yofnorm.norm(os.path.join(work, 'm_%s.o' % name)) != yofnorm.norm(os.path.join(host, name + '.o')):
        ok = False; detail += name + '.o differs\n'
check(ok, 'as on MK09 writes the same objects as the cross assembler (sections, symbols and relocations)', detail)
run_host(os.path.join(BIN, 'ysd-ar'), 'rc', os.path.join(host, 'libh.a'), os.path.join(host, 't3.o'))
check(fatget.fat_read(data, '/libh.a') == open(os.path.join(host, 'libh.a'), 'rb').read(), 'ar on MK09 writes the same archive as the cross archiver')
ld = os.path.join(BIN, 'ysd-ld')
tld = os.path.join(MK, 'disk', 'dev', 't1.ld')
run_host(ld, '-T', tld, '-f', 'bin', '-o', os.path.join(host, 't2'), '-L' + host, '-lh', os.path.join(host, 't2.o'))
run_host(ld, '-T', tld, '-f', 'hex', '-o', os.path.join(host, 't1'), '-m', os.path.join(host, 't1.map'), os.path.join(host, 't1.o'))
run_host(ld, '-T', tld, '-f', 'yxe', '-o', os.path.join(host, 't1.yxe'), os.path.join(host, 't1.o'))
same = all(fatget.fat_read(data, '/' + n) == open(os.path.join(host, n), 'rb').read() for n in ('t2.bin', 't1.hex', 't1.map', 't1.yxe'))
check(same, 'ld on MK09 writes the same bin, hex, map and yxe files as the cross linker')
shutil.rmtree(work, ignore_errors=True)

# ---- fast input (paste): the receiver interrupt keeps the 16 character FIFO from overflowing (the simulator runs without -F:
# a character that finds the FIFO full is lost, as in the hardware)
paste_dir = tempfile.mkdtemp(prefix='mk09p_')
line = 'echo ' + ''.join(chr(97 + i % 26) for i in range(70))
open(os.path.join(paste_dir, 'in.txt'), 'w').write(line + '\rls /\r' + line + '\rshutdown\r')
p = subprocess.run([SIM, '-R', '12000000', '-S', IMG, '-i', os.path.join(paste_dir, 'in.txt'), '-c', '300000000', LOADER],
                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, timeout=120)
o = p.stdout.decode('utf-8', 'replace').replace('\r', '')
check(o.count(line[5:]) == 4 and 'BIN/' in o, 'two 75 character lines typed at 9600 baud speed arrive complete (echo and the output of echo)', o[-500:])
check('RX overruns' not in o, 'the receiver FIFO did not overflow (interrupt driven console input)', o[-300:])
# eight short commands pasted at once: the console server writes the echo and the output (9600 baud, polled) and must still empty the FIFO
line8 = 'echo ' + ''.join(chr(97 + i % 26) for i in range(24))
open(os.path.join(paste_dir, 'in8.txt'), 'w').write((line8 + '\r') * 8 + 'shutdown\r')
p = subprocess.run([SIM, '-R', '12000000', '-S', IMG, '-i', os.path.join(paste_dir, 'in8.txt'), '-c', '400000000', LOADER],
                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, timeout=180)
o = p.stdout.decode('utf-8', 'replace').replace('\r', '')
check(o.count(line8[5:]) == 16 and 'RX overruns' not in o, 'eight commands pasted at once at 9600 baud speed all run (echo and output: 16 copies)', o[-600:])
shutil.rmtree(paste_dir, ignore_errors=True)

# ---- reboot: the shell command resets the system (YSD8F00 RESET), MK09 boots again from the card and works
rb_dir = tempfile.mkdtemp(prefix='mk09r_')
open(os.path.join(rb_dir, 'in.txt'), 'w').write('reboot\r' + '\r' * 600 + 'ls /\rshutdown\r')
p = subprocess.run([SIM, '-q', '-P', '40000', '-R', '12000000', '-S', IMG, '-i', os.path.join(rb_dir, 'in.txt'), '-c', '900000000', LOADER],
                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, timeout=900)
o = p.stdout.decode('utf-8', 'replace').replace('\r', '')
check(o.count('MK09: kernel') == 2 and 'BIN/' in o.split('MK09: kernel')[-1], 'the reboot command resets the system: MK09 boots a second time and runs ls', o[-400:])
shutil.rmtree(rb_dir, ignore_errors=True)

print('%d checks, %d failed' % (total, fails))
sys.exit(1 if fails else 0)
