#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  tools/npu_lm.py
# Version : 0.1.1
# Date    : 2026-11-28
# History :
#   0.1.0  2026-11-28  Initial release.
#   0.1.1  2026-11-28  The training lines are in the file (the demo shows whether a generated line is new).
# ============================================================
# The character level language model demo of the YSD8007 NPU: a small recurrent network trained on the PC (numpy only) on tools/lm_corpus.txt (four character
# idioms, prefectures, haiku), quantised to run on the NPU exactly as it computes (GEMV: INT32 accumulate, bias, rounding right shift, ReLU, saturation).
#   h(t) = clip(W [e(c(t)) ; h(t-1)] + b, 0, 1)       the hidden state is INT8 0..127 (a clipped ReLU: the saturation of the NPU is the upper clip)
#   score = Wo h(t) + bo                               INT8 scores of the next character; the CPU samples from them with a temperature
#   python3 tools/npu_lm.py [-o build/demo/lm.bin] [--iters N] [--seed N]
# File format (little endian, docs/YSD8007.md 11):
#   0   "LMK1"   4: V  6: De  8: H  10: sh1  12: sh2  14: ntab           (u16 each)
#   16  exp tables: ntab x 256 x u16:  round(4096 * exp(-d * u / T)) for d = 0..255 (the score difference), T = 0.5, 0.8, 1.0, 1.4
#       characters: V x 4 bytes (UTF-8, NUL padded; index 0 is the line break = start and end of a line)
#       E: V x De int8;  W: H x (De + H) int8;  b: H x int32;  Wo: V x H int8;  bo: V x int32
#       the training lines: u16 count, then for each line u16 length and the character indices (u16 each)
import argparse, math, os, struct, sys
import numpy as np

DE, H = 32, 48
TEMPS = [0.5, 0.8, 1.0, 1.4]

def load_corpus(path):
    lines = [l.rstrip('\n') for l in open(path, encoding='utf-8') if l.strip()]
    chars = sorted(set(''.join(lines)))
    vocab = ['\n'] + chars
    idx = {c: i for i, c in enumerate(vocab)}
    seqs = [[0] + [idx[c] for c in l] + [0] for l in lines]
    return vocab, seqs

def batch(seqs):
    T = max(len(s) for s in seqs) - 1
    B = len(seqs)
    X = np.zeros((B, T), np.int64); Y = np.zeros((B, T), np.int64); M = np.zeros((B, T), np.float32)
    for i, s in enumerate(seqs):
        n = len(s) - 1
        X[i, :n] = s[:-1]; Y[i, :n] = s[1:]; M[i, :n] = 1
    return X, Y, M

def forward(P, X, M, keep=False):
    E, W, b, Wo, bo = P
    B, T = X.shape
    h = np.zeros((B, H), np.float32)
    cache = []; Z = np.zeros((B, T, Wo.shape[0]), np.float32)
    for t in range(T):
        x = np.concatenate([E[X[:, t]], h], 1)
        pre = x @ W.T + b
        hn = np.clip(pre, 0, 1)
        Z[:, t] = hn @ Wo.T + bo
        cache.append((x, pre, hn))
        h = hn
    return Z, cache

def loss_grad(P, X, Y, M):
    E, W, b, Wo, bo = P
    Z, cache = forward(P, X, M)
    B, T, V = Z.shape
    Zs = Z - Z.max(2, keepdims=True); Pr = np.exp(Zs); Pr /= Pr.sum(2, keepdims=True)
    n = M.sum()
    loss = -(np.log(Pr[np.arange(B)[:, None], np.arange(T)[None, :], Y] + 1e-9) * M).sum() / n
    dZ = Pr; dZ[np.arange(B)[:, None], np.arange(T)[None, :], Y] -= 1; dZ *= (M / n)[:, :, None]
    gE = np.zeros_like(E); gW = np.zeros_like(W); gb = np.zeros_like(b); gWo = np.zeros_like(Wo); gbo = np.zeros_like(bo)
    dh_next = np.zeros((B, H), np.float32)
    for t in reversed(range(T)):
        x, pre, hn = cache[t]
        gWo += dZ[:, t].T @ hn; gbo += dZ[:, t].sum(0)
        dh = dZ[:, t] @ Wo + dh_next
        dpre = dh * ((pre > 0) & (pre < 1))
        gW += dpre.T @ x; gb += dpre.sum(0)
        dx = dpre @ W
        np.add.at(gE, X[:, t], dx[:, :DE] * M[:, t][:, None])
        dh_next = dx[:, DE:]
    return loss, [gE, gW, gb, gWo, gbo]

def train(vocab, seqs, iters, seed):
    rng = np.random.RandomState(seed)
    V = len(vocab)
    E = (rng.randn(V, DE) * 0.3).astype(np.float32)
    W = (rng.randn(H, DE + H) * math.sqrt(1.0 / (DE + H))).astype(np.float32); b = np.full(H, 0.1, np.float32)
    Wo = (rng.randn(V, H) * 0.1).astype(np.float32); bo = np.zeros(V, np.float32)
    P = [E, W, b, Wo, bo]
    m = [np.zeros_like(p) for p in P]; v = [np.zeros_like(p) for p in P]
    X, Y, M = batch(seqs)
    for it in range(1, iters + 1):
        loss, G = loss_grad(P, X, Y, M)
        lr = 0.01 * (0.5 * (1 + math.cos(math.pi * it / iters)) + 0.05)
        for k in range(5):
            g = np.clip(G[k], -1, 1)
            m[k] = 0.9 * m[k] + 0.1 * g; v[k] = 0.999 * v[k] + 0.001 * g * g
            P[k] -= lr * (m[k] / (1 - 0.9 ** it)) / (np.sqrt(v[k] / (1 - 0.999 ** it)) + 1e-8)
        np.clip(P[0], -1, 1, out=P[0])
        if it % 100 == 0 or it == 1:
            Z, _ = forward(P, X, M)
            acc = ((Z.argmax(2) == Y) * M).sum() / M.sum()
            print('iter %4d  loss %.3f  next-char accuracy %.1f%%' % (it, loss, 100 * acc))
    return P

