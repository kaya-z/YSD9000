#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  tools/npu_ask.py
# Version : 0.5.0
# Date    : 2026-12-03
# History :
#   0.5.0  2026-12-03  Fixed evaluation set tools/chat_eval.txt (question TAB answer, --make-eval writes it, --evalfile reads it: the questions are removed from every row, never trained); --dedup (a question that is in rows of different answers stays in the first row only); --misses (prints the wrong answers).
#   0.4.0  2026-12-03  --only NAME / --exclude NAME: the answers of a part of the topics (the questions of the other topics become "out of scope" examples): /bin/ask without the voice actors, /bin/seiyuu with them only.
#   0.3.0  2026-12-01  ASK4: every answer is stored as "title NUL answer NUL" (the title = the first question of the answer: the program shows the three nearest titles when it is not sure).
#   0.2.0  2026-12-01  --flat: one head for all the answers (the "out of scope" is one more answer); --export writes ASK3 for /bin/ask 0.2.0 (the weights are streamed from RAM frames to the NPU by DMA).
#   0.1.0  2026-12-01  Initial release (the answers are sharded by topic: one hidden layer for all, a router head that picks the topic, a head for every topic that the program loads from the card).
# ============================================================
# Trains and exports the question answering network of /bin/ask with a topic router:
#   x (hashed character 1-3-grams of the question, 0 / 1)  ->  h = ReLU(W1 x + b1)  (INT8, resident in the NPU)
#   router head: h -> a score for every topic (and "out of scope"): picks the topic
#   topic head:  h -> a score for every answer of the topic: picks the answer (the head of the topic is read from the card when the topic changes)
# The topics are the files of tools/chat/*.txt (and the core: tools/chat_corpus.txt with chat_variants.txt).  One line of a topic file: question | question | ... TAB answer.
# The last question of every line that has four or more is held out of the training (the check of the wording that was not seen).
#   python3 tools/npu_ask.py [--F 480] [--H 48] [--epochs 120] [--export build/demo/ask2.bin]
import argparse, glob, math, os, re, struct, sys, zlib
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import npu_chat as C
import npu_intent as I

HERE = os.path.dirname(os.path.abspath(__file__))
UNKNOWN = I.UNKNOWN

def load_topics(hold):
    """-> topics: list of (name, [(answer, [questions])]); held: list of (question, topic index, answer index)"""
    topics = []
    pairs, _ = C.load(os.path.join(HERE, 'chat_corpus.txt'))
    core = {}
    for q, a in pairs: core.setdefault(a, []).append(q)
    topics.append(('core', [(a, qs, len(qs)) for a, qs in core.items()]))
    for f in sorted(glob.glob(os.path.join(HERE, 'chat', '*.txt'))):
        rows = []
        for l in open(f, encoding='utf-8'):
            l = l.rstrip('\n')
            if not l or l.startswith('#') or '\t' not in l: continue
            qs, a = l.split('\t', 1)
            rows.append((a, [q for q in qs.split('|') if q]))
        more = [[] for _ in rows]
        for d in ('chat_extra', 'chat_extra2', 'chat_extra3'):                      # more wordings, one line for every line of the topic file (in the same order)
            ex = os.path.join(HERE, d, os.path.basename(f))
            if not os.path.exists(ex): continue
            lines = [l.rstrip('\n') for l in open(ex, encoding='utf-8') if l.strip() and not l.startswith('#')]
            if len(lines) != len(rows): sys.exit('%s has %d lines, %s has %d answers' % (ex, len(lines), f, len(rows)))
            for i, m in enumerate(lines): more[i] += [q for q in m.split('|') if q]
        rows = [(a, qs + m, len(qs)) for (a, qs), m in zip(rows, more)]
        topics.append((os.path.splitext(os.path.basename(f))[0], rows))
    return topics

