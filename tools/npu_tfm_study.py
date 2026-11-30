#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  tools/npu_tfm_study.py
# Version : 0.1.0
# Date    : 2026-12-01
# History :
#   0.1.0  2026-12-01  Initial release (a study: how much does the INT8 arithmetic of the YSD8007 NPU cost a small character level Transformer; docs/NPU_LLM.md).
# ============================================================
# A character level Transformer (numpy only, hand written backward pass) is trained on tools/lm_corpus.txt and then evaluated with the arithmetic of the NPU:
#   float            all in float32
#   w8               the weights are INT8 (one power of two scale for a matrix: the NPU shifts, it does not multiply by a scale)
#   w8a8             and the input and the output of every GEMV are INT8 (power of two scales from the training data), as with the NPU (INT32 accumulation is exact: no overflow)
#   w16a16           the same with INT16 (GEMV16)
# The norms, the softmax, the attention weights and the residual sums are in float here (the CPU does them in the real thing, in fixed point: a later step).
#   python3 tools/npu_tfm_study.py [--dim 64] [--layers 2] [--heads 4] [--hidden 128] [--steps 1500] [--seed 1] [--check]
import argparse, math, os, sys
import numpy as np

def load(path, hold):
    lines = [l.rstrip('\n') for l in open(path, encoding='utf-8') if l.strip()]
    vocab = ['\0'] + sorted(set(''.join(lines)))
    idx = {c: i for i, c in enumerate(vocab)}
    seqs = [[0] + [idx[c] for c in l] + [0] for l in lines]
    rng = np.random.RandomState(0)
    perm = rng.permutation(len(seqs))
    test = [seqs[i] for i in perm[:hold]]; train = [seqs[i] for i in perm[hold:]]
    return vocab, train, test

def batch(seqs, T):
    X = np.zeros((len(seqs), T), np.int64); Y = np.zeros_like(X); M = np.zeros((len(seqs), T), np.float32)
    for i, s in enumerate(seqs):
        n = len(s) - 1
        X[i, :n] = s[:-1]; Y[i, :n] = s[1:]; M[i, :n] = 1
    return X, Y, M

class Cfg:
    def __init__(s, V, T, D, L, H, F): s.V, s.T, s.D, s.L, s.H, s.F = V, T, D, L, H, F

def init(c, rng):
    P = {'E': rng.randn(c.V, c.D) * 0.1, 'P': rng.randn(c.T, c.D) * 0.1, 'gf': np.ones(c.D)}
    for l in range(c.L):
        for n, sh in (('Wq', (c.D, c.D)), ('Wk', (c.D, c.D)), ('Wv', (c.D, c.D)), ('Wo', (c.D, c.D)), ('W1', (c.D, c.F)), ('W2', (c.F, c.D))):
            P['%s%d' % (n, l)] = rng.randn(*sh) * math.sqrt(1.0 / sh[0]) * (0.5 if n in ('Wo', 'W2') else 1.0)
        P['g1%d' % l] = np.ones(c.D); P['g2%d' % l] = np.ones(c.D)
    return {k: v.astype(np.float32) for k, v in P.items()}

def rms(x, g):
    r = 1.0 / np.sqrt((x * x).mean(-1, keepdims=True) + 1e-5)
    return x * r * g, (x, r, g)

def rms_back(dy, cache):
    x, r, g = cache
    dg = (dy * x * r).reshape(-1, x.shape[-1]).sum(0)
    dxh = dy * g
    dx = r * dxh - x * (r ** 3) / x.shape[-1] * (dxh * x).sum(-1, keepdims=True)
    return dx, dg

class Q:
    """the arithmetic of the NPU: mode 'float', 'w8a8' (bits 8) or 'w16a16' (bits 16); scales of the activations are power of two, set by calibrate()"""
    def __init__(self, mode='float'):
        self.mode = mode; self.bits = {'float': 0, 'w8': 8, 'w8a8': 8, 'w16a16': 16}[mode]; self.amax = {}; self.cal = False
    def w(self, W):
        if self.bits == 0: return W
        top = 2 ** (self.bits - 1) - 1
        s = 2.0 ** math.ceil(math.log2(max(np.abs(W).max(), 1e-12) / top))
        return np.clip(np.round(W / s), -top - 1, top) * s
    def a(self, name, x):
        if self.cal: self.amax[name] = max(self.amax.get(name, 0.0), float(np.abs(x).max()))
        if self.mode not in ('w8a8', 'w16a16'): return x
        top = 2 ** (self.bits - 1) - 1
        s = 2.0 ** math.ceil(math.log2(max(self.amax.get(name, np.abs(x).max()), 1e-12) / top))
        return np.clip(np.round(x / s), -top - 1, top) * s

