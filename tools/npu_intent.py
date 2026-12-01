#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  tools/npu_intent.py
# Version : 0.4.0
# Date    : 2026-12-01
# History :
#   0.4.0  2026-12-01  --export FILE: the file of the program /bin/ask (ASK1: INT8 weights, INT32 biases, the shifts, the answers) with the integer computation of the NPU (int_scores) checked against the float network.
#   0.3.0  2026-12-01  A class "I do not know" trained on the questions of tools/chat_negative.txt (the 8 questions OUT_OF_SCOPE stay out of it: the check).
#   0.2.0  2026-12-01  Trains also on the hand written rephrasings (tools/chat_variants.txt); the 36 questions UNSEEN stay out of the training (the check).
#   0.1.0  2026-12-01  Initial release (a trial: the question is classified, the answer is a ready sentence of tools/chat_corpus.txt; the NPU does two GEMVs and an ARGMAX).
# ============================================================
# "Sora" answers by choosing: the question becomes a vector of hashed character 1-3-grams (0 / 1), one GEMV + ReLU (INT8, shift) gives a hidden layer, a second GEMV gives a score for every
# answer, ARGMAX picks the answer; a score that is not clearly the best means "I do not know".  The answer is always a correct sentence of the corpus.
#   python3 tools/npu_intent.py [--F 512] [--H 48] [--epochs 400] [--save build/demo/intent.npz]
import argparse, math, os, sys, zlib
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import npu_chat as C

def norm(q):
    return ''.join(ch for ch in q.lower() if ch not in '？?。、，. 　!！')

def feats(q, F):
    s = norm(q); v = np.zeros(F, np.float32)
    for n in (1, 2, 3):
        for i in range(len(s) - n + 1):
            v[zlib.crc32(s[i:i + n].encode('utf-8')) % F] = 1
    return v

# questions that are not in the corpus (the held-out check by hand): (question, a question of the corpus that has the same answer)
UNSEEN = [
    ('ソラって何？', 'ソラとは何ですか'), ('SORAについて教えてください', 'SORAとは何ですか'), ('ソラはどんなOSですか', 'ソラとは何ですか'),
    ('NPUは何をするの？', 'NPUとは何ですか'), ('NPUって何ですか', 'NPUとは何ですか'), ('ニューラルネットの演算器って何', 'NPUとは何ですか'),
    ('GPUは何画素ですか', 'GPUの画面は何画素ですか'), ('GPUで何が描けますか', 'GPUは何ができますか'), ('画面の大きさは', '画面は何文字ですか'),
    ('メモリは何KB？', 'メモリは何KBありますか'), ('RAMの大きさを教えて', 'メモリは何KBありますか'), ('RAMはいくつですか', 'メモリは何KBありますか'),
    ('CPUは何MHzで動きますか', 'CPUのクロックは何MHzですか'), ('クロックは何MHz？', 'CPUのクロックは何MHzですか'), ('何ビットのCPUですか', 'YSD9000のCPUは何ビットですか'),
    ('SDカードから起動できますか', 'OSは何で起動しますか'), ('どうやって起動しますか', 'OSは何で起動しますか'), ('どのボードで動きますか', 'どんなボードで動きますか'),
    ('digitsって何', 'digitsとは何ですか'), ('lmのデモは何をしますか', 'lmとは何ですか'), ('手書き数字のデモについて', 'digitsとは何ですか'),
    ('プログラムの実行のしかたは', 'プログラムはどう実行しますか'), ('どうやって実行するの', 'プログラムはどう実行しますか'), ('OSを終了するには', '終了するには'),
    ('Cで書けますか', 'どんな言語で書けますか'), ('Forthは動きますか', 'Forthは使えますか'), ('試験の実行方法は', '試験はどう実行しますか'),
    ('9KにNPUは載りますか', 'Tang Nano 9Kにも載りますか'), ('NPUのDMAは速いの', 'DMAは速いですか'), ('SDRAMのクロックは', 'SDRAMは何MHzですか'),
    ('MMUはついていますか', 'MMUはありますか'), ('割り込みはできますか', '割り込みは使えますか'), ('プロセスはどう通信しますか', 'プロセス間はどう通信しますか'),
    ('matenroって何ですか', 'matenroとは何ですか'), ('matenroではCP/Mが使えますか', 'matenroでCP/Mは動きますか'), ('matenroの対応ボードは何ですか', 'matenroはどのボードで動きますか'),
    ('sim09は何ですか', 'sim09とは何ですか'), ('sim09はどのOSを動かせますか', 'sim09で動くOSは何ですか'), ('sim09はC言語製ですか', 'sim09は何で書かれていますか'),
    ('MK09ってどんなOS', 'MK09とは何ですか'), ('FUZIXは何のOSですか', 'FUZIXとは何ですか'), ('YSD8005は何のデバイスですか', 'YSD8005とは何ですか'),
    ('分家って何', '本家とは何ですか'), ('Pascalは使えますか', 'MK09でPascalは使えますか'), ('SORA以外のOSは', '対応しているOSは何ですか'),
    ('こんにちは！', 'こんにちは'), ('どうもありがとう', 'ありがとう'), ('あなたの名前は', 'あなたは誰ですか'),
]
OUT_OF_SCOPE = ['Windowsは動きますか', 'お腹が空きました', '今日の天気は', '明日は雨ですか', '好きな食べ物は何ですか', 'ピザの作り方を教えて', '東京の人口は', '野球のルールは', 'おすすめの映画は']

