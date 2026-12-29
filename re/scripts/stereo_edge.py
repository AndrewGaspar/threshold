#!/usr/bin/env python3
"""Each eye's black edge, and one eye image against another (docs/stereo.md "The black band").

  stereo_edge.py band A.raw [...]      black columns at each eye's left and right edge
  stereo_edge.py diff REF.raw B.raw    per eye: horizontal offset (px) and mean |diff| inside the edges (/255)

Inputs: `stereo grab sbs 0 TAG` (both eyes at full width)."""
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


def main():
    if len(sys.argv) < 3 or sys.argv[1] not in ("band", "diff"):
        sys.exit(__doc__)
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