def forward(P, c, X, M, q, keep=False):
    B, T = X.shape; D, H = c.D, c.H; dh = D // H
    x = P['E'][X] + P['P'][None, :T]
    mask = np.triu(np.full((T, T), -1e9, np.float32), 1)
    cache = []
    for l in range(c.L):
        h, c1 = rms(x, P['g1%d' % l]); h = q.a('h1_%d' % l, h)
        Wq, Wk, Wv, Wo = (q.w(P['%s%d' % (n, l)]) for n in ('Wq', 'Wk', 'Wv', 'Wo'))
        qq = q.a('q%d' % l, h @ Wq); kk = q.a('k%d' % l, h @ Wk); vv = q.a('v%d' % l, h @ Wv)
        sp = lambda z: z.reshape(B, T, H, dh).transpose(0, 2, 1, 3)
        qh, kh, vh = sp(qq), sp(kk), sp(vv)
        s = qh @ kh.transpose(0, 1, 3, 2) / math.sqrt(dh) + mask
        s = s - s.max(-1, keepdims=True); a = np.exp(s); a /= a.sum(-1, keepdims=True)
        o = (a @ vh).transpose(0, 2, 1, 3).reshape(B, T, D); o = q.a('o%d' % l, o)
        x1 = x + q.a('ao%d' % l, o @ Wo)
        h2, c2 = rms(x1, P['g2%d' % l]); h2 = q.a('h2_%d' % l, h2)
        W1, W2 = q.w(P['W1%d' % l]), q.w(P['W2%d' % l])
        pre = q.a('u%d' % l, h2 @ W1); u = np.maximum(pre, 0)
        x2 = x1 + q.a('mo%d' % l, u @ W2)
        cache.append((x, c1, h, qh, kh, vh, a, o, x1, c2, h2, pre, u, Wq, Wk, Wv, Wo, W1, W2))
        x = x2
    hf, cf = rms(x, P['gf']); hf = q.a('hf', hf)
    E = q.w(P['E'])
    z = q.a('logits', hf @ E.T)
    return z, (cache, cf, hf, E, x)

def loss_grad(P, c, X, Y, M):
    q = Q('float')
    z, (cache, cf, hf, E, xl) = forward(P, c, X, M, q)
    B, T, V = z.shape
    p = np.exp(z - z.max(-1, keepdims=True)); p /= p.sum(-1, keepdims=True)
    n = M.sum()
    loss = -(np.log(p[np.arange(B)[:, None], np.arange(T)[None], Y] + 1e-9) * M).sum() / n
    dz = p; dz[np.arange(B)[:, None], np.arange(T)[None], Y] -= 1; dz *= (M / n)[:, :, None]
    G = {k: np.zeros_like(v) for k, v in P.items()}
    G['E'] += dz.reshape(-1, V).T @ hf.reshape(-1, c.D)
    dhf = dz @ E
    dx, dg = rms_back(dhf, cf); G['gf'] += dg
    D, H = c.D, c.H; dh_ = D // H
    for l in reversed(range(c.L)):
        (x, c1, h, qh, kh, vh, a, o, x1, c2, h2, pre, u, Wq, Wk, Wv, Wo, W1, W2) = cache[l]
        dx2 = dx
        G['W2%d' % l] += u.reshape(-1, c.F).T @ dx2.reshape(-1, D)
        du = dx2 @ W2.T; dpre = du * (pre > 0)
        G['W1%d' % l] += h2.reshape(-1, D).T @ dpre.reshape(-1, c.F)
        dh2 = dpre @ W1.T
        dx1, dg2 = rms_back(dh2, c2); G['g2%d' % l] += dg2
        dx1 = dx1 + dx2
        G['Wo%d' % l] += o.reshape(-1, D).T @ dx1.reshape(-1, D)
        do = dx1 @ Wo.T
        doh = do.reshape(B, T, H, dh_).transpose(0, 2, 1, 3)
        da = doh @ vh.transpose(0, 1, 3, 2); dvh = a.transpose(0, 1, 3, 2) @ doh
        ds = a * (da - (da * a).sum(-1, keepdims=True)) / math.sqrt(dh_)
        dqh = ds @ kh; dkh = ds.transpose(0, 1, 3, 2) @ qh
        mg = lambda z: z.transpose(0, 2, 1, 3).reshape(B, T, D)
        dq, dk, dv = mg(dqh), mg(dkh), mg(dvh)
        for n_, d_ in (('Wq', dq), ('Wk', dk), ('Wv', dv)): G['%s%d' % (n_, l)] += h.reshape(-1, D).T @ d_.reshape(-1, D)
        dhh = dq @ Wq.T + dk @ Wk.T + dv @ Wv.T
        dxx, dg1 = rms_back(dhh, c1); G['g1%d' % l] += dg1
        dx = dxx + dx1
    np.add.at(G['E'], X, dx * M[:, :, None]); G['P'][:T] += (dx * M[:, :, None]).sum(0)
    return loss, G