UNKNOWN = 'わかりません。ソラのことなら答えられます。'
def make_data(pairs, F, rng, per):
    nf = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'chat_negative.txt')
    neg = [l.rstrip('\n') for l in open(nf, encoding='utf-8') if l.strip() and not l.startswith('#')]
    pairs = list(pairs) + [(q, UNKNOWN) for q in neg]
    answers = sorted(set(a for _, a in pairs)); aid = {a: i for i, a in enumerate(answers)}
    X, Y = [], []
    for q, a in pairs:
        qs = [q] + C.expand(q, rng, per)
        for v in qs:
            X.append(feats(v, F)); Y.append(aid[a])
            if len(v) > 4 and rng.rand() < 0.5:                      # one character lost
                k = rng.randint(len(v)); X.append(feats(v[:k] + v[k + 1:], F)); Y.append(aid[a])
    return np.array(X), np.array(Y), answers, aid

class Net:
    def __init__(self, F, H, N, rng):
        self.W1 = (rng.randn(H, F) * math.sqrt(2.0 / 30)).astype(np.float32); self.b1 = np.zeros(H, np.float32)
        self.W2 = (rng.randn(N, H) * math.sqrt(1.0 / H)).astype(np.float32); self.b2 = np.zeros(N, np.float32)
    def params(self): return [self.W1, self.b1, self.W2, self.b2]
    def fwd(self, X):
        h = np.maximum(X @ self.W1.T + self.b1, 0); return h, h @ self.W2.T + self.b2

def train(net, X, Y, epochs, rng):
    m = [np.zeros_like(p) for p in net.params()]; v = [np.zeros_like(p) for p in net.params()]
    t = 0; N = len(X)
    for ep in range(epochs):
        lr = 3e-3 * (0.5 * (1 + math.cos(math.pi * ep / epochs)) + 0.05)
        perm = rng.permutation(N)
        for i in range(0, N, 128):
            idx = perm[i:i + 128]; x, y = X[idx], Y[idx]
            h, z = net.fwd(x)
            p = np.exp(z - z.max(1, keepdims=True)); p /= p.sum(1, keepdims=True)
            dz = p; dz[np.arange(len(y)), y] -= 1; dz /= len(y)
            gW2 = dz.T @ h; gb2 = dz.sum(0)
            dh = (dz @ net.W2) * (h > 0)
            g = [dh.T @ x, dh.sum(0), gW2, gb2]
            t += 1
            for k, (pp, gg) in enumerate(zip(net.params(), g)):
                m[k] = 0.9 * m[k] + 0.1 * gg; v[k] = 0.999 * v[k] + 0.001 * gg * gg
                pp -= lr * (m[k] / (1 - 0.9 ** t)) / (np.sqrt(v[k] / (1 - 0.999 ** t)) + 1e-8)