def build(topics, F, rng, per, hold, aug=True, extra_neg=()):
    X, T, A, held = [], [], [], []
    for ti, (name, rows) in enumerate(topics):
        for ai, (a, qs, no) in enumerate(rows):
            tr = qs
            if hold and topics[ti][0] != 'core' and no >= 4:                               # the last of the questions of the topic file (not of the added wordings) is held out
                held.append((qs[no - 1], ti, ai)); tr = qs[:no - 1] + qs[no:]
            elif hold and topics[ti][0] != 'core' and len(qs) >= 4:                        # a topic file with fewer than four questions on a line: the last added wording is held out
                held.append((qs[-1], ti, ai)); tr = qs[:-1]
            for q in tr:
                for v in [q] + C.expand(q, rng, per):
                    X.append(I.feats(v, F)); T.append(ti); A.append(ai)
            if aug:                                                    # the answer itself, and its clauses, as questions (the key words of the question are in the answer)
                parts = [a] + [p for p in re.split('[。、]', a) if len(p) >= 4]
                for p_ in parts: X.append(I.feats(p_, F)); T.append(ti); A.append(ai)
    neg = [l.rstrip('\n') for l in open(os.path.join(HERE, 'chat_negative.txt'), encoding='utf-8') if l.strip() and not l.startswith('#')]
    for q in list(neg) + list(extra_neg):
        for v in [q] + C.expand(q, rng, per):
            X.append(I.feats(v, F)); T.append(len(topics)); A.append(-1)
    return np.array(X, np.float32), np.array(T), np.array(A), held

class Net:
    def __init__(self, F, H, topics, rng):
        self.F, self.H = F, H
        self.W1 = (rng.randn(H, F) * math.sqrt(2.0 / 30)).astype(np.float32); self.b1 = np.zeros(H, np.float32)
        nt = len(topics) + 1
        self.Wt = (rng.randn(nt, H) * math.sqrt(1.0 / H)).astype(np.float32); self.bt = np.zeros(nt, np.float32)
        self.Wa = [(rng.randn(len(rows), H) * math.sqrt(1.0 / H)).astype(np.float32) for _, rows in topics]
        self.ba = [np.zeros(len(rows), np.float32) for _, rows in topics]
    def params(self): return [self.W1, self.b1, self.Wt, self.bt] + self.Wa + self.ba
    def hidden(self, X): return np.maximum(X @ self.W1.T + self.b1, 0)

def softmax(z):
    p = np.exp(z - z.max(1, keepdims=True)); return p / p.sum(1, keepdims=True)

def train(net, X, T, A, epochs, rng, nt):
    P = net.params(); m = [np.zeros_like(p) for p in P]; v = [np.zeros_like(p) for p in P]; step = 0
    N = len(X); k = nt - 1
    for ep in range(epochs):
        lr = 3e-3 * (0.5 * (1 + math.cos(math.pi * ep / epochs)) + 0.05)
        perm = rng.permutation(N)
        for i in range(0, N, 128):
            idx = perm[i:i + 128]; x, t, a = X[idx], T[idx], A[idx]
            h = net.hidden(x)
            zt = h @ net.Wt.T + net.bt; pt = softmax(zt); dzt = pt; dzt[np.arange(len(t)), t] -= 1; dzt /= len(t)
            gWt = dzt.T @ h; gbt = dzt.sum(0); dh = dzt @ net.Wt
            gWa = [np.zeros_like(w) for w in net.Wa]; gba = [np.zeros_like(b) for b in net.ba]
            for ti in range(k):
                sel = np.where(t == ti)[0]
                if not len(sel): continue
                za = h[sel] @ net.Wa[ti].T + net.ba[ti]; pa = softmax(za); dza = pa; dza[np.arange(len(sel)), a[sel]] -= 1; dza /= len(t)
                gWa[ti] = dza.T @ h[sel]; gba[ti] = dza.sum(0); dh[sel] += dza @ net.Wa[ti]
            dpre = dh * (h > 0)
            G = [dpre.T @ x, dpre.sum(0), gWt, gbt] + gWa + gba
            step += 1
            for j, (pp, gg) in enumerate(zip(P, G)):
                m[j] = 0.9 * m[j] + 0.1 * gg; v[j] = 0.999 * v[j] + 0.001 * gg * gg
                pp -= lr * (m[j] / (1 - 0.9 ** step)) / (np.sqrt(v[j] / (1 - 0.999 ** step)) + 1e-8)

