#!/usr/bin/env python3
# ============================================================
# YSD9000_poc  tools/npu_digits.py
# Version : 0.2.0
# Date    : 2026-11-28
# History :
#   0.1.0  2026-11-28  Initial release.
#   0.1.1  2026-11-28  The sample digits are the clearest example of each digit (the largest margin).
#   0.2.0  2026-11-28  The board of the demo is 14 x 14 (every cell 2 x 2 pixels): 60% of the training pictures are coarse like that.
# ============================================================
# The handwritten digit demo of the YSD8007 NPU: trains a 784-32-10 network on the PC (numpy only), quantises it to INT8 exactly as the NPU computes
# it (GEMV: INT32 accumulate, bias, rounding right shift, ReLU, saturation) and writes the weight file for the board (/data/digits.bin).
#   python3 tools/npu_digits.py [-o build/demo/digits.bin] [--epochs N] [--seed N]
# There is no digit data set on this machine and none is downloaded: the training images are drawn from the fonts of the PC (digits 0-9, several
# hundred fonts, with shifts, scales, slants, stroke widths, blur, noise and the coarse "keyboard drawn" look of the 28 x 28 board of the demo).
# The accuracy on fonts that are not in the training set is printed: it is an estimate for hand drawn digits, not a measurement.
# File format (little endian):
#   0   "DGT1"            4 bytes
#   4   shift1, shift2    u16 each (the requantisation shifts of the two layers)
#   8   n_samples         u16;  10: u16 exp_n (64);  12: u32 reserved
#   16  exp_tab           64 x u16:  round(256 * exp(-d * scale)) for the INT8 score difference d = 0..63 (the confidence)
#   144 W1                32 x 784 int8 (row-major)
#       b1                32 x int32
#       W2                10 x 32 int8
#       b2                10 x int32
#       samples           n x (784 bytes of pixels 0..127, 1 byte label)
import argparse, glob, math, os, random, struct, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

H1, NIN, NOUT = 32, 784, 10

def font_files():
    fs = []
    for pat in ('/usr/share/fonts/truetype/*/*.ttf', '/usr/share/fonts/opentype/*/*.otf', '/home/shin/.fonts/*.ttf'):
        fs += glob.glob(pat)
    out = []
    for f in sorted(set(fs)):
        try:
            ft = ImageFont.truetype(f, 40)
            ok = True
            for d in '0123456789':                      # a font without digits shows boxes: skip it (all digits must differ)
                pass
            im0 = ft.getmask('0'); im1 = ft.getmask('1'); im8 = ft.getmask('8')
            if im0.getbbox() is None or im1.getbbox() is None or list(im0) == list(im8) or list(im1) == list(im8): ok = False
            if ok: out.append(f)
        except Exception:
            pass
    return out

def render(ft, ch, rng, coarse=None):
    """one 28 x 28 image (float 0..1) of the digit ch in the font ft with random geometry"""
    S = 64
    im = Image.new('L', (S, S), 0)
    d = ImageDraw.Draw(im)
    bb = d.textbbox((0, 0), ch, font=ft)
    w, h = bb[2] - bb[0], bb[3] - bb[1]
    if w <= 0 or h <= 0: return None
    d.text(((S - w) / 2 - bb[0], (S - h) / 2 - bb[1]), ch, fill=255, font=ft)
    # slant and rotation, then crop to the glyph and fit into 20 x 20 (as the MNIST digits) with a random size and shift
    sh = rng.uniform(-0.25, 0.25)
    im = im.transform((S, S), Image.AFFINE, (1, sh, -sh * S / 2, 0, 1, 0), resample=Image.BILINEAR)
    im = im.rotate(rng.uniform(-10, 10), resample=Image.BILINEAR)
    b = im.getbbox()
    if b is None: return None
    im = im.crop(b)
    w, h = im.size
    k = rng.uniform(14, 22) / max(w, h)
    nw, nh = max(1, int(round(w * k))), max(1, int(round(h * k)))
    im = im.resize((nw, nh), Image.BILINEAR)
    out = Image.new('L', (28, 28), 0)
    ox = int(round((28 - nw) / 2 + rng.uniform(-3, 3))); oy = int(round((28 - nh) / 2 + rng.uniform(-3, 3)))
    ox = min(max(ox, 0), 28 - nw); oy = min(max(oy, 0), 28 - nh)
    out.paste(im, (ox, oy))
    r = rng.random()
    if r < 0.35: out = out.filter(ImageFilter.MaxFilter(3))             # thick strokes (a pen that draws 2 cells wide)
    elif r < 0.5: out = out.filter(ImageFilter.GaussianBlur(0.8))
    a = np.asarray(out, dtype=np.float32) / 255.0
    if coarse is None: coarse = rng.random() < 0.6
    if coarse:                                                           # the 14 x 14 board of the demo: every cell is 2 x 2 pixels, on or off
        c14 = a.reshape(14, 2, 14, 2).max(axis=(1, 3))
        a = np.kron((c14 > rng.uniform(0.3, 0.6)).astype(np.float32), np.ones((2, 2), np.float32))
        return a
    if rng.random() < 0.4:                                               # the board's drawing: cells are on or off
        a = (a > rng.uniform(0.25, 0.6)).astype(np.float32)
    a = a + np.array([rng.gauss(0, 0.03) for _ in range(784)], dtype=np.float32).reshape(28, 28) * (rng.random() < 0.5)
    return np.clip(a, 0, 1)

