#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  tools/npu_chat.py
# Version : 0.3.0
# Date    : 2026-12-01
# History :
#   0.3.0  2026-12-01  load() adds the hand written rephrasings of tools/chat_variants.txt (reference question | rephrasing | ...).
#   0.2.0  2026-12-01  The questions are rephrased by rules (the training variants), another set of rules makes held-out variants to see how the model copes with a wording it has not seen.
#   0.1.0  2026-12-01  Initial release (a trial: a small question and answer model "Sora" on tools/chat_corpus.txt; the precision study of tools/npu_tfm_study.py applies).
# ============================================================
# Trains the character level Transformer of tools/npu_tfm_study.py on the question / answer pairs of tools/chat_corpus.txt (one pair per line: question TAB answer),
# the loss only on the answer, then answers the questions (greedy: always the most likely next character) in float and with the INT8 arithmetic of the NPU.
#   python3 tools/npu_chat.py [--steps 2500] [--dim 64] [--layers 3] [--hidden 128] [--heads 4] [--ask "ソラとは?" ...] [--save build/demo/chat.npz]
import argparse, math, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import npu_tfm_study as S

SEP = '\n'        # between the question and the answer

# ---- rephrasing: rules for the training variants and different rules for the held-out variants (a wording the model has not seen)
def _end(q, a, b):
    return [q[:-len(a)] + b] if q.endswith(a) else []
def tr_variants(q):
    q0 = q.rstrip('？?。')
    forms = [q0, q0 + '？', q0 + '?', q0 + '。']
    forms += _end(q0, 'ですか', 'なの') + _end(q0, 'ですか', 'でしょうか') + _end(q0, 'ですか', 'ですか教えて') + _end(q0, 'ますか', 'ますでしょうか') + _end(q0, 'ますか', 'ますか教えて')
    forms += _end(q0, 'とは', 'って何') + _end(q0, 'とは', 'とは何ですか') + _end(q0, 'は何ですか', 'って何') + _end(q0, 'は何ですか', 'とは')
    forms += _end(q0, 'は何ですか', 'について教えて') + _end(q0, 'とは何ですか', 'について教えて') + _end(q0, 'は', 'って')
    pre = ['', '', '', 'ねえ、', '教えて。', '質問です。']
    return forms, pre
def te_variants(q):
    q0 = q.rstrip('？?。')
    forms = [q0 + '？']
    forms += _end(q0, 'ですか', 'なんですか') + _end(q0, 'ですか', 'ですかね') + _end(q0, 'ますか', 'ますかね') + _end(q0, 'とは', 'のこと') + _end(q0, 'は何ですか', 'ってなに')
    forms += _end(q0, 'は何ですか', 'とは何のことですか') + _end(q0, 'とは何ですか', 'を説明してください')
    pre = ['ちなみに、', 'すみません、', 'あの、']
    return forms, pre
def expand(q, rng, n, test=False):
    forms, pre = (te_variants if test else tr_variants)(q)
    out = []
    for _ in range(n * 3):
        v = pre[rng.randint(len(pre))] + forms[rng.randint(len(forms))]
        if v not in out: out.append(v)
        if len(out) >= n: break
    return out
def load(path):
    pairs = []
    for l in open(path, encoding='utf-8'):
        l = l.rstrip('\n')
        if l and not l.startswith('#') and '\t' in l: pairs.append(tuple(l.split('\t', 1)))
    vf = os.path.join(os.path.dirname(os.path.abspath(path)), 'chat_variants.txt')           # hand written rephrasings: reference question | rephrasing | ...
    if os.path.exists(vf):
        ans = dict(pairs)
        for l in open(vf, encoding='utf-8'):
            l = l.rstrip('\n')
            if l and not l.startswith('#') and '|' in l:
                f = l.split('|')
                if f[0] in ans: pairs += [(v, ans[f[0]]) for v in f[1:] if v]
    vocab = ['\0', SEP] + sorted(set(''.join(q + a for q, a in pairs)) - {SEP})
    return pairs, vocab

def encode(vocab, q, a=None):
    idx = {c: i for i, c in enumerate(vocab)}
    s = [0] + [idx.get(c, 0) for c in q] + [1]
    return s if a is None else s + [idx.get(c, 0) for c in a] + [0]

def make_batch(pairs, vocab, T):
    seqs = [encode(vocab, q, a) for q, a in pairs]
    X, Y, M = S.batch(seqs, T)
    for i, (q, a) in enumerate(pairs):                       # the loss only where the next character belongs to the answer
        M[i, :len(q) + 1] = 0
    return X, Y, M

