#!/usr/bin/env python3
"""Each eye's black edge, and one eye image against another (docs/stereo.md "The black band").

  stereo_edge.py band A.raw [...]      black columns at each eye's left and right edge
  stereo_edge.py diff REF.raw B.raw    per eye: horizontal offset (px) and mean |diff| inside the edges (/255)
  stereo_edge.py tiles A.raw A2.raw B.raw OUT.png
                                       per eye, 32 px tiles, 48 px off the edges: A against its repeat (noise) and
                                       against B, with the worst tiles; OUT: |A - B| x 8, both eyes
  stereo_edge.py edge REF.raw T1.raw [T2.raw]
                                       the outer 24 px of each eye against the same content inside the picture
                                       of a camera turned a little, next to a band 48 px further in
  stereo_edge.py motion DIR A A2 B     `stereo pan` runs A, A2 (repeat), B in DIR (pan_TAG_NN.raw, _held.raw): image
                                       by image difference, image to image change (shimmer), last moving image
                                       against the held one at the same yaw (ghosting, blur)

Inputs: `stereo grab sbs 0 TAG` (both eyes at full width)."""
import glob
import sys

import numpy as np

from stereo_sbs import raw_load


def eyes(path):
    a = np.clip(raw_load(path)[0][..., :3].astype(np.float64).mean(-1), 0, 1) * 255
    w = a.shape[1] // 2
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


def edge(ref, turned):
    R, T = eyes(ref), [eyes(t) for t in turned]
    w, n, rows = R[0].shape[1], 24, 60
    for e in (0, 1):
        for side in ("left", "right"):
            res = []
            for off in (0, 48):  # the edge band, then one further in
                x = off if side == "left" else w - n - off
                a = R[e][:, x:x + n]
                best = None
                for t in T:
                    for s in range(-320, 321):
                        # the match must lie well inside the turned picture
                        if x + s < 100 or x + s + n > w - 100:
                            continue
                        d = np.abs(a - t[e][:, x + s:x + s + n]).mean(1)
                        h = len(d) // rows * rows
                        c = d[:h].reshape(-1, rows).mean(1)
                        if best is None or d.mean() < best[0]:
                            best = (d.mean(), c.max(), s)
                res.append(best)
            if None in res:
                print("LR"[e], side, "edge: no turned picture has it inside")
                continue
            print("LR"[e], "%-5s edge" % side, "(outer)" if (e == 0) == (side == "left") else "(inner)",
                  "band %.2f (worst 60 rows %.2f, moved %+d); 48 px in %.2f (%.2f)" % (*res[0], *res[1][:2]))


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
    need = {"band": 2, "diff": 3, "tiles": 5, "edge": 3, "motion": 5}
    if not v or len(v) < need.get(v[0], 99):
        sys.exit(__doc__)
    if v[0] == "tiles":
        return tiles(*v[1:5])
    if v[0] == "edge":
        return edge(v[1], v[2:4])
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