# ---- the quantised network (the NPU arithmetic)
def quantise(P):
    E, W, b, Wo, bo = P
    eq = np.clip(np.round(E * 127), -127, 127).astype(np.int8)
    sh1 = max(0, int(math.floor(math.log2(127.0 / np.abs(W).max()))))      # the largest shift whose range 127 * 2^-sh1 still covers the weights
    sw = 2.0 ** -sh1
    Wq = np.clip(np.round(W / sw), -127, 127).astype(np.int8)
    bq = np.round(127 * b / sw).astype(np.int32)
    swo = np.abs(Wo).max() / 127.0
    Woq = np.clip(np.round(Wo / swo), -127, 127).astype(np.int8)
    boq = np.round(127 * bo / swo).astype(np.int32)
    return eq, Wq, bq, Woq, boq, sh1, swo

def rshift_round(acc, sh):
    return (acc + ((1 << (sh - 1)) if sh else 0)) >> sh

def qstep(Q, c, hq, sh2):
    eq, Wq, bq, Woq, boq, sh1, swo = Q
    x = np.concatenate([eq[c].astype(np.int64), hq])
    acc = Wq.astype(np.int64) @ x + bq
    hn = np.clip(rshift_round(acc, sh1), 0, 127)                 # ReLU + saturation
    a2 = Woq.astype(np.int64) @ hn + boq
    return hn, np.clip(rshift_round(a2, sh2), -128, 127)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-o', default='build/demo/lm.bin'); ap.add_argument('--iters', type=int, default=300); ap.add_argument('--seed', type=int, default=3)
    ap.add_argument('--corpus', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), 'lm_corpus.txt'))
    a = ap.parse_args()
    vocab, seqs = load_corpus(a.corpus)
    print('%d lines, %d characters (vocabulary %d)' % (len(seqs), sum(len(s) for s in seqs), len(vocab)))
    V = len(vocab)
    if V * 53 > 30000: sys.exit('the vocabulary is too large for the 32 KB local memory of the NPU (%d characters)' % V)
    P = train(vocab, seqs, a.iters, a.seed)
    Q = quantise(P)
    eq, Wq, bq, Woq, boq, sh1, swo = Q
    # the shift of the output scores: the largest |acc| fits in INT8
    X, Y, M = batch(seqs)
    mx = 1
    hq = np.zeros(H, np.int64); samples = []
    allacc = []
    for i, s in enumerate(seqs):
        hq = np.zeros(H, np.int64)
        for c in s[:-1]:
            x = np.concatenate([eq[c].astype(np.int64), hq]); acc = Wq.astype(np.int64) @ x + bq
            hq = np.clip(rshift_round(acc, sh1), 0, 127); a2 = Woq.astype(np.int64) @ hq + boq; allacc.append(np.abs(a2).max())
    mx = np.percentile(allacc, 99.5)
    sh2 = max(0, int(math.ceil(math.log2(max(mx, 1) / 127.0))))
    u = swo * (1 << sh2) / 127.0                                # logit units per score unit
    ok = tot = 0
    for s in seqs:
        hq = np.zeros(H, np.int64)
        for c, nxt in zip(s[:-1], s[1:]):
            hq, sc = qstep(Q, c, hq, sh2); ok += int(np.argmax(sc) == nxt); tot += 1
    print('INT8 (NPU arithmetic): next-char accuracy %.1f%%, shifts %d %d, score unit %.4f' % (100 * ok / tot, sh1, sh2, u))
    rng = np.random.RandomState(5)
    for T in (1.0, 1.4):
        print('--- samples, temperature %.1f' % T)
        for _ in range(6):
            c = 0; hq = np.zeros(H, np.int64); out = ''
            for _ in range(24):
                hq, sc = qstep(Q, c, hq, sh2)
                p = np.exp((sc.astype(np.float64) - sc.max()) * u / T); p /= p.sum()
                c = int(rng.choice(V, p=p))
                if c == 0: break
                out += vocab[c]
            print('  ' + out)
    os.makedirs(os.path.dirname(a.o) or '.', exist_ok=True)
    with open(a.o, 'wb') as f:
        f.write(b'LMK1' + struct.pack('<6H', V, DE, H, sh1, sh2, len(TEMPS)))
        for T in TEMPS:
            f.write(struct.pack('<256H', *[min(4096, int(round(4096 * math.exp(-d * u / T)))) for d in range(256)]))
        for ch in vocab:
            f.write(ch.encode('utf-8').ljust(4, b'\0'))
        f.write(eq.tobytes()); f.write(Wq.tobytes()); f.write(bq.astype('<i4').tobytes()); f.write(Woq.tobytes()); f.write(boq.astype('<i4').tobytes())
        f.write(struct.pack('<H', len(seqs)))                                    # the training lines (the demo marks a generated line as new when it is not one of them)
        for q in seqs:
            body = q[1:-1]
            f.write(struct.pack('<H', len(body)) + struct.pack('<%dH' % len(body), *body))
    print('wrote %s (%d bytes)' % (a.o, os.path.getsize(a.o)))

if __name__ == '__main__':
    main()