def pow2(W, top=127): return 2.0 ** math.ceil(math.log2(max(float(np.abs(W).max()), 1e-12) / top))

class Quant:
    """the integers of the NPU: x (0 / xv) -> GEMV bias ReLU shift -> h (0..127) -> heads: GEMV bias OUT32 -> scores"""
    def __init__(self, net, X, thr):
        H = net.H
        self.sw1 = pow2(net.W1); self.W1q = np.clip(np.round(net.W1 / self.sw1), -127, 127).astype(np.int8)
        self.b1q = np.round(net.b1 / self.sw1).astype(np.int64)
        hmax = float(net.hidden(X).max())
        self.sh1 = max(0, int(math.ceil(math.log2(max(hmax / (127 * self.sw1), 1e-12)))))
        sh = 2.0 ** self.sh1 * self.sw1
        def head(W, b):
            s = pow2(W); return np.clip(np.round(W / s), -127, 127).astype(np.int8), np.round(b / (s * sh)).astype(np.int64), int(round(thr / (s * sh)))
        self.Wt, self.bt, self.thr_t = head(net.Wt, net.bt)
        self.heads = [head(W, b) for W, b in zip(net.Wa, net.ba)]
    def hidden(self, x01):
        acc = self.W1q.astype(np.int64) @ x01.astype(np.int64) + self.b1q
        sh = self.sh1
        return np.clip((acc + ((1 << (sh - 1)) if sh else 0)) >> sh, 0, 127)
    def answer(self, x01, nt_unknown):
        """-> (topic, answer) or (-1, -1): the integer computation of /bin/ask"""
        h = self.hidden(x01)
        st = self.Wt.astype(np.int64) @ h + self.bt; o = np.sort(st)[::-1]; k = int(np.argmax(st))
        if k == nt_unknown or o[0] - o[1] < self.thr_t: return -1, -1
        W, b, thr = self.heads[k]
        sa = W.astype(np.int64) @ h + b
        if len(sa) > 1:
            o = np.sort(sa)[::-1]
            if o[0] - o[1] < thr: return -1, -1
        return k, int(np.argmax(sa))

def write_file(path, q, topics, F, H, xv=1):
    """ASK2: header 32 bytes, W1, b1, router head, then the table of the topics (directory) and the blocks of the topics"""
    nt = len(topics)
    hdr = b'ASK2' + struct.pack('<6H', F, H, nt, q.sh1, xv, nt) + struct.pack('<iI', q.thr_t, 0) + b'\0' * 8
    body = q.W1q.tobytes() + q.b1q.astype('<i4').tobytes() + q.Wt.tobytes() + q.bt.astype('<i4').tobytes()
    dir_off = 32 + len(body)
    blocks = []; ents = b''
    pos = dir_off + 16 * nt
    for k, (name, rows) in enumerate(topics):
        W, b, thr = q.heads[k]
        strs = [r[0].encode("utf-8") + b"\0" for r in rows]
        offs = []; o = 4 * len(rows)
        for s in strs: offs.append(o); o += len(s)
        blk = W.tobytes() + b.astype('<i4').tobytes() + struct.pack('<%dI' % len(rows), *offs) + b''.join(strs)
        ents += struct.pack('<IHHii', pos, len(rows), 0, thr, len(W.tobytes()) + 4 * len(rows))
        blocks.append(blk); pos += len(blk)
    hdr = hdr[:20] + struct.pack('<I', dir_off) + hdr[24:]
    with open(path, 'wb') as f: f.write(hdr + body + ents + b''.join(blocks))
    return pos

def flat_data(topics, F, rng, per, hold, aug=True, extra_neg=()):
    """one list of answers: -> rows, X, Y (the last class is "out of scope"), held (question, answer index)"""
    rows = []; off = []
    for _, r in topics: off.append(len(rows)); rows += r
    X, T, A, held = build(topics, F, rng, per, hold, aug, extra_neg)
    nt = len(topics); N = len(rows)
    Y = np.where(T < nt, np.array([off[t] if t < nt else 0 for t in T]) + A, N)
    return rows, X, Y, [(q, off[ti] + ai) for q, ti, ai in held], off

