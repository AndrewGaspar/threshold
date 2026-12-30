#!/usr/bin/env python3
"""How far apart the two eyes have a thing: offsets.py X0 Y0 X1 Y1 PICTURE...   (a box around it in pixels of the LEFT half of a half side-by-side picture)
prints left x less right x in pixels of the whole width, both halves stretched to it: negative is behind the screen, as in LAB.md's tables; and how alike the
two are (1 the same; under 0.8 don't believe it). `offsets.py selftest` moves something by a known amount."""
import sys
import numpy as np
from PIL import Image


def offset(a, box, reach=None):
    w, (x0, y0, x1, y1) = a.shape[1] // 2, box
    reach = reach or max(40, w // 20)
    t = a[y0:y1, x0:x1] - a[y0:y1, x0:x1].mean()
    scores = {}
    for d in range(-reach, reach + 1):
        if 0 <= x0 + d and x1 + d <= w:
            r = a[y0:y1, w + x0 + d:w + x1 + d]
            r = r - r.mean()
            scores[d] = float((t * r).sum() / (np.sqrt((t * t).sum() * (r * r).sum()) + 1e-9))
    d = max(scores, key=scores.get)
    at = 0.
    if d - 1 in scores and d + 1 in scores:  # the top of the parabola through the three best
        l, m, r = scores[d - 1], scores[d], scores[d + 1]
        at = (l - r) / (2 * (l - 2 * m + r)) if l - 2 * m + r < 0 else 0.
    return -2 * (d + at), scores[d]


def grey(f):
    return np.asarray(Image.open(f).convert("L"), np.float32)


def selftest():
    rng = np.random.default_rng(3)
    big = np.asarray(Image.fromarray((rng.random((60, 260)) * 255).astype("uint8")).resize((2080, 480), Image.BICUBIC), np.float32)
    ok = True
    for px in (0, 7, -11.5, 20.5):  # of the half
        shifted = np.stack([np.interp(np.arange(1920) + 80 - px, np.arange(2080), row) for row in big])
        got, like = offset(np.hstack([big[:, 80:2000], shifted]), (700, 100, 900, 300))
        ok &= abs(got + 2 * px) < .3 and like > .95
        print(f"moved {px} right in the right eye: {got:+.2f} of the whole width, alike {like:.3f}")
    print("PASSED" if ok else "FAILED")
    sys.exit(not ok)


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        selftest()
    if len(sys.argv) < 6:
        sys.exit(__doc__)
    for f in sys.argv[5:]:
        o, like = offset(grey(f), tuple(map(int, sys.argv[1:5])))
        print(f"{o:+7.2f}  {like:.3f}  {f}")