def answer(P, c, vocab, q, quant, limit=90):
    s = encode(vocab, q)
    out = ''
    while len(s) < c.T and len(out) < limit:
        X = np.zeros((1, c.T), np.int64); X[0, :len(s)] = s
        z, _ = S.forward(P, c, X, np.ones((1, c.T), np.float32), quant)
        n = int(np.argmax(z[0, len(s) - 1]))
        if n == 0: break
        out += vocab[n]; s.append(n)
    return out

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--steps', type=int, default=2500); ap.add_argument('--dim', type=int, default=64); ap.add_argument('--layers', type=int, default=3)
    ap.add_argument('--hidden', type=int, default=128); ap.add_argument('--heads', type=int, default=4); ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--variants', type=int, default=8); ap.add_argument('--batch', type=int, default=128)
    ap.add_argument('--ask', action='append', default=[]); ap.add_argument('--save', default=None)
    ap.add_argument('--corpus', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), 'chat_corpus.txt'))
    a = ap.parse_args()
    pairs, vocab = load(a.corpus)
    T = max(len(q) + len(x) for q, x in pairs) + 3
    c = S.Cfg(len(vocab), T, a.dim, a.layers, a.heads, a.hidden)
    P = S.init(c, np.random.RandomState(a.seed))
    npar = sum(v.size for v in P.values())
    print('%d pairs, vocabulary %d, length %d, %d parameters (INT8 %.0f KB)' % (len(pairs), c.V, T, npar, npar / 1024))
    rng = np.random.RandomState(a.seed + 100)
    train = list(pairs)
    for q, x in pairs:
        for v in expand(q, rng, a.variants): train.append((v, x))
    tests = [(v, x) for q, x in pairs for v in expand(q, rng, 2, True)]
    print('%d training questions (%d + %d rephrased), %d held-out rephrased questions' % (len(train), len(pairs), len(train) - len(pairs), len(tests)))
    T = max(T, max(len(q) + len(x) for q, x in train + tests) + 3)
    c = S.Cfg(len(vocab), T, a.dim, a.layers, a.heads, a.hidden); P = S.init(c, np.random.RandomState(a.seed))
    X, Y, M = make_batch(train, vocab, T)
    m = {k: np.zeros_like(v) for k, v in P.items()}; v2 = {k: np.zeros_like(v) for k, v in P.items()}
    for it in range(1, a.steps + 1):
        sel = rng.choice(len(X), min(a.batch, len(X)), replace=False)
        loss, G = S.loss_grad(P, c, X[sel], Y[sel], M[sel])
        lr = 3e-3 * (0.5 * (1 + math.cos(math.pi * it / a.steps)) + 0.03)
        for k in P:
            g = np.clip(G[k], -1, 1)
            m[k] = 0.9 * m[k] + 0.1 * g; v2[k] = 0.999 * v2[k] + 0.001 * g * g
            P[k] -= lr * (m[k] / (1 - 0.9 ** it)) / (np.sqrt(v2[k] / (1 - 0.999 ** it)) + 1e-8)
        if it % 250 == 0 or it == 1:
            print('step %4d  loss %.3f' % (it, loss), flush=True)
    cal = S.Q('w8a8'); cal.cal = True; cal.mode = 'float'; S.forward(P, c, X, M, cal)
    q8 = S.Q('w8a8'); q8.amax = cal.amax
    qf = S.Q('float')
    for name, qa in (('the questions of the corpus', pairs), ('held-out rephrased questions', tests)):
        ok_f = ok_8 = 0; shown = 0
        for q, x in qa:
            af, a8 = answer(P, c, vocab, q, qf), answer(P, c, vocab, q, q8)
            ok_f += af == x; ok_8 += a8 == x
            if qa is tests and af != x and shown < 6: print('  miss: %s -> %s   (expected: %s)' % (q, af, x)); shown += 1
        print('%s answered word for word: float %d / %d (%.0f%%), INT8 %d / %d (%.0f%%)' % (name, ok_f, len(qa), 100.0 * ok_f / len(qa), ok_8, len(qa), 100.0 * ok_8 / len(qa)))
    qs = a.ask or ['ソラって何？', 'NPUは何をするの？', 'GPUは何画素？', 'メモリは何KB？', 'どんなOSですか', 'こんにちは', 'お腹が空きました']
    for q in qs:
        print('Q: %s\n  float: %s\n  INT8 : %s' % (q, answer(P, c, vocab, q, qf), answer(P, c, vocab, q, q8)))
    if a.save:
        os.makedirs(os.path.dirname(a.save) or '.', exist_ok=True)
        np.savez(a.save, vocab=np.array(vocab), **P)

if __name__ == '__main__':
    main()