class FlatNet:
    def __init__(self, F, H, N, rng):
        self.W1 = (rng.randn(H, F) * math.sqrt(2.0 / 30)).astype(np.float32); self.b1 = np.zeros(H, np.float32)
        self.W2 = (rng.randn(N, H) * math.sqrt(1.0 / H)).astype(np.float32); self.b2 = np.zeros(N, np.float32)
    def params(self): return [self.W1, self.b1, self.W2, self.b2]

def flat_train(net, X, Y, epochs, rng):
    P = net.params(); m = [np.zeros_like(p) for p in P]; v = [np.zeros_like(p) for p in P]; step = 0; n = len(X)
    for ep in range(epochs):
        lr = 3e-3 * (0.5 * (1 + math.cos(math.pi * ep / epochs)) + 0.05)
        perm = rng.permutation(n)
        for i in range(0, n, 128):
            idx = perm[i:i + 128]; x, y = X[idx], Y[idx]
            h = np.maximum(x @ net.W1.T + net.b1, 0); z = h @ net.W2.T + net.b2; p_ = softmax(z); dz = p_; dz[np.arange(len(y)), y] -= 1; dz /= len(y)
            dh = (dz @ net.W2) * (h > 0)
            G = [dh.T @ x, dh.sum(0), dz.T @ h, dz.sum(0)]
            step += 1
            for j, (pp, gg) in enumerate(zip(P, G)):
                m[j] = 0.9 * m[j] + 0.1 * gg; v[j] = 0.999 * v[j] + 0.001 * gg * gg
                pp -= lr * (m[j] / (1 - 0.9 ** step)) / (np.sqrt(v[j] / (1 - 0.999 ** step)) + 1e-8)

class FlatQuant:
    def __init__(self, net, X, thr, dmin=12.0):
        self.sw1 = pow2(net.W1); self.W1q = np.clip(np.round(net.W1 / self.sw1), -127, 127).astype(np.int8)
        self.b1q = np.round(net.b1 / self.sw1).astype(np.int64)
        hmax = float(np.maximum(X @ net.W1.T + net.b1, 0).max())
        self.sh1 = max(0, int(math.ceil(math.log2(max(hmax / (127 * self.sw1), 1e-12)))))
        sh = 2.0 ** self.sh1 * self.sw1; s2 = pow2(net.W2)
        self.W2q = np.clip(np.round(net.W2 / s2), -127, 127).astype(np.int8); self.b2q = np.round(net.b2 / (s2 * sh)).astype(np.int64)
        self.thr = int(round(thr / (s2 * sh))); self.unk = net.W2.shape[0] - 1; self.xv = 1
        self.dmin = int(round(dmin / (s2 * sh)))                                  # the best answer must score this much above the "out of scope" class
    def answer(self, x01):
        acc = self.W1q.astype(np.int64) @ x01.astype(np.int64) + self.b1q
        sh = self.sh1
        h = np.clip((acc + ((1 << (sh - 1)) if sh else 0)) >> sh, 0, 127)
        s = self.W2q.astype(np.int64) @ h + self.b2q; o = np.sort(s)[::-1]; k = int(np.argmax(s))
        return -1 if (k == self.unk or o[0] - o[1] < self.thr or s[k] - s[self.unk] < self.dmin) else k

def write_flat(path, q, rows, F, H):
    N = len(rows) + 1
    strs = [r[1][0].encode('utf-8') + b'\0' + r[0].encode('utf-8') + b'\0' for r in rows] + [b'\0' + UNKNOWN.encode('utf-8') + b'\0']
    offs = []; o = 4 * N
    for s in strs: offs.append(o); o += len(s)
    body = q.W1q.tobytes() + q.b1q.astype('<i4').tobytes() + q.W2q.tobytes() + q.b2q.astype('<i4').tobytes()
    ans_off = 32 + len(body)
    hdr = b'ASK4' + struct.pack('<6H', F, H, N, q.sh1, q.xv, q.unk) + struct.pack('<iI', q.thr, ans_off) + struct.pack('<i', q.dmin) + b'\0' * 4
    with open(path, 'wb') as f: f.write(hdr + body + struct.pack('<%dI' % N, *offs) + b''.join(strs))
    return ans_off + o