def evaluate(P, c, seqs, q, ref=None):
    """loss, accuracy and (when ref = the float logits of the same lines is given) the top-1 agreement with the float model and the mean KL divergence from it"""
    X, Y, M = batch(seqs, c.T)
    z, _ = forward(P, c, X, M, q)
    B, T, V = z.shape
    p = np.exp(z - z.max(-1, keepdims=True)); p /= p.sum(-1, keepdims=True)
    n = M.sum()
    ce = -(np.log(p[np.arange(B)[:, None], np.arange(T)[None], Y] + 1e-9) * M).sum() / n
    acc = ((z.argmax(-1) == Y) * M).sum() / n
    if ref is None: return ce, acc, z
    pr = np.exp(ref - ref.max(-1, keepdims=True)); pr /= pr.sum(-1, keepdims=True)
    kl = ((pr * (np.log(pr + 1e-9) - np.log(p + 1e-9))).sum(-1) * M).sum() / n
    agree = ((z.argmax(-1) == ref.argmax(-1)) * M).sum() / n
    return ce, acc, z, agree, kl

def check(P, c, X, Y, M):
    loss, G = loss_grad(P, c, X, Y, M)
    rng = np.random.RandomState(7); worst = 0
    for k in P:
        flat = P[k].reshape(-1); i = rng.randint(len(flat)); old = flat[i]
        eps = 1e-2
        flat[i] = old + eps; lp = loss_grad(P, c, X, Y, M)[0]
        flat[i] = old - eps; lm = loss_grad(P, c, X, Y, M)[0]
        flat[i] = old
        num = (lp - lm) / (2 * eps); ana = G[k].reshape(-1)[i]
        worst = max(worst, abs(num - ana) / (abs(num) + abs(ana) + 1e-4))
        print('  %-5s numeric %+.5f analytic %+.5f' % (k, num, ana))
    print('worst relative difference %.4f' % worst)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--dim', type=int, default=64); ap.add_argument('--layers', type=int, default=2); ap.add_argument('--heads', type=int, default=4)
    ap.add_argument('--hidden', type=int, default=128); ap.add_argument('--steps', type=int, default=1500); ap.add_argument('--seed', type=int, default=1)
    ap.add_argument('--hold', type=int, default=20); ap.add_argument('--check', action='store_true')
    ap.add_argument('--corpus', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), 'lm_corpus.txt'))
    a = ap.parse_args()
    vocab, train, test = load(a.corpus, a.hold)
    T = max(len(s) for s in train + test) - 1
    c = Cfg(len(vocab), T, a.dim, a.layers, a.heads, a.hidden)
    rng = np.random.RandomState(a.seed)
    P = init(c, rng)
    npar = sum(v.size for v in P.values())
    print('vocabulary %d, length %d, dim %d, layers %d, heads %d, hidden %d: %d parameters (INT8: %.0f KB), %d training lines, %d held out' % (c.V, T, c.D, c.L, c.H, c.F, npar, npar / 1024, len(train), len(test)))
    X, Y, M = batch(train, T)
    if a.check:
        Pd = {k: v.astype(np.float64) for k, v in P.items()}; check(Pd, c, X[:6], Y[:6], M[:6]); return
    m = {k: np.zeros_like(v) for k, v in P.items()}; v2 = {k: np.zeros_like(v) for k, v in P.items()}
    for it in range(1, a.steps + 1):
        loss, G = loss_grad(P, c, X, Y, M)
        lr = 3e-3 * (0.5 * (1 + math.cos(math.pi * it / a.steps)) + 0.03)
        for k in P:
            g = np.clip(G[k], -1, 1)
            m[k] = 0.9 * m[k] + 0.1 * g; v2[k] = 0.999 * v2[k] + 0.001 * g * g
            P[k] -= lr * (m[k] / (1 - 0.9 ** it)) / (np.sqrt(v2[k] / (1 - 0.999 ** it)) + 1e-8)
        if it % 250 == 0 or it == 1:
            ce, acc, _ = evaluate(P, c, train, Q('float')); te, ta, _ = evaluate(P, c, test, Q('float'))
            print('step %4d  train loss %.3f acc %.1f%%   held out loss %.3f acc %.1f%%' % (it, ce, 100 * acc, te, 100 * ta))
    print()
    print('%-8s %-11s %-10s %-13s %-12s %-14s %-9s' % ('mode', 'train loss', 'train acc', 'held out loss', 'agree float', 'KL from float', 'max |dz|'))
    cal = Q('w8a8'); cal.cal = True; cal.mode = 'float'; forward(P, c, X, M, cal); amax8 = cal.amax      # the activation ranges of the training lines
    Xa, Ya, Ma = batch(train + test, T)
    zf = None
    for mode in ('float', 'w8', 'w8a8', 'w16a16'):
        q = Q(mode); q.amax = amax8
        ce, acc, _ = evaluate(P, c, train, q); te, ta, _ = evaluate(P, c, test, q)
        if zf is None:
            _, _, zf = evaluate(P, c, train + test, q); ag, kl, dz = 1.0, 0.0, 0.0
        else:
            _, _, z, ag, kl = evaluate(P, c, train + test, q, zf); dz = float((np.abs(z - zf) * Ma[:, :, None]).max())
        print('%-8s %-11.3f %-10.1f %-13.3f %-12.4f %-14.5f %-9.3f' % (mode, ce, 100 * acc, te, ag, kl, dz))
    print('(loss in nats per character; a uniform guess costs %.2f)' % math.log(c.V))

if __name__ == '__main__':
    main()