def make(fonts, per, seed, coarse=None):
    rng = random.Random(seed)
    X, Y = [], []
    for f in fonts:
        try: ft = ImageFont.truetype(f, rng.choice([36, 44, 52]))
        except Exception: continue
        for dgt in range(10):
            for _ in range(per):
                a = render(ft, str(dgt), rng, coarse)
                if a is not None:
                    X.append(a.reshape(-1)); Y.append(dgt)
    return np.array(X, dtype=np.float32), np.array(Y, dtype=np.int64)

def train(X, Y, Xv, Yv, epochs, seed):
    rng = np.random.RandomState(seed)
    W1 = rng.randn(H1, NIN).astype(np.float32) * math.sqrt(2.0 / NIN); b1 = np.zeros(H1, np.float32)
    W2 = rng.randn(NOUT, H1).astype(np.float32) * math.sqrt(2.0 / H1); b2 = np.zeros(NOUT, np.float32)
    params = [W1, b1, W2, b2]
    m = [np.zeros_like(p) for p in params]; v = [np.zeros_like(p) for p in params]
    t = 0; n = len(X); bs = 128
    for ep in range(epochs):
        idx = rng.permutation(n); loss = 0.0
        lr = 2e-3 * (0.5 * (1 + math.cos(math.pi * ep / epochs)) + 0.02)
        for i in range(0, n, bs):
            xb = X[idx[i:i + bs]]; yb = Y[idx[i:i + bs]]
            h = np.maximum(xb @ W1.T + b1, 0); z = h @ W2.T + b2
            z -= z.max(1, keepdims=True); e = np.exp(z); p = e / e.sum(1, keepdims=True)
            loss += -np.log(p[np.arange(len(yb)), yb] + 1e-9).sum()
            g = p; g[np.arange(len(yb)), yb] -= 1; g /= len(yb)
            gW2 = g.T @ h; gb2 = g.sum(0); gh = g @ W2; gh[h <= 0] = 0
            gW1 = gh.T @ xb; gb1 = gh.sum(0)
            t += 1
            for k, (pp, gg) in enumerate(zip(params, [gW1, gb1, gW2, gb2])):
                gg = gg + 1e-5 * pp
                m[k] = 0.9 * m[k] + 0.1 * gg; v[k] = 0.999 * v[k] + 0.001 * gg * gg
                pp -= lr * (m[k] / (1 - 0.9 ** t)) / (np.sqrt(v[k] / (1 - 0.999 ** t)) + 1e-8)
        acc = (np.argmax(np.maximum(Xv @ W1.T + b1, 0) @ W2.T + b2, 1) == Yv).mean()
        print('epoch %2d  loss %.4f  held-out fonts accuracy %.2f%%' % (ep + 1, loss / n, 100 * acc))
    return W1, b1, W2, b2

# ---- the NPU arithmetic (docs/YSD8007.md): INT32 accumulate, + bias, (v + (1 << (sh-1))) >> sh (arithmetic), ReLU, saturation to INT8
def npu_layer(Wq, xq, bq, sh, relu):
    acc = Wq.astype(np.int64) @ xq.astype(np.int64) + (bq.astype(np.int64) if bq is not None else 0)
    v = (acc + ((1 << (sh - 1)) if sh else 0)) >> sh
    if relu: v = np.maximum(v, 0)
    return np.clip(v, -128, 127).astype(np.int8)