def split_topics(topics, only, exclude):
    """-> kept topics, the questions of the other topics (they become "out of scope" examples) and their held-out wordings"""
    keep = [tp for tp in topics if (not only or tp[0] in only) and tp[0] not in exclude]
    other = [tp for tp in topics if tp not in keep]
    neg = []; held_other = []
    for name, rows in other:
        for r in rows:
            qs, no = r[1], r[2]
            neg += qs[:max(0, no - 1)] + qs[no:]
            if no >= 4: held_other.append(qs[no - 1])
            elif no: neg.append(qs[no - 1])
    return keep, neg, held_other

def main_flat(a):
    rng = np.random.RandomState(a.seed)
    topics = load_topics(not a.nohold)
    topics, extra_neg, held_other = split_topics(topics, a.only.split(',') if a.only else [], a.exclude.split(',') if a.exclude else [])
    if a.make_eval:                                              # fix the evaluation set: question TAB answer, the held-out wordings (and the hand questions of npu_intent) of this moment
        rows, X, Y, held, off = flat_data(topics, a.F, rng, a.per, True, not a.noaug, extra_neg)
        pairs, _ = C.load(os.path.join(HERE, 'chat_corpus.txt')); q2a = dict(pairs)
        ev = [(qq, rows[ai][0]) for qq, ai in held] + [(qq, q2a[ref]) for qq, ref in I.UNSEEN]
        seen = set()
        with open(a.make_eval, 'w', encoding='utf-8') as f:
            f.write('# Fixed evaluation set of tools/npu_ask.py (question TAB answer): these questions are never trained.\n')
            for qq, an in ev:
                if qq not in seen: seen.add(qq); f.write('%s\t%s\n' % (qq, an))
        print('%d evaluation questions written to %s' % (len(seen), a.make_eval)); return
    fixed = None
    if os.path.exists(a.evalfile) and not a.nohold:               # fixed evaluation set: no question is held out of the files, the evaluation questions are removed from every row instead
        fixed = [l.rstrip('\n').split('\t', 1) for l in open(a.evalfile, encoding='utf-8') if l.strip() and not l.startswith('#') and '\t' in l]
        ev_q = {q for q, _ in fixed}
        topics = [(n, [(an, [x for x in qs if x not in ev_q], 0) for an, qs, no in r]) for n, r in topics]
    if a.dedup:                                                   # the same question in rows of different answers: it stays in the first row only (the order: core, then the topic files)
        owner = {}; nt = []
        for n, r in topics:
            nr = []
            for an, qs, no in r:
                k = []
                for x in qs:
                    if owner.setdefault(x, an) == an: k.append(x)
                nr.append((an, k, no))
            nt.append((n, nr))
        topics = nt
    rows, X, Y, held, off = flat_data(topics, a.F, rng, a.per, fixed is None and not a.nohold, not a.noaug, extra_neg)
    N = len(rows) + 1
    print('flat: %d answers (+ out of scope); %d training questions (%d questions of other topics as out of scope); %d held out; F %d, H %d: W1 %d KB, W2 %d KB' % (len(rows), len(X), len(extra_neg), len(held), a.F, a.H, a.H * a.F // 1024, N * a.H // 1024))
    net = FlatNet(a.F, a.H, N, rng); flat_train(net, X, Y, a.epochs, rng)
    q = FlatQuant(net, X, a.thr)
    pairs, _ = C.load(os.path.join(HERE, 'chat_corpus.txt'))
    tests = list(held)
    if fixed is not None:
        aidx = {r[0]: i for i, r in enumerate(rows)}
        tests = [(qq, aidx[an]) for qq, an in fixed if an in aidx]
    elif topics and topics[0][0] == 'core':
        aid = {r[0]: i for i, r in enumerate(topics[0][1])}; q2a = dict(pairs)
        tests += [(qq, aid[q2a[ref]]) for qq, ref in I.UNSEEN]
    ok = rej = 0
    for qq, ai in tests:
        k = q.answer(I.feats(qq, a.F)); ok += (k == ai); rej += (k == -1)
        if a.misses and k != ai and k != -1: print('  wrong: %s -> %s   (expected: %s)' % (qq, rows[k][0][:30], rows[ai][0][:30]))
    print('integers of the NPU, threshold %.1f: held-out wording (%d questions): answer right %.0f%%, refused %d' % (a.thr, len(tests), 100.0 * ok / max(1, len(tests)), rej))
    oos = sum(q.answer(I.feats(x, a.F)) == -1 for x in I.OUT_OF_SCOPE)
    print('questions out of scope refused: %d / %d' % (oos, len(I.OUT_OF_SCOPE)))
    if held_other:
        oth = sum(q.answer(I.feats(x, a.F)) == -1 for x in held_other)
        print('held-out questions of the other topics refused: %d / %d' % (oth, len(held_other)))
    if a.export:
        n = write_flat(a.export, q, rows, a.F, a.H)
        print('wrote %s (%d bytes): shift %d, threshold %d' % (a.export, n, q.sh1, q.thr))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--F', type=int, default=480); ap.add_argument('--H', type=int, default=48); ap.add_argument('--epochs', type=int, default=120)
    ap.add_argument('--per', type=int, default=6); ap.add_argument('--seed', type=int, default=1); ap.add_argument('--thr', type=float, default=4.0)
    ap.add_argument('--export', default=None); ap.add_argument('--flat', action='store_true'); ap.add_argument('--only', default=''); ap.add_argument('--exclude', default=''); ap.add_argument('--nohold', action='store_true'); ap.add_argument('--noaug', action='store_true')
    ap.add_argument('--make-eval', default=None); ap.add_argument('--evalfile', default=os.path.join(HERE, 'chat_eval.txt')); ap.add_argument('--dedup', action='store_true'); ap.add_argument('--misses', action='store_true')
    a = ap.parse_args()
    if a.flat: return main_flat(a)
    rng = np.random.RandomState(a.seed)
    topics = load_topics(not a.nohold)
    X, T, A, held = build(topics, a.F, rng, a.per, not a.nohold, not a.noaug)
    nt = len(topics)
    print('topics: ' + ', '.join('%s %d' % (n, len(r)) for n, r in topics) + '; %d answers; %d training questions; %d held out' % (sum(len(r) for _, r in topics), len(X), len(held)))
    net = Net(a.F, a.H, topics, rng)
    train(net, X, T, A, a.epochs, rng, nt + 1)
    h = net.hidden(X); zt = h @ net.Wt.T + net.bt
    print('training: topic %.1f%% right' % (100 * (zt.argmax(1) == T).mean()))
    q = Quant(net, X, a.thr)
    # held-out wording of the new topics, and the hand written questions of the core (tools/npu_intent.py UNSEEN) and the questions out of scope
    pairs, _ = C.load(os.path.join(HERE, 'chat_corpus.txt'))
    core_rows = topics[0][1]; aid = {r[0]: i for i, r in enumerate(core_rows)}; q2a = dict(pairs)
    tests = [(qq, ti, ai) for qq, ti, ai in held] + [(qq, 0, aid[q2a[ref]]) for qq, ref in I.UNSEEN]
    ok = okt = 0; rej = 0
    for qq, ti, ai in tests:
        k, an = q.answer(I.feats(qq, a.F), nt)
        okt += (k == ti); ok += (k == ti and an == ai); rej += (k == -1)
    print('integers of the NPU, threshold %.1f: held-out wording (%d questions): topic right %.0f%%, answer right %.0f%%, refused %d' % (a.thr, len(tests), 100.0 * okt / len(tests), 100.0 * ok / len(tests), rej))
    oos = sum(q.answer(I.feats(x, a.F), nt)[0] == -1 for x in I.OUT_OF_SCOPE)
    print('questions out of scope refused: %d / %d' % (oos, len(I.OUT_OF_SCOPE)))
    if a.export:
        n = write_file(a.export, q, topics, a.F, a.H)
        mx = max(len(r) for _, r in topics)
        print('wrote %s (%d bytes); local memory: W1 %d, router %d, the largest topic head %d bytes' % (a.export, n, a.H * a.F, (nt + 1) * a.H, mx * a.H))

if __name__ == '__main__':
    main()
