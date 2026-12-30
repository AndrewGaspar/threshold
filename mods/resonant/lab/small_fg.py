#!/usr/bin/env python3
"""small_fg.py selftest | RECORDING N [RECORDING N ...]    small bright things (lamps, sparks, lights far away) in generated pictures while the camera turns
A recording is the mod's (`[debug] record`, as for pictures_fg.py): nine rows of every presented picture, in order; N pictures generated for each
rendered one, `any` for dynamic mode. A thing is a bright spot at most WIDE pixels across on one of the rows. It counts if the rendered pictures before
and after both have it, where the turn brings it. Then each generated picture between them should have it on the way from one to the other: with at least
half the contrast, and at most 2 px off. Without generated pictures (N = 0) every second rendered picture plays that part: the measure of what is
missing anyway, with twice the way between.
Prints how many are missing, and how many one eye has and the other hasn't: those can be seen as a flicker in 3D."""
import os, sys
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np
import pictures_fg as p

WIDE, STRONG, OFF = 6, .06, 2  # pixels of a half 960 wide, more in a wider one; light against both sides (0 to 1); pixels


def contrast(h):
    """How far each pixel is above the brighter of its two sides, WIDE pixels away at the least: (pictures, rows, width)."""
    w = WIDE // 2 + 1
    side = lambda s: np.minimum(np.roll(h, s * w, 2), np.roll(h, s * (w + 1), 2))
    c = h - np.maximum(side(1), side(-1))
    c[:, :, :w + 2] = c[:, :, -w - 2:] = 0
    return c


def spots(c, i):
    a = c[i]
    top = (a > STRONG) & (a >= np.roll(a, 1, 1)) & (a > np.roll(a, -1, 1))
    return list(zip(*np.nonzero(top)))


def best(c, i, row, x):
    """The strongest contrast near x in that row, and where."""
    a, b = max(0, int(round(x)) - OFF), int(round(x)) + OFF + 1
    s = c[i, row, a:b]
    return (float(s.max()), a + int(s.argmax())) if len(s) else (0., int(x))


def rendered(light, pair, n):
    """Indices of the rendered pictures. They are sharper than the generated ones, one in every cycle; where in it the recording doesn't say."""
    count = len(light)
    if n == "0":
        return 1, list(range(count))
    step = int(n) + 1 if n != "any" else int(round((count - 1) / max(1, pair[-1] - pair[0])))
    g = np.abs(np.diff(light, axis=2)).mean((1, 2))
    out, part = [], step * 8
    for a in range(0, count - step, part):
        b = min(count, a + part)
        by = [np.mean(g[a + k:b:step]) for k in range(step)]
        out += range(a + int(np.argmax(by)), b, step)
    return step, sorted(set(out))


def moved(a, b, most):
    """How far the picture went from a to b, in whole pixels."""
    core = b[:, most:-most]
    e = [((a[:, most + s:a.shape[1] - most + s] - core) ** 2).mean() for s in range(-most, most + 1)]
    return most - int(np.argmin(e))  # right is positive


def count(name, pair, light, n):
    global WIDE, OFF
    big = max(1, round(light.shape[2] / 1920))
    WIDE, OFF, near = 6 * big, 2 * big, 14 * big
    step, real = rendered(light, pair, n)
    eyes = p.halves(light)
    # What stands still is the HUD's or the character's: not looked at.
    still = [np.median(h, 0) for h in eyes]
    c = [contrast(h) for h in eyes]
    for e in (0, 1):
        hud = contrast(still[e][None])[0] > STRONG / 2
        hud = hud | np.roll(hud, 1, 1) | np.roll(hud, -1, 1)
        c[e][:, hud] = 0
    jump = 2 if n == "0" else 1
    looked = [0, 0]; gone = [0, 0]; both = one = none = 0; steps = 0
    for a, b in zip(real, real[jump:]):
        if n != "0" and b - a != step:
            continue
        dist = [moved(eyes[e][a], eyes[e][b], 60 * big) for e in (0, 1)]
        if abs(dist[0]) < 2 or abs(dist[0] - dist[1]) > 2 * big:
            continue  # not turning, or the HUD outweighed the scene
        steps += 1
        tracks = [[], []]
        for e in (0, 1):
            for row, x in spots(c[e], a):
                at, xb = best(c[e], b, row, x + dist[e])
                if at > c[e][a, row, x] / 2 and at > STRONG:
                    tracks[e].append((row, x, xb, min(at, c[e][a, row, x])))
        for k in range(a + 1, b):
            part = (k - a) / (b - a)
            seen = []
            for e in (0, 1):
                here = {}
                for row, x, xb, was in tracks[e]:
                    ok = best(c[e], k, row, x + (xb - x) * part)[0] > was / 2
                    looked[e] += 1; gone[e] += not ok
                    here[(row, x)] = ok
                seen.append(here)
            for (row, x), ok in seen[0].items():  # the same thing in the other eye: same row, near px to a side at most
                mates = [v for (r, y), v in seen[1].items() if r == row and abs(int(y) - int(x)) <= near]
                if len(mates) != 1 or sum(1 for (r, y) in seen[0] if r == row and abs(int(y) - int(x)) <= near) != 1:
                    continue  # not certain which is which
                both += ok and mates[0]; one += ok != mates[0]; none += not ok and not mates[0]
    share = lambda a, b: f"{100 * a / b:.1f} %" if b else "-"
    m = both + one + none
    print(f"{name} ({n}): {steps} steps; missing left {share(gone[0], looked[0])} of {looked[0]}, right {share(gone[1], looked[1])} of {looked[1]}; "
          f"known in both eyes {m}: one eye only {share(one, m)}, neither {share(none, m)}")
    return gone[0] / max(1, looked[0]), gone[1] / max(1, looked[1]), one / max(1, m)


def selftest():
    """A dark wall with lights, turning 3 px a picture, the eyes 7 px apart; in the generated pictures a share of the right eye's lights is gone."""
    rng, bad = np.random.default_rng(5), 0
    for wanted in (0, .2):
        for n in (1, 3):
            w, count_ = 960, 120
            scene = np.full((9, w + 600), .1, np.float32) + rng.random((9, w + 600)).astype(np.float32) * .02
            for row in scene:
                for x in range(20, w + 580, 45):
                    row[x + rng.integers(0, 12):][:3] = .6
            out = np.zeros((count_, 9, 2 * w), np.float32)
            for i in range(count_):
                for eye in (0, 1):
                    h = scene[:, 3 * i + 7 * eye:][:, :w].copy()
                    if i % (n + 1):  # generated: softer
                        if eye:
                            for y, x in zip(*np.nonzero(h > .4)):
                                if (x == 0 or h[y, x - 1] <= .4) and rng.random() < wanted:
                                    h[y, x:x + 3] = .1
                        h = (np.roll(h, 1, 1) + 6 * h + np.roll(h, -1, 1)) / 8
                    out[i, :, eye * w:(eye + 1) * w] = h
            left, right, one = count(f"made, {wanted:.0%} gone on the right", np.arange(count_) // (n + 1), out, str(n))
            if left > .02 or abs(right - wanted) > .05 or abs(one - wanted) > .06:
                bad = 1
    print("FAILED" if bad else "PASSED")
    return bad


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        sys.exit(selftest())
    if len(sys.argv) < 3 or len(sys.argv) % 2 == 0:
        sys.exit(__doc__)
    for path, n in zip(sys.argv[1::2], sys.argv[2::2]):
        pair, _, light, _ = p.read(path)
        count(os.path.basename(path), pair, light, n)