def q_pow2(W, bits=8):
    top = 2 ** (bits - 1) - 1
    s = 2.0 ** math.ceil(math.log2(max(np.abs(W).max(), 1e-12) / top))
    return np.clip(np.round(W / s), -top - 1, top) * s

def int8_scores(net, x, amax_h):
    """the NPU arithmetic: INT8 weights (power of two scale), the hidden layer rounded to INT8 (power of two scale), the biases kept as in the INT32 accumulator"""
    h = np.maximum(x @ q_pow2(net.W1).T + net.b1, 0)
    sh = 2.0 ** math.ceil(math.log2(max(amax_h, 1e-12) / 127)); h = np.clip(np.round(h / sh), 0, 127) * sh
    return h @ q_pow2(net.W2).T + net.b2

UNK = [-1]
def pow2_scale(W, top=127):
    return 2.0 ** math.ceil(math.log2(max(float(np.abs(W).max()), 1e-12) / top))

def make_export(net, X, thr, answers):
    """the integers of the NPU: x (0 / xv) -> GEMV + bias + ReLU + shift -> h (0..127) -> GEMV + bias (OUT32) -> the scores"""
    H, F = net.W1.shape; N = net.W2.shape[0]
    xv = 1
    sw1 = pow2_scale(net.W1)
    W1q = np.clip(np.round(net.W1 / sw1), -127, 127).astype(np.int8)
    b1q = np.round(net.b1 / (sw1 / 1.0)).astype(np.int64)                  # accumulator unit: sw1 (x = 1)
    hmax = float(net.fwd(X)[0].max())
    sh1 = max(0, int(math.ceil(math.log2(max(hmax / (127 * sw1), 1e-12)))))
    sh = 2.0 ** sh1 * sw1                                                     # one unit of h
    sw2 = pow2_scale(net.W2)
    W2q = np.clip(np.round(net.W2 / sw2), -127, 127).astype(np.int8)
    b2q = np.round(net.b2 / (sw2 * sh)).astype(np.int64)
    return dict(F=F, H=H, N=N, xv=xv, sh1=sh1, W1q=W1q, b1q=b1q, W2q=W2q, b2q=b2q, unit=sw2 * sh, thr_acc=int(round(thr / (sw2 * sh))))

def int_scores(E, x01):
    """exactly what the NPU and the program compute"""
    x = x01.astype(np.int64) * E['xv']
    acc = E['W1q'].astype(np.int64) @ x + E['b1q']
    sh = E['sh1']
    h = np.clip((acc + ((1 << (sh - 1)) if sh else 0)) >> sh, 0, 127)
    return E['W2q'].astype(np.int64) @ h + E['b2q']

def write_export(path, E, answers, unk):
    import struct
    strs = [a.encode('utf-8') + b'\0' for a in answers]
    offs = []; o = 4 * len(answers)
    for s in strs: offs.append(o); o += len(s)
    body = E['W1q'].tobytes() + E['b1q'].astype('<i4').tobytes() + E['W2q'].tobytes() + E['b2q'].astype('<i4').tobytes()
    ans_off = 32 + len(body)
    hdr = b'ASK1' + struct.pack('<6H', E['F'], E['H'], E['N'], E['sh1'], E['xv'], unk) + struct.pack('<iI', E['thr_acc'], ans_off) + b'\0' * 8
    with open(path, 'wb') as f:
        f.write(hdr + body + struct.pack('<%dI' % len(answers), *offs) + b''.join(strs))
    return ans_off + o

