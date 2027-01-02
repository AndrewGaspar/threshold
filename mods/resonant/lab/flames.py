#!/usr/bin/env python3
"""How alike the two eyes see something that flickers in front of a still camera: flames.py X0 Y0 X1 Y1 [NAME=]PICTURE,PICTURE.. ...
The box is in pixels of the LEFT half of a half side-by-side picture; each argument after it is one setting's pictures, 10 or more of each.
Every picture less the still part (the middle value of all pictures of its half, all settings together) is what flickers. Printed for each setting:
  alike   of the flicker, left against right, moved by the still part's own offset: 1 the same, 0 nothing in common; middle of the pictures, and quartiles
  chance  the same between pictures of different moments: what "nothing in common" looks like here
  screen  as `alike`, not moved: above `alike`, the flicker is at the screen's depth
  R/L     how strong the flicker is in the right half against the left; middle and quartiles, and in how many pictures the right is stronger
flames.py selftest: made-up flames with known answers."""
import sys
import numpy as np
from PIL import Image


def blur(a, k=5):
    for ax in (0, 1):
        c = np.cumsum(np.concatenate([np.zeros_like(a.take([0], ax)), a], ax), ax)
        n = a.shape[ax]
        hi, lo = np.minimum(np.arange(n) + k // 2 + 1, n), np.maximum(np.arange(n) - k // 2, 0)
        a = (c.take(hi, ax) - c.take(lo, ax)) / (hi - lo).reshape([-1, 1] if ax == 0 else [1, -1])
    return a


def like(a, b):
    a, b = a - a.mean(), b - b.mean()
    return float((a * b).sum() / np.sqrt((a * a).sum() * (b * b).sum() + 1e-9))


def measure(sets, box, reach=60):
    x0, y0, x1, y1 = box
    first = next(iter(sets.values()))[0]
    w = first.shape[1] // 2
    m = min(reach, x0, w - x1)
    cut = {n: [(blur(p[y0:y1, x0:x1]), blur(p[y0:y1, w + x0 - m:w + x1 + m])) for p in ps] for n, ps in sets.items()}
    every = [p for ps in cut.values() for p in ps]
    still = [np.median([p[e] for p in every], 0) for e in (0, 1)]
    at = lambda r, d: r[:, m + d:m + d + x1 - x0]
    far = max(range(-m, m + 1), key=lambda d: like(still[0], at(still[1], d)))
    out = {"offset": -2 * far, "still": like(still[0], at(still[1], far))}
    for n, ps in cut.items():
        l = [p[0] - still[0] for p in ps]
        r = [p[1] - still[1] for p in ps]
        q = lambda v: np.percentile(v, [25, 50, 75])
        ratio = [np.abs(at(b, far)).mean() / (np.abs(a).mean() + 1e-9) for a, b in zip(l, r)]
        out[n] = {"alike": q([like(a, at(b, far)) for a, b in zip(l, r)]), "screen": q([like(a, at(b, 0)) for a, b in zip(l, r)]),
                  "chance": q([like(l[i], at(r[j], far)) for i in range(len(l)) for j in range(len(r)) if abs(i - j) > 2] or [0]),
                  "ratio": q(ratio), "right": sum(x > 1 for x in ratio), "n": len(ps)}
    return out


def show(o):
    print(f"still part: {o['offset']:+d} of the whole width (negative: behind the screen), alike {o['still']:.3f}")
    for n, v in o.items():
        if isinstance(v, dict):
            t = lambda k: f"{v[k][1]:+.2f} ({v[k][0]:+.2f}..{v[k][2]:+.2f})"
            print(f"{n:16s} alike {t('alike')}  chance {t('chance')}  screen {t('screen')}  R/L {t('ratio')}  right stronger {v['right']} of {v['n']}")


def selftest():
    rng = np.random.default_rng(5)
    w, h, n, off = 960, 300, 12, 14
    room = blur(rng.random((h, w + 80)) * 400, 15)

    def flame():
        return np.clip(blur(rng.standard_normal((h, w + 80)), 25) * 25, 0, None) * 60

    def picture(kind):
        a = flame()
        b = {"same": a, "own": flame(), "strong": 2 * a, "screen": np.roll(a, off, 1)}[kind]
        eye = lambda f, d: (room + f)[:, 40 - d:40 - d + w]
        return np.hstack([eye(a, 0), eye(b, off) if kind != "screen" else room[:, 40 - off:40 - off + w] + a[:, 40:40 + w]]).astype(np.float32)

    o = measure({k: [picture(k) for _ in range(n)] for k in ("same", "own", "strong", "screen")}, (300, 60, 660, 240))
    show(o)
    ok = o["offset"] == -2 * off and o["same"]["alike"][1] > .9 and abs(o["own"]["alike"][1]) < .25 and o["strong"]["ratio"][1] > 1.6
    ok &= .8 < o["same"]["ratio"][1] < 1.25 and o["screen"]["screen"][1] > .9 > .5 + o["screen"]["alike"][1] * .5 and o["same"]["screen"][1] < o["same"]["alike"][1]
    print("PASSED" if ok else "FAILED")
    sys.exit(not ok)


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        selftest()
    if len(sys.argv) < 6:
        sys.exit(__doc__)
    sets = {}
    for i, a in enumerate(sys.argv[5:]):
        name, _, files = a.rpartition("=")
        sets[name or str(i)] = [np.asarray(Image.open(f).convert("L"), np.float32) for f in files.split(",")]
    show(measure(sets, tuple(map(int, sys.argv[1:5]))))
