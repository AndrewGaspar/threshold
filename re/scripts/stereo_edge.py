#!/usr/bin/env python3
"""Each eye's black edge, and one eye image against another (docs/stereo.md "The black band").

  stereo_edge.py band A.raw [...]      black columns at each eye's left and right edge
  stereo_edge.py diff REF.raw B.raw    per eye: horizontal offset (px) and mean |diff| inside the edges (/255)
  stereo_edge.py tiles A.raw A2.raw B.raw OUT.png
                                       per eye, 32 px tiles, 48 px off the edges: A against its repeat (noise) and
                                       against B, with the worst tiles; OUT: |A - B| x 8, both eyes
  stereo_edge.py cull OFF.raw OFF2.raw ON.raw
                                       each eye's inner 160 px with cull_widen 0, 0 again and 1: what culling dropped
  stereo_edge.py motion DIR A A2 B     `stereo pan` runs A, A2 (repeat), B in DIR (pan_TAG_NN.raw, _held.raw): image
                                       by image difference, image to image change (shimmer), last moving image
                                       against the held one at the same yaw (ghosting, blur)

Inputs: `stereo grab sbs 0 TAG` (both eyes at full width)."""
import glob
import sys

import numpy as np

from stereo_sbs import raw_load


MASK = False


def eyes(path):
    a = np.clip(raw_load(path)[0][..., :3].astype(np.float64).mean(-1), 0, 1) * 255
    w = a.shape[1] // 2
    if MASK:  # DLSS's own debug text (its indicator is on in the lab), bottom left: drawn into the eye image
        for e in (0, 1):
            a[int(a.shape[0] * .88):, e * w:e * w + int(w * .36)] = 0
    return a[:, :w], a[:, w:2 * w]


def band(e):
    dark = e.max(0) < 1.5
    n = lambda d: len(d) if d.all() else int(np.argmin(d))
    return n(dark), n(dark[::-1])


def cost(a, b, s, m=64):
    w = a.shape[1]
    return np.abs(a[:, m:w - m] - b[:, m + s:w - m + s]).mean()


def tilemap(a, b, t=32, m=48):
    d = np.abs(a - b)[:, m:a.shape[1] - m]
    h, w = d.shape[0] // t * t, d.shape[1] // t * t
    return d[:h, :w].reshape(h // t, t, w // t, t).mean((1, 3))


def tiles(pa, pa2, pb, out):
    from PIL import Image
    A, A2, B = eyes(pa), eyes(pa2), eyes(pb)
    for n, a, a2, b in zip("LR", A, A2, B):
        noise, d = tilemap(a, a2), tilemap(a, b)
        x = d - noise
        top = np.argsort(x.ravel())[::-1][:4]
        at = ["(%d,%d) %.1f/%.1f" % (c * 32 + 64, r * 32 + 16, d[r, c], noise[r, c])
              for r, c in (np.unravel_index(k, x.shape) for k in top)]
        print(n, "mean noise %.3f, A-B %.3f; 99th pct tile %.2f, %.2f; worst (x,y) A-B/noise: %s" %
              (noise.mean(), d.mean(), np.percentile(noise, 99), np.percentile(d, 99), ", ".join(at)))
    img = np.concatenate([np.abs(a - b) * 8 for a, b in zip(A, B)], 1)
    Image.fromarray(np.clip(img, 0, 255).astype(np.uint8)).save(out)


def cull(off, off2, on):
    for n, a, b, c in zip("LR", eyes(off), eyes(off2), eyes(on)):
        w = a.shape[1]
        m = slice(w - 160, w) if n == "L" else slice(0, 160)
        blocks = lambda d: d[:d.shape[0] // 20 * 20, m].reshape(-1, 20, 8, 20).mean((1, 3))
        x, k = blocks(np.abs(a - c)), blocks(np.abs(a - b))
        r, q = np.unravel_index(np.argmax(x - k), x.shape)
        print(n, "inner 160 px: off-on %.2f, off-off %.2f; worst 20 px block at (%d,%d) %.1f, off-off %.1f" %
              (x.mean(), k.mean(), m.start + q * 20, r * 20, x[r, q], k[r, q]))


def motion(d, tags):
    runs = {}
    for t in tags:
        f = sorted(glob.glob("%s/pan_%s_[0-9][0-9].raw" % (d, t)))
        runs[t] = [eyes(p) for p in f], eyes("%s/pan_%s_held.raw" % (d, t))
    a, a2, b = tags
    m = slice(48, -48)
    mad = lambda x, y: np.abs(x[:, m] - y[:, m]).mean()
    for e in (0, 1):
        same = lambda p, q: np.mean([mad(x[e], y[e]) for x, y in zip(runs[p][0], runs[q][0])])
        print("LR"[e], "image by image: %s-%s (noise) %.3f, %s-%s %.3f" % (a, a2, same(a, a2), a, b, same(a, b)))
        for t in tags:
            f, held = runs[t]
            step = [mad(f[i][e], f[i + 1][e]) for i in range(len(f) - 1)]
            print("  %-12s %d images, change per image %.3f (spread %.3f), last moving against held %.3f" %
                  (t, len(f), np.mean(step), np.std(step), mad(f[-1][e], held[e])))


def main():
    v = sys.argv[1:]
    need = {"band": 2, "diff": 3, "tiles": 5, "cull": 4, "motion": 5}
    if not v or len(v) < need.get(v[0], 99):
        sys.exit(__doc__)
    global MASK
    MASK = v[0] != "band"
    if v[0] == "tiles":
        return tiles(*v[1:5])
    if v[0] == "cull":
        return cull(*v[1:4])
    if v[0] == "motion":
        return motion(v[1], v[2:5])
    if sys.argv[1] == "band":
        for p in sys.argv[2:]:
            l, r = eyes(p)
            print(p.rsplit("/", 1)[-1], "%dx%d" % l.shape[::-1], "left eye (left, right edge)", band(l), "right eye", band(r))
        return
    for n, a, b in zip("LR", eyes(sys.argv[2]), eyes(sys.argv[3])):
        c = {s: cost(a, b, s) for s in range(-32, 33)}
        s = min(c, key=c.get)
        sub = 0.0
        if abs(s) < 32 and c[s - 1] + c[s + 1] > 2 * c[s]:
            sub = (c[s - 1] - c[s + 1]) / (2 * (c[s - 1] + c[s + 1] - 2 * c[s]))
        print(n, "offset %+.2f px, |diff| there %.3f, unmoved %.3f" % (s + sub, c[s], c[0]))


main()