def decide(z, thr):
    o = np.sort(z)[::-1]
    k = int(np.argmax(z))
    return k if ((o[0] - o[1]) >= thr and k != UNK[0]) else -1

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--F', type=int, default=480); ap.add_argument('--H', type=int, default=48); ap.add_argument('--epochs', type=int, default=200)
    ap.add_argument('--per', type=int, default=8); ap.add_argument('--seed', type=int, default=1); ap.add_argument('--thr', type=float, default=0.5); ap.add_argument('--thrs', default='0,0.5,1.0')
    ap.add_argument('--save', default=None); ap.add_argument('--export', default=None)
    a = ap.parse_args()
    pairs, _ = C.load(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'chat_corpus.txt'))
    q2a = {q: a_ for q, a_ in pairs}
    rng = np.random.RandomState(a.seed)
    X, Y, answers, aid = make_data(pairs, a.F, rng, a.per)
    N = len(answers); UNK[0] = aid[UNKNOWN]
    net = Net(a.F, a.H, N, rng)
    print('%d answers, %d training questions, features %d, hidden %d: INT8 weights %.1f KB (the NPU local memory is 32 KB)' % (N, len(X), a.F, a.H, (a.H * a.F + N * a.H) / 1024))
    train(net, X, Y, a.epochs, rng)
    _, z = net.fwd(X); print('training questions: %.1f%% right' % (100 * (z.argmax(1) == Y).mean()))
    amax_h = float(net.fwd(X)[0].max())
    tests = [(v, aid[a_]) for q, a_ in pairs for v in C.expand(q, rng, 3, True)]
    hand = [(q, aid[q2a[ref]]) for q, ref in UNSEEN]
    for thr in [float(x) for x in a.thrs.split(',')]:
        print('threshold %.1f' % thr)
        for name, T in (('rephrased by the held-out rules', tests), ('written by hand, not in the corpus', hand)):
            okf = ok8 = rej = 0
            for q, y in T:
                x = feats(q, a.F)
                zf = net.fwd(x[None])[1][0]; z8 = int8_scores(net, x, amax_h)
                okf += decide(zf, thr) == y; ok8 += decide(z8, thr) == y; rej += decide(zf, thr) == -1
            print('  %-34s %4d questions: float %.0f%% right, INT8 %.0f%% right (%d rejected)' % (name, len(T), 100.0 * okf / len(T), 100.0 * ok8 / len(T), rej))
        rej = sum(decide(net.fwd(feats(q, a.F)[None])[1][0], thr) == -1 for q in OUT_OF_SCOPE)
        rej8 = sum(decide(int8_scores(net, feats(q, a.F), amax_h), thr) == -1 for q in OUT_OF_SCOPE)
        print('  questions out of scope (%d): rejected float %d, INT8 %d' % (len(OUT_OF_SCOPE), rej, rej8))
    for q, y in hand[:8]:
        zf = net.fwd(feats(q, a.F)[None])[1][0]; d = decide(zf, a.thr)
        print('  Q: %s -> %s' % (q, answers[d] if d >= 0 else '(わかりません)'))
    if a.export:
        E = make_export(net, X, a.thr, answers)
        thr_acc = E['thr_acc']
        def idec(q):
            s = int_scores(E, feats(q, a.F)); o = np.sort(s)[::-1]; k = int(np.argmax(s))
            return k if (o[0] - o[1] >= thr_acc and k != UNK[0]) else -1
        for name, T in (('the questions of the corpus', [(q, aid[a_]) for q, a_ in pairs[:300]]), ('rephrased by the held-out rules', tests), ('written by hand', hand)):
            print('integers of the NPU, threshold %d (%.2f): %-32s %.0f%% right' % (thr_acc, a.thr, name, 100.0 * sum(idec(q) == y for q, y in T) / len(T)))
        print('integers of the NPU: out of scope rejected %d / %d' % (sum(idec(q) == -1 for q in OUT_OF_SCOPE), len(OUT_OF_SCOPE)))
        n = write_export(a.export, E, answers, aid[UNKNOWN])
        print('wrote %s (%d bytes), shifts: h %d, unit of the scores %.5f' % (a.export, n, E['sh1'], E['unit']))
    if a.save:
        os.makedirs(os.path.dirname(a.save) or '.', exist_ok=True)
        np.savez(a.save, W1=net.W1, b1=net.b1, W2=net.W2, b2=net.b2, answers=np.array(answers))

if __name__ == '__main__':
    main()