def quantise(W1, b1, W2, b2, Xcal):
    xq_all = np.round(Xcal * 127).astype(np.int64)
    sw1 = np.abs(W1).max() / 127.0; W1q = np.clip(np.round(W1 / sw1), -127, 127).astype(np.int8)
    sx = 1 / 127.0
    b1q = np.round(b1 / (sw1 * sx)).astype(np.int64)
    acc1 = xq_all @ W1q.astype(np.int64).T + b1q
    mx = np.percentile(np.maximum(acc1, 0), 99.9)
    sh1 = max(0, int(math.ceil(math.log2(max(mx, 1) / 127.0))))
    sh_s = sw1 * sx * (1 << sh1)                                   # the scale of a hidden INT8 value
    sw2 = np.abs(W2).max() / 127.0; W2q = np.clip(np.round(W2 / sw2), -127, 127).astype(np.int8)
    b2q = np.round(b2 / (sw2 * sh_s)).astype(np.int64)
    hq = np.clip((acc1 + ((1 << (sh1 - 1)) if sh1 else 0)) >> sh1, 0, 127)
    acc2 = hq @ W2q.astype(np.int64).T + b2q
    mx2 = np.percentile(np.abs(acc2), 99.9)
    sh2 = max(0, int(math.ceil(math.log2(max(mx2, 1) / 127.0))))
    ls = sw2 * sh_s * (1 << sh2)                                   # the scale of an INT8 score
    return W1q, b1q.astype(np.int32), W2q, b2q.astype(np.int32), sh1, sh2, ls

def infer(Wq1, b1q, Wq2, b2q, sh1, sh2, img01):
    x = np.round(img01 * 127).astype(np.int8)
    h = npu_layer(Wq1, x, b1q, sh1, True)
    s = npu_layer(Wq2, h, b2q, sh2, False)
    return s, int(np.argmax(s))                                    # (first maximum: as the NPU's ARGMAX)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('-o', default='build/demo/digits.bin'); ap.add_argument('--epochs', type=int, default=14)
    ap.add_argument('--seed', type=int, default=1); ap.add_argument('--per', type=int, default=24)
    a = ap.parse_args()
    fonts = font_files()
    random.Random(a.seed).shuffle(fonts)
    nv = max(8, len(fonts) // 6)
    fv, ft = fonts[:nv], fonts[nv:]
    print('%d fonts: %d for training, %d held out' % (len(fonts), len(ft), len(fv)))
    X, Y = make(ft, a.per, a.seed); Xv, Yv = make(fv, 6, a.seed + 1)
    Xc, Yc = make(fv, 4, a.seed + 2, True)                              # held-out fonts, only the coarse 14 x 14 pictures
    print('training images %d, held-out images %d' % (len(X), len(Xv)))
    W1, b1, W2, b2 = train(X, Y, Xv, Yv, a.epochs, a.seed)
    q = quantise(W1, b1, W2, b2, X[:6000])
    W1q, b1q, W2q, b2q, sh1, sh2, ls = q
    ok = sum(infer(W1q, b1q, W2q, b2q, sh1, sh2, Xv[i].reshape(-1))[1] == Yv[i] for i in range(len(Xv)))
    print('INT8 (NPU arithmetic) accuracy on held-out fonts: %.2f%%   (shifts %d %d, score scale %.4f)' % (100 * ok / len(Xv), sh1, sh2, ls))
    okc = sum(infer(W1q, b1q, W2q, b2q, sh1, sh2, Xc[i].reshape(-1))[1] == Yc[i] for i in range(len(Xc)))
    print('INT8 accuracy on the coarse 14 x 14 pictures of held-out fonts: %.2f%%' % (100 * okc / len(Xc)))
    # samples for the board: one clean digit per class from the held-out fonts, then a few more
    rng = random.Random(a.seed + 7)
    samp = []
    for dgt in list(range(10)) * 1:
        best = None                                                   # the clear examples: the correct digit with the largest margin to the second score
        for i in range(len(Yv)):
            if Yv[i] != dgt: continue
            sc, am = infer(W1q, b1q, W2q, b2q, sh1, sh2, Xv[i].reshape(-1))
            if am != dgt: continue
            srt = sorted(sc.astype(int).tolist(), reverse=True)
            m = srt[0] - srt[1] + rng.random() * 0.01
            if best is None or m > best[0]: best = (m, i)
        samp.append((np.round(Xv[best[1]] * 127).astype(np.uint8), dgt))
    expt = [min(65535, int(round(256 * math.exp(-d * ls)))) for d in range(64)]
    os.makedirs(os.path.dirname(a.o) or '.', exist_ok=True)
    with open(a.o, 'wb') as f:
        f.write(b'DGT1' + struct.pack('<HHHHI', sh1, sh2, len(samp), 64, 0))
        f.write(struct.pack('<64H', *expt))
        f.write(W1q.astype(np.int8).tobytes()); f.write(b1q.astype('<i4').tobytes())
        f.write(W2q.astype(np.int8).tobytes()); f.write(b2q.astype('<i4').tobytes())
        for img, lab in samp: f.write(img.tobytes() + bytes([lab]))
    print('wrote %s (%d bytes)' % (a.o, os.path.getsize(a.o)))

if __name__ == '__main__':
    main()
