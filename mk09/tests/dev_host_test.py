#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Tests of the development tools of MK09 (mk09/dev: as9.c, ld9.c, ar9.c) built for the PC: they must write the same files as the cross tools (bin/ysd-as,
ysd-ld, ysd-ar).  The objects are compared as text (yofnorm.py: sections, symbols and relocations; the order of the symbols and relocations is
free), the archives, the images and the maps byte by byte.      Run `make` in the top directory and in mk09/ first.      Run:  tests/dev_host_test.py [-v]

The same programs, built for MK09, are tested on the simulator in tests/mk09_test.py (a few files and the same comparisons)."""
import os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
MK = os.path.dirname(HERE)
TOP = os.path.dirname(MK)
BIN = os.path.join(TOP, 'bin')
VERBOSE = '-v' in sys.argv
sys.path.insert(0, os.path.join(MK, 'tools'))
import yofnorm                                                          # noqa: E402

fails = total = 0


def check(cond, what, detail=''):
    global fails, total
    total += 1
    fails += not cond
    if VERBOSE or not cond:
        print(('PASS ' if cond else 'FAIL ') + what)
        if not cond and detail:
            print('     ' + detail.replace('\n', '\n     ')[-800:])


for t in ('ysd-as', 'ysd-ld', 'ysd-ar', 'ysd-cc'):
    if not os.path.exists(os.path.join(BIN, t)):
        print('SKIP: make in the top directory first (%s)' % t)
        sys.exit(0)
work = tempfile.mkdtemp(prefix='devhost_')
tools = {}
for name, src in (('as', 'as9.c'), ('ld', 'ld9.c'), ('ar', 'ar9.c'), ('cpp', 'cpp9.c'), ('cc1', 'cc1.c'), ('inl', 'inl9.c'), ('pas1', 'pas1.c'), ('cg', 'cg9.c')):
    exe = os.path.join(work, name + '9')
    r = subprocess.run(['gcc', '-O1', '-std=gnu99', '-w', '-I' + os.path.join(TOP, 'src', 'common'), '-I' + os.path.join(MK, 'dev'), '-o', exe, os.path.join(MK, 'dev', src)],
                       capture_output=True, text=True)
    check(r.returncode == 0, 'the %s of MK09 (dev/%s) builds for the PC' % (name, src), r.stderr)
    tools[name] = exe
if fails:
    sys.exit(1)


def run(*a, **kw):
    return subprocess.run(list(a), capture_output=True, text=True, **kw)


# ---- the assembler: every assembly file of the repository, and the output of the C compiler for a number of C files
sources = [l for l in subprocess.run(['git', 'ls-files', '*.s'], cwd=TOP, capture_output=True, text=True).stdout.split() if l]
cdir = os.path.join(work, 'c')
os.makedirs(cdir)
cflags = ['-O2', '-I' + os.path.join(TOP, 'lib', 'include'), '-I' + os.path.join(TOP, 'src', 'common'), '-I' + os.path.join(MK, 'include'), '-I' + os.path.join(MK, 'dev', 'include'),
          '-I' + os.path.join(TOP, 'os', 'user')]
ncc = 0
for rel in ('lib/stdlib.c', 'lib/string.c', 'lib/ctype.c', 'lib/os_fs2.c', 'lib/os_priv.c', 'mk09/apps/life.c', 'mk09/apps/ls.c', 'mk09/apps/grep.c', 'mk09/lib/mk_printf.c',
            'mk09/lib/mk_str.c', 'mk09/dev/hosted_fmt.c', 'tests/c/t_str.c', 'tests/c/t_ptr.c', 'tests/c/t_struct.c', 'tests/c/t_misc.c', 'tests/c/hello.c'):
    src = os.path.join(TOP, rel)
    if not os.path.exists(src):
        continue
    out = os.path.join(cdir, rel.replace('/', '_')[:-2] + '.s')
    if run(os.path.join(BIN, 'ysd-cc'), '-S', '-o', out, src, *cflags).returncode == 0:
        sources.append(out)
        ncc += 1
check(ncc >= 8, 'the C compiler gives the assembler something to read (%d C files compiled to assembly)' % ncc)
incs = ['-I' + os.path.join(TOP, d) for d in ('forth', 'fpga/boot', 'mk09/build')]
bad = []
n = 0
for s in sources:
    path = s if os.path.isabs(s) else os.path.join(TOP, s)
    a, b = os.path.join(work, 'a.o'), os.path.join(work, 'b.o')
    for f in (a, b):
        if os.path.exists(f):
            os.remove(f)
    ra = run(os.path.join(BIN, 'ysd-as'), *incs, '-o', a, path, cwd=TOP)
    rb = run(tools['as'], *incs, '-o', b, path, cwd=TOP)
    n += 1
    if ra.returncode != rb.returncode:
        bad.append('%s: exit %d / %d' % (s, ra.returncode, rb.returncode))
    elif ra.returncode == 0 and yofnorm.norm(a) != yofnorm.norm(b):
        bad.append('%s: the objects differ' % s)
    elif ra.returncode != 0 and ra.stderr.replace(TOP + '/', '') != rb.stderr.replace(TOP + '/', ''):
        bad.append('%s: the messages differ' % s)
check(not bad, 'as: %d files (hand written assembly with macros, .rept, includes; compiler output) give the same objects as the cross assembler' % n, '\n'.join(bad))

# ---- the linker: the programs of MK09 and others, in several formats; the archiver
B = os.path.join(MK, 'build')
RT = [os.path.join(TOP, 'build', 'lib', 'rt.o'), os.path.join(TOP, 'build', 'lib', 'rts.o')]
LIBC = os.path.join(TOP, 'build', 'lib', 'libc.a')
cases = []
for app in ('basic', 'jwp', 'cat', 'cp', 'ls', 'grep', 'sh', 'echo', 'hd'):
    objs = [os.path.join(B, 'crt0app.o'), os.path.join(B, app + '.o')] + ([os.path.join(B, 'sfpa.o')] if app == 'basic' else []) + [os.path.join(B, 'libmk.a')] + RT
    if all(os.path.exists(o) for o in objs):
        cases.append((app + '.bin', ['-T', os.path.join(B, 'mod.ld'), '-f', 'bin'] + objs))
if os.path.exists(os.path.join(B, 'dev_as.o')):
    cases.append(('as', ['-T', os.path.join(B, 'mod.ld'), '-f', 'bin', os.path.join(B, 'crt0app.o'), os.path.join(B, 'dev_as.o'), os.path.join(B, 'hio_as.o'),
                          os.path.join(B, 'libhosted.a'), os.path.join(B, 'libmk.a'), LIBC] + RT))
if all(os.path.exists(os.path.join(B, f)) for f in ('entry.o', 'arch.o', 'kernel.o', 'bsp.o', 'kernel.ld')):
    cases.append(('kernel', ['-T', os.path.join(B, 'kernel.ld'), '-f', 'bin'] + [os.path.join(B, f) for f in ('entry.o', 'arch.o', 'kernel.o', 'bsp.o', 'libmk.a')] + RT))
for fmt in ('hex', 'yxe'):
    cases.append(('basic.' + fmt, ['-T', os.path.join(B, 'mod.ld'), '-f', fmt, os.path.join(B, 'crt0app.o'), os.path.join(B, 'basic.o'), os.path.join(B, 'sfpa.o'), os.path.join(B, 'libmk.a')] + RT))
bad = []
for name, args in cases:
    outs = {}
    for who, exe in (('a', os.path.join(BIN, 'ysd-ld')), ('b', tools['ld'])):
        d = os.path.join(work, who)
        os.makedirs(d, exist_ok=True)
        r = run(exe, '-o', os.path.join(d, name.split('.')[0]), '-m', os.path.join(d, name.split('.')[0] + '.map'), *args)
        outs[who] = (r.returncode, r.stderr, [open(os.path.join(d, f), 'rb').read() if os.path.exists(os.path.join(d, f)) else None
                                              for f in sorted(os.listdir(d)) if f.startswith(name.split('.')[0])])
    if outs['a'] != outs['b']:
        bad.append(name)
check(cases and not bad, 'ld: %d links (programs of MK09, the kernel; bin, hex, yxe; with the map) give the same files as the cross linker' % len(cases), ' '.join(bad))
# the MX format of ld9 is what tools/mkmx.py makes of the bin file and the map
mx = os.path.join(work, 'mx.mx')
objs = [os.path.join(B, 'crt0app.o'), os.path.join(B, 'basic.o'), os.path.join(B, 'sfpa.o'), os.path.join(B, 'libmk.a')] + RT
ra = run(tools['ld'], '-T', os.path.join(B, 'mod.ld'), '-f', 'mx', '-s', '2000', '-o', mx, *objs)
run(os.path.join(BIN, 'ysd-ld'), '-T', os.path.join(B, 'mod.ld'), '-f', 'bin', '-o', os.path.join(work, 'ref'), '-m', os.path.join(work, 'ref.map'), *objs)
run(sys.executable, os.path.join(MK, 'tools', 'mkmx.py'), os.path.join(work, 'ref.bin'), os.path.join(work, 'ref.map'), os.path.join(work, 'ref.mx'), '--stack', '2000')
check(ra.returncode == 0 and open(mx, 'rb').read() == open(os.path.join(work, 'ref.mx'), 'rb').read(), 'ld -f mx writes the MX file that tools/mkmx.py makes from the bin file and the map', ra.stderr)
# errors: undefined symbol, multiple definition, missing entry
# (the files are copied to the short work directory: ld9 cuts a message at 200 bytes, so a long path of the project would make it differ from ysd-ld)
errs = []
short = {}
for f in (os.path.join(TOP, 'os', 'ld', 'bare.ld'), os.path.join(B, 'mod.ld'), os.path.join(B, 'basic.o'), os.path.join(B, 'crt0app.o')):
    short[os.path.basename(f)] = shutil.copy(f, work)
bare_ld, mod_ld, basic_o, crt0_o = (short[n] for n in ('bare.ld', 'mod.ld', 'basic.o', 'crt0app.o'))
for args in (['-T', bare_ld, basic_o], ['-T', mod_ld, crt0_o, crt0_o], ['-T', mod_ld, '-e', 'nosuch', crt0_o], ['-T', os.path.join(work, 'nosuch.ld'), crt0_o]):
    ra = run(os.path.join(BIN, 'ysd-ld'), '-o', os.path.join(work, 'e1'), *args)
    rb = run(tools['ld'], '-o', os.path.join(work, 'e2'), *args)
    if ra.returncode != rb.returncode or ra.stderr.replace(work, '') != rb.stderr.replace(work, ''):
        errs.append(' '.join(args)[-60:] + ' -> ' + ra.stderr[:60] + ' / ' + rb.stderr[:60])
check(not errs, 'ld: the error messages (undefined symbol, multiple definition, missing entry or script) and exit codes are those of the cross linker', '\n'.join(errs))
members = [os.path.join(B, 'crt0app.o'), os.path.join(B, 'basic.o'), os.path.join(B, 'sfpa.o')]
run(os.path.join(BIN, 'ysd-ar'), 'rc', os.path.join(work, 'a.a'), *members)
run(tools['ar'], 'rc', os.path.join(work, 'b.a'), *members)
la, lb = run(os.path.join(BIN, 'ysd-ar'), 't', os.path.join(work, 'a.a')).stdout, run(tools['ar'], 't', os.path.join(work, 'b.a')).stdout
check(open(os.path.join(work, 'a.a'), 'rb').read() == open(os.path.join(work, 'b.a'), 'rb').read() and la == lb and 'sfpa.o' in la, 'ar: the archive and the list are those of the cross archiver')
r = run(tools['ar'], 'rc', os.path.join(work, 'c.a'), os.path.join(TOP, 'README.md'))
check(r.returncode != 0 and not os.path.exists(os.path.join(work, 'c.a')), 'ar refuses a file that is not an object and leaves no archive', r.stderr)


# ---- the C compiler (cpp, cc1, inl, cg): the programs of tests/c, compiled for the bare machine, run on the simulator and print PASS
def cc9(src, out, cflags=()):
    """C file -> assembly with the three passes; returns the error text or None"""
    i, ir = out + '.i', out + '.ir'
    for cmd in ([tools['cpp'], '-o', i] + list(cflags) + [src], [tools['cc1'], '-o', ir, i], [tools['inl'], '-o', ir + 'o', ir], [tools['cg'], '-o', out + '.s', ir + 'o']):
        r = run(*cmd)
        if r.returncode:
            return (r.stderr or 'failed')[:300]
    return None

bare = [os.path.join(TOP, 'build', 'lib', f) for f in ('crt0_bare.o', 'libbare.a', 'libc.a')]
if all(os.path.exists(f) for f in bare):
    bad = []
    names = ('t_ctrl', 't_arith', 't_long', 't_ptr', 't_str', 't_struct', 't_static', 't_vararg', 't_opt2', 't_misc', 't_regs', 't_strasm', 't_inline')
    for n in names:
        o = os.path.join(work, 'cc_' + n)
        e = cc9(os.path.join(TOP, 'tests', 'c', n + '.c'), o, ['-I' + os.path.join(TOP, 'lib', 'include'), '-I' + os.path.join(TOP, 'tests', 'c')])
        if e:
            bad.append(n + ': ' + e)
            continue
        if run(os.path.join(BIN, 'ysd-as'), '-o', o + '.o', o + '.s').returncode or run(os.path.join(BIN, 'ysd-ld'), '-T', os.path.join(TOP, 'os', 'ld', 'bare.ld'), '-o', o, bare[0], o + '.o', bare[1], bare[2]).returncode:
            bad.append(n + ': as or ld failed')
            continue
        r = run(os.path.join(BIN, 'ysd-sim'), '-q', '-c', '200000000', o + '.hex')
        if r.stdout.strip() != 'PASS':
            bad.append('%s: %s' % (n, (r.stdout or r.stderr).strip()[:80]))
    check(not bad, 'cc: %d programs of tests/c (control flow, arithmetic, long, pointers, strings, structs, static data, varargs ...) compiled by cpp + cc1 + inl + cg run and print PASS' % len(names), '\n'.join(bad))
    bad = []
    n = 0
    for f in sorted(os.listdir(os.path.join(MK, 'apps'))):
        if not f.endswith('.c') or f in ('faults.c', 'sfptest.c'):
            continue
        n += 1
        e = cc9(os.path.join(MK, 'apps', f), os.path.join(work, 'app_' + f[:-2]), ['-Dmain=mk_main', '-I' + os.path.join(MK, 'include'), '-I' + os.path.join(TOP, 'lib', 'include')])
        if e or run(os.path.join(BIN, 'ysd-as'), '-o', os.path.join(work, 'app.o'), os.path.join(work, 'app_' + f[:-2] + '.s')).returncode:
            bad.append(f + ': ' + (e or 'as failed'))
    check(not bad, 'cc: the %d programs of mk09/apps (but faults.c, which has inline assembly) compile and assemble' % n, '\n'.join(bad))
    # ---- Pascal (pas1, inl, cg): the programs of tests/pas run on the simulator and write what the .out file says (the input comes from the .in file)
    bad = []
    pdir = os.path.join(TOP, 'tests', 'pas')
    objs = []
    for f in ('mk_pasrt', 'mk_pasnew'):
        o = os.path.join(work, f + '.o')
        if run(os.path.join(BIN, 'ysd-cc'), '-c', '-O2', '-I' + os.path.join(TOP, 'lib', 'include'), os.path.join(MK, 'lib', f + '.c'), '-o', o).returncode:
            bad.append(f + ': the run time does not compile')
        objs.append(o)
    stub = os.path.join(work, 'pstub.c')
    open(stub, 'w').write('extern int mk_main(void); int main(void) { return mk_main(); }\n')
    if run(os.path.join(BIN, 'ysd-cc'), '-c', '-O2', stub, '-o', stub + '.o').returncode:
        bad.append('the stub does not compile')
    pnames = sorted(f[:-4] for f in os.listdir(pdir) if f.endswith('.pas') and f.startswith('t_') and f != 't_err1.pas')
    for n in pnames:
        o = os.path.join(work, 'pas_' + n)
        ok = True
        for cmd in ([tools['pas1'], '-o', o + '.ir', os.path.join(pdir, n + '.pas')], [tools['inl'], '-o', o + '.iro', o + '.ir'], [tools['cg'], '-o', o + '.s', o + '.iro'],
                    [os.path.join(BIN, 'ysd-as'), '-o', o + '.o', o + '.s'],
                    [os.path.join(BIN, 'ysd-ld'), '-T', os.path.join(TOP, 'os', 'ld', 'bare.ld'), '-o', o, bare[0], o + '.o', stub + '.o'] + objs + [bare[1], bare[2]]):
            r = run(*cmd)
            if r.returncode:
                bad.append('%s: %s %s' % (n, os.path.basename(cmd[0]), (r.stderr or r.stdout)[:100]))
                ok = False
                break
        if not ok:
            continue
        inp = os.path.join(pdir, n + '.in')
        r = run(os.path.join(BIN, 'ysd-sim'), '-q', '-c', '200000000', o + '.hex', input=open(inp).read() if os.path.exists(inp) else '')
        want = open(os.path.join(pdir, n + '.out')).read()
        if r.stdout.replace('\r', '') != want:
            bad.append('%s: %r' % (n, r.stdout[:80]))
    check(not bad, 'pas: %d programs of tests/pas (types, statements, procedures, nested procedures, records, arrays, pointers, longint, read / write) compiled by pas1 + inl + cg run and write the expected text' % len(pnames), '\n'.join(bad))
    r = run(tools['pas1'], '-o', os.path.join(work, 'e.ir'), os.path.join(pdir, 't_err1.pas'))
    check(r.returncode != 0 and 'j is not declared' in r.stderr and 'foo is not declared' in r.stderr, 'pas1 reports the errors of a wrong program (undeclared names, a char for an integer)', r.stderr)
else:
    print('SKIP: the C compiler tests need build/lib (make in the top directory)')

import shutil
shutil.rmtree(work, ignore_errors=True)
print('%d checks, %d failed' % (total, fails))
sys.exit(1 if fails else 0)
