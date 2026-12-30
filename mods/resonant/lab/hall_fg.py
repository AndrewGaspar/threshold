#!/usr/bin/env python3
"""hall_fg.py selftest | RECORDING N [RECORDING N ...]     the infinite hallway's copies in every presented picture, both eyes
A recording (pictures_fg.py's) made with `[debug] rows` through the tall lights beside the openings, looking straight in from where the save starts.
Copies 2 and 3 are at half and a quarter of copy 1's distance from the middle: that finds them, also some steps from there. Then each is followed from picture to picture.
Prints per copy: the offset (left eye's x less the right eye's, in pixels of the whole width, both halves stretched to it: negative is behind the screen;
infinity about -40 at 3840), for the rendered and the generated pictures; how much x and the offset tremble around a smooth path of 0.2 s; how often the light isn't there.
No verdict: a light that the character covers, or whose place something else bright has, shows in the recording without generated pictures as well."""
import os, sys
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import numpy as np
import pictures_fg as p

MID, AWAY = 946 / 1920, 182.5 / 1920  # copy 1's lights are at MID -+ AWAY in the left half where the save starts, 2026-12-30
EYE, REACH = 21 / 1920, 9 / 1920      # and this much further right in the right one: they are behind the screen


def lit(h):
    """One line out of the rows: how much brighter each pixel is than both of its sides. The rows' median: a light is there in most of them."""
    w = max(3, round(h.shape[2] * 14 / 1920))
    side = lambda s: np.minimum(np.roll(h, s * w, 2), np.roll(h, s * (w + 4), 2))
    c = np.median(h - np.maximum(side(1), side(-1)), 1)
    c[:, :2 * w] = c[:, -2 * w:] = 0
    return np.clip(c, 0, None)


def at(line, x, reach):
    """The light nearest to being the strongest within reach of x: its middle, with a fraction, and its strength."""
    a, b = max(0, int(x - reach)), min(len(line), int(x + reach) + 2)
    if b - a < 3 or line[a:b].max() <= 0:
        return x, 0.
    k = a + int(line[a:b].argmax())
    q = slice(max(0, k - 5), k + 6)
    v = line[q] * (line[q] > line[k] / 2)
    return float((v * np.arange(q.start, q.start + len(v))).sum() / v.sum()), float(line[k])


def follow(line, x, reach, most):
    """Its x in each picture, until it is gone for more than `most` pictures: walking up, a light may go out or behind something for good."""
    out, s0, last = np.full(len(line), np.nan), None, 0
    for i, l in enumerate(line):
        y, s = at(l, x, reach)
        s0 = s if s0 is None else s0
        if s > .4 * s0 and s > .03:
            out[i], last = y, i
            x = y
            s0 += (s - s0) * .1
        elif i - last > most:
            break
    return out


def tremble(x, ms):
    """What is left of x after a parabola over the 0.2 s around each picture: as many ms with pictures generated and without."""
    out = []
    for i in range(len(x)):
        q = np.abs(ms - ms[i]) <= 100
        q &= ~np.isnan(x)
        if np.isnan(x[i]) or q.sum() < 7:
            continue
        t = ms[q] - ms[i]
        out.append(x[i] - np.polyval(np.polyfit(t, x[q], 2), 0))
    return float(np.sqrt(np.mean(np.square(out)))) if out else float("nan")


def find(l, r):
    """Copy 1's middle and distance: where the lights of all three copies are, in both eyes, in the first pictures. The room's own are twice as far out,
    so half to double isn't searched: .72 to 1.4 of where they were. Some may be covered."""
    w = len(l)
    near = lambda v: np.max([np.roll(v, k) for k in range(-max(1, w // 960), max(1, w // 960) + 1)], 0)
    a = np.minimum(near(l), .3) + np.minimum(np.max([np.roll(near(r), -int(k)) for k in range(int((EYE - REACH) * w), int((EYE + REACH) * w) + 1)], 0), .3)
    best = 0, 0, 0
    for away in np.arange(.72 * AWAY * w, 1.4 * AWAY * w, w / 1920):
        m = np.arange(int((MID - .012) * w), int((MID + .012) * w))
        score = sum(a[np.rint(m + s * away / c).astype(int)] / c ** .5 for c in (1, 2, 4) for s in (-1, 1))
        if score.max() > best[0]:
            best = float(score.max()), int(m[score.argmax()]), float(away)
    return best


def look(name, pair, ms, light, n):
    l, r = (lit(h) for h in p.halves(light))
    w = l.shape[1]
    first = np.r_[0, np.nonzero(np.diff(pair))[0] + 1]
    group = np.searchsorted(first, np.arange(len(pair)), "right") - 1
    place, sizes = np.arange(len(pair)) - first[group], np.diff(np.r_[first, len(pair)])
    cycle = 1 if n == "0" else int(np.median(sizes))
    whole = sizes[group] == cycle
    # The rendered picture is the sharpest of its pair's; which one that is depends on when the count of pairs moves on, so on the recording.
    sharp = np.abs(np.diff(light, axis=2)).mean((1, 2))
    tops = [int(np.argmax(sharp[f:f + cycle])) for f, k in zip(first, sizes) if k == cycle]
    real = max(set(tops), key=tops.count) if tops else 0
    score, mid, away = find(np.median(l[:4], 0), np.median(r[:4], 0))
    if score < .5:
        print(f"{name} ({n}): copy 1's lights aren't near where the save starts ({score:.2f}): look at a picture")
        return None
    res = {}
    print(f"{name} ({n}): {len(pair)} pictures of {len(first)} pairs in {(ms[-1] - ms[0]) / 1000:.1f} s; copy 1's lights {away:.0f} px to both sides of {mid} of {w}" +
          (f"; rendered: number {real} of 0 to {cycle - 1} (the sharpest in {tops.count(real) / len(tops):.0%}{'' if tops.count(real) > .6 * len(tops) else ': NOT CERTAIN, read the offsets by number'})" if cycle > 1 else ""))
    for copy in (1, 2, 3):
        for side, x in (("left", mid - away / 2 ** (copy - 1)), ("right", mid + away / 2 ** (copy - 1))):
            reach = max(3, .008 * w / copy)
            x0, s = at(l[0], x, 1.3 * reach)
            y0, t = at(r[0], x0 + EYE * w, REACH * w)
            if min(s, t) < .05:
                print(f"  copy {copy}, {side} light: covered or too faint")
                continue
            most = 1000 * .1 * (len(ms) - 1) / max(1., ms[-1] - ms[0])
            xl, xr = follow(l, x0, reach, most), follow(r, y0, reach, most)
            seen = np.nonzero(~np.isnan(xl + xr))[0]
            if len(seen) < 8 * cycle:
                print(f"  copy {copy}, {side} light: lost after {len(seen)} pictures")
                continue
            z = seen[-1] + 1  # followed so far
            xl[z:] = xr[z:] = np.nan
            off = 2 * (xl - xr)
            by = [np.nanmedian(off[whole & (place == k)]) if (~np.isnan(off[whole & (place == k)])).any() else np.nan for k in range(cycle)]
            made_ = off[whole & (place != real)]
            gone = [float(np.isnan(v).mean()) for v in (xl[:z], xr[:z])]
            one = float((np.isnan(xl[:z]) != np.isnan(xr[:z])).mean())
            t = tremble(xl, ms), tremble(xr, ms), tremble(off, ms)
            res[copy, side] = by[real], float(np.nanmedian(made_)) if cycle > 1 else by[real], t[2]
            print(f"  copy {copy}, {side} light, {(ms[z - 1] - ms[0]) / 1000:.1f} s: offset {by[real]:+.1f} rendered" + (f", {res[copy, side][1]:+.1f} generated (by number " + " ".join(f"{v:+.1f}" for v in by) + ")" if cycle > 1 else "") +
                  f"; trembles by {t[0]:.2f} and {t[1]:.2f} px in the eyes, the offset by {t[2]:.2f}; not there {gone[0]:.0%} and {gone[1]:.0%}, in one eye only {one:.0%}; went {np.nanmax(xl) - np.nanmin(xl):.0f} px")
    return res


def made(cycle, wrong=0., shake=0., near=1.):
    """Lights of the room and three copies at offset -42, growing slowly as in walking up; in generated pictures copy 2 is off by `wrong` px in the right eye,
    all shake, and all are a little fainter."""
    rng, w, count = np.random.default_rng(1), 1920, 240
    out = np.zeros((count, 9, 2 * w), np.float32) + .1
    for i in range(count):
        for eye in (0, 1):
            for copy in (0, 1, 2, 3):
                for s in (-1, 1):
                    x = 946 + s * 182.5 * near / 2. ** (copy - 1) * (1 + .0004 * i) + 21 * eye
                    if i % cycle:
                        x += (wrong if copy == 2 and eye else 0) + rng.normal() * shake
                    out[i, :, eye * w:(eye + 1) * w] += (.45 if i % cycle else .5) * np.exp(-((np.arange(w) - x) / 2.) ** 2).astype(np.float32)
    return np.arange(count) // cycle, np.arange(count) * 1000 / 60 / cycle, out


def selftest():
    ok = True
    for cycle, wrong, shake, near in ((1, 0, 0, 1), (4, 0, 0, 1), (4, 0, 0, .8), (4, 0, 0, 1.25), (4, 3, 0, 1), (4, 0, .7, 1)):
        r = look(f"made: off by {wrong}, shaking by {shake}, {near} as near", *made(cycle, wrong, shake, near), str(cycle - 1))
        want = lambda copy: -42 - 2 * wrong * (copy == 2)
        fine = r is not None and len(r) == 6 and all(abs(o + 42) < .5 and abs(g - want(c)) < .5 and (t > .5) == (shake > 0 or (wrong > 0 and c == 2)) for (c, _), (o, g, t) in r.items())
        print("  as made" if fine else "  NOT AS MADE"); ok &= fine
    dark = np.arange(60), np.arange(60) * 16., np.random.default_rng(2).random((60, 9, 3840)).astype(np.float32) * .1
    ok &= look("made: another place", *dark, "0") is None
    print("PASSED" if ok else "FAILED")
    return not ok


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        sys.exit(selftest())
    if len(sys.argv) < 3 or len(sys.argv) % 2 == 0:
        sys.exit(__doc__)
    for path, n in zip(sys.argv[1::2], sys.argv[2::2]):
        pair, ms, light, _ = p.read(path)
        look(os.path.basename(path), pair, ms, light, n)
