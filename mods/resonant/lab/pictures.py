#!/usr/bin/env python3
"""Reads the lab session's screenshots (half side-by-side). Needs numpy and Pillow.

glint DIR [WxH+X+Y]   Does a difference between the halves follow the eye's camera or the order of the calls?
                      DIR holds normal-*, swap-*, zero-* and, if made, fzero-*; the crop is in one half's pixels
rate DIR WxH+X+Y      How fast does an effect run in 3D? DIR holds off-*, d-*, e-* with their times in times.txt;
                      the crop is in full-width pixels of the picture with 3D off
depth FILE            Do the halves show two views? Shift between them by tile; fails if it is 0 everywhere (a menu may be)
whole OFF ON          Does each half of ON hold the whole picture of OFF (3D off, same place)?
same A B              Is B the same full-width picture as A (3D off, or refused), not two halves?
speeds DIR            Which parts of the picture run faster with effects_once 0 than with 1? DIR holds off-*, once0-*, once1-*
settle DIR            After a turn, does one eye take longer to calm down (a wrong or shared history)? DIR holds settle-*, the last ones calm
noise DIR             Camera still: how much each eye flickers, and does the noise stick to the screen (the same in both halves at the same
                      place) or to the things (the same after the shift between the eyes)? DIR holds still-*
selftest              all on made-up pictures
"""
import glob, os, re, sys, tempfile
import numpy as np
from PIL import Image


def light(path):  # linear light, as means over it should be
    v = np.asarray(Image.open(path).convert("L"), dtype=float) / 255
    return np.where(v <= .04045, v / 12.92, ((v + .055) / 1.055) ** 2.4)


def crop_of(text):
    w, h, x, y = map(int, re.fullmatch(r"(\d+)x(\d+)\+(\d+)\+(\d+)", text).groups())
    return x, y, w, h


def tiles(a, n=60):
    h, w = a.shape[0] // n * n, a.shape[1] // n * n
    return a[:h, :w].reshape(h // n, n, w // n, n).mean((1, 3))


def halves(d, name):  # per picture: left minus right, by tile, without the overall difference (exposure)
    out, left, right = [], [], []
    for p in sorted(glob.glob(os.path.join(d, name + "-*.png"))):
        a = light(p)
        w = a.shape[1] // 2
        l, r = a[:, :w], a[:, w:2 * w]
        left.append(l), right.append(r)
        t = tiles(l) - tiles(r)
        out.append(t - np.median(t))
    return np.array(out), left, right


def glint(d, crop=None):
    sets = {n: halves(d, n) for n in ("normal", "swap", "zero", "fzero")}
    sets = {n: s for n, s in sets.items() if len(s[0])}
    for n in ("normal", "swap", "zero"):
        if n not in sets or len(sets[n][0]) < 2:
            sys.exit(f"needs two or more {n}-*.png")
    noise = max(3 * np.median([s[0].std(0).mean() for s in sets.values()]), .002)
    if crop is None:  # where the halves differ most
        t = sets["normal"][0].mean(0)
        y, x = np.unravel_index(np.abs(t).argmax(), t.shape)
        crop = (x * 60, y * 60, 60, 60)
        print("largest difference at 60x60+%d+%d" % (x * 60, y * 60))
    x, y, w, h = crop
    v = {}
    for n, (t, left, right) in sets.items():
        # The same difference in every picture, or noise? Means over the crop, with the pictures' own scatter.
        each = [l[y:y + h, x:x + w].mean() - r[y:y + h, x:x + w].mean() - np.median(tiles(l) - tiles(r)) for l, r in zip(left, right)]
        v[n] = np.mean(each)
        far = np.abs(t.mean(0)) > noise
        print(f"{n:7s} left - right in the crop {v[n]:+.4f} (scatter {np.std(each):.4f}); tiles over the noise ({noise:.4f}): {far.sum()} of {far.size}")
    a, s, z = v["normal"], v["swap"], v["zero"]
    if abs(a) < noise:
        r = "no difference here now: nothing to explain"
    elif abs(z) > .5 * abs(a) and a * z > 0:
        r = "ORDER: it stays with both eyes at the same place: a history or a once-per-update thing is shared"
    elif abs(z) < max(noise, .25 * abs(a)) and a * s < 0 and abs(s) > .5 * abs(a):
        r = "VIEW: it changes sides with the cameras and is gone when they are the same: a glint, not a fault"
    elif abs(z) < max(noise, .25 * abs(a)) and a * s > 0:
        r = "UNCLEAR: gone with equal cameras, yet it stays on its side when they are swapped: a history that only shows with parallax"
    else:
        r = "UNCLEAR: mixed; repeat it, and look at the pictures"
    print(r)
    if "fzero" in v and abs(z) >= noise:
        print("with stage f: " + ("gone: one of the histories f splits" if abs(v["fzero"]) < .5 * abs(z) else "still there: none of the histories f splits"))
    return r.split(":")[0]


def depth(path, reach=40):
    """The halves of one picture: how far each tile with detail is shifted, in pixels of a half."""
    im = Image.open(path).convert("L")
    if im.width > 1920:
        im = im.resize((1920, im.height * 1920 // im.width), Image.BOX)
    im = np.asarray(im, dtype=float)
    w, found = im.shape[1] // 2, []
    left, right = im[:, :w], im[:, w:]
    for y in range(int(im.shape[0] * .2), int(im.shape[0] * .8) - 48, 48):  # the HUD sits near the edges
        for x in range(int(w * .2), int(w * .8) - 48, 48):
            a = left[y:y + 48, x:x + 48] - left[y:y + 48, x:x + 48].mean()
            if a.std() < 1.5: continue
            fit = {}
            for s in range(-min(reach, x), min(reach, w - x - 48) + 1):
                b = right[y:y + 48, x + s:x + s + 48]
                b = b - b.mean()
                fit[s] = (a * b).sum() / max(np.sqrt((a * a).sum() * (b * b).sum()), 1e-9)
            s = max(fit, key=fit.get)
            if fit[s] > .8: found.append(s)
    if len(found) < 5:
        print("depth: CAN'T TELL: too little detail")
        return True
    moved = np.mean(np.array(found) != 0)
    print(f"depth: {len(found)} tiles, shifts {min(found)} to {max(found)} px, {moved:.0%} shifted: "
          + ("ok" if moved > .1 else "BAD: both halves show the same view"))
    return bool(moved > .1)


def whole(off, on):
    small = lambda im: np.asarray(im.resize((64, 72), Image.BOX), dtype=float)
    like = lambda a, b: float(np.corrcoef(a.ravel(), b.ravel())[0, 1])
    a, b = (Image.open(p).convert("L") for p in (off, on))
    half = lambda im, i: im.crop((im.width // 2 * i, 0, im.width // 2 * (i + 1), im.height))
    ok = a.size == b.size
    for i, side in enumerate(("left", "right")):
        h = small(half(b, i))
        full, part = like(h, small(a)), max(like(h, small(half(a, 0))), like(h, small(half(a, 1))))
        good = full > .8 and full > part and .5 < (h.mean() + 1) / (small(a).mean() + 1) < 2
        ok &= good
        print(f"{side} half: like the whole picture {full:.2f}, like half of it {part:.2f}, brightness {h.mean():.0f} against {small(a).mean():.0f}: {'ok' if good else 'BAD'}")
    return bool(ok)


def same(a, b):
    im = [Image.open(p).convert("L") for p in (a, b)]
    small = lambda i: np.asarray(i.resize((128, 72), Image.BOX), dtype=float)
    a, b = small(im[0]), small(im[1])
    like = float(np.corrcoef(a.ravel(), b.ravel())[0, 1])
    ok = im[0].size == im[1].size and like > .8 and .5 < (b.mean() + 1) / (a.mean() + 1) < 2
    print(f"the whole picture: {like:.2f} alike, brightness {b.mean():.0f} against {a.mean():.0f}: {'ok' if ok else 'BAD'}")
    return bool(ok)


def curve(shots, times):  # mean picture difference against the time between two shots
    dt, dd = [], []
    for i in range(len(shots)):
        for j in range(i + 1, len(shots)):
            dt.append(times[j] - times[i]), dd.append(np.sqrt(((shots[i] - shots[j]) ** 2).mean()))
    return np.array(dt), np.array(dd)


def rate(d, crop):
    x, y, w, h = crop
    when = dict((k, float(v)) for k, v in (l.split() for l in open(os.path.join(d, "times.txt"))))
    series = {}
    for n in ("off", "d", "e"):
        ps = sorted(glob.glob(os.path.join(d, n + "-*.png")), key=lambda p: when[os.path.basename(p)])
        ts = [when[os.path.basename(p)] for p in ps]
        pics = [light(p) for p in ps]
        W = pics[0].shape[1]
        if n == "off":
            series["off"] = [np.asarray(Image.fromarray(p[y:y + h, x:x + w]).resize((max(w // 2, 1), h))) for p in pics], ts
        else:
            for side, o in (("left", 0), ("right", W // 2)):
                series[f"{n} {side}"] = [p[y:y + h, o + x // 2:o + x // 2 + max(w // 2, 1)] for p in pics], ts
    bdt, bdd = curve(*series["off"])
    order = np.argsort(bdt)
    # the reference curve, smoothed over neighbours in time
    k = max(len(bdt) // 12, 1)
    rt = np.convolve(bdt[order], np.ones(k) / k, "valid")
    rd = np.convolve(bdd[order], np.ones(k) / k, "valid")
    print(f"3D off: {len(series['off'][0])} shots, differences {rd.min():.4f} to {rd.max():.4f}")
    if rd.max() < 1.5 * rd.min() + .002:
        print("CAN'T TELL: the crop changes no more over seconds than between neighbouring shots. A slower or larger effect is needed")
        return None
    out = {}
    speeds = np.geomspace(.33, 3, 45)
    for n, s in series.items():
        if n == "off":
            continue
        t, dd = curve(*s)
        err = []
        for v in speeds:
            ok = (t * v >= rt[0]) & (t * v <= rt[-1])
            err.append(np.sqrt(((np.interp(t[ok] * v, rt, rd) - dd[ok]) ** 2).mean()) if ok.sum() > 10 else np.inf)
        best = speeds[int(np.argmin(err))]
        out[n] = best
        print(f"{n:8s} looks {best:.2f} times as fast (misfit {min(err):.4f}, {np.interp(1, speeds, err):.4f} at 1, {np.interp(2, speeds, err):.4f} at 2)")
    return out


def speeds(d):
    """Per tile of 120 squeezed pixels: the speed in 3D against 3D off, for effects_once 0 and 1."""
    when = dict((k, float(v)) for k, v in (l.split() for l in open(os.path.join(d, "times.txt"))))
    sets = {}
    for n in ("off", "once0", "once1"):
        ps = sorted(glob.glob(os.path.join(d, n + "-*.png")), key=lambda p: when[os.path.basename(p)])
        if len(ps) < 8:
            sys.exit(f"needs eight or more {n}-*.png")
        pics = []
        for p in ps:  # the left half, or all of the picture with 3D off, as 240 x 270
            a = Image.fromarray(light(p).astype("float32"))
            pics.append(np.asarray((a if n == "off" else a.crop((0, 0, a.width // 2, a.height))).resize((240, 270), Image.BOX)))
        t = np.array([when[os.path.basename(p)] for p in ps])
        i, j = np.triu_indices(len(ps), 1)
        diff = np.array([(pics[a] - pics[b]) ** 2 for a, b in zip(i, j)])
        diff = np.sqrt(diff.reshape(len(i), 9, 30, 8, 30).mean((2, 4)))
        sets[n] = t[j] - t[i], diff
    v = np.geomspace(.4, 2.8, 40)
    faster, rows = [], []
    for y in range(9):
        for x in range(8):
            dt, dd = sets["off"][0], sets["off"][1][:, y, x]
            o = np.argsort(dt)
            k = max(len(dt) // 12, 1)
            rt, rd = (np.convolve(a[o], np.ones(k) / k, "valid") for a in (dt, dd))
            if rd.max() < 1.5 * rd.min() + .002:
                continue
            row = []
            for n in ("once0", "once1"):
                t, e = sets[n][0], sets[n][1][:, y, x]
                err = [np.sqrt(((np.interp(t[ok] * s, rt, rd) - e[ok]) ** 2).mean()) if (ok := (t * s >= rt[0]) & (t * s <= rt[-1])).sum() > 10 else np.inf for s in v]
                b = int(np.argmin(err))
                row += [v[b], err[b] / (rd.max() - rd.min())]
            rows.append((x, y, *row))
            if row[1] < .3 and row[3] < .3 and row[0] > 1.5 * row[2]:
                faster.append((x, y))
    if not rows:
        print("CAN'T TELL: nothing here changes slowly enough")
        return None
    for x, y, a, ea, b, eb in rows:
        print(f"tile {x},{y}: effects_once 0 {a:.2f} times as fast (misfit {ea:.2f}), 1 {b:.2f} (misfit {eb:.2f})")
    good = [r for r in rows if r[3] < .3 and r[5] < .3]
    print(f"{len(rows)} moving tiles, {len(good)} with a usable fit, {len(faster)} faster with effects_once 0: {faster}")
    return faster if good else None


def both(d, name):
    """The halves of every picture, brought to 960x1080 so that sizes compare."""
    out = []
    for p in sorted(glob.glob(os.path.join(d, name + "-*.png"))):
        im = Image.open(p).convert("L").resize((1920, 1080), Image.BOX)
        a = np.asarray(im, dtype=float) / 255
        out.append((a[:, :960], a[:, 960:]))
    if len(out) < 6:
        sys.exit(f"needs six or more {name}-*.png")
    return np.array(out)  # picture, eye, y, x


def settle(d):
    a = both(d, "settle")
    calm = a[-3:].mean(0)
    floor = np.abs(a[-3:] - calm).mean((0, 2, 3))
    off = np.maximum(np.abs(a[:-3] - calm).mean((2, 3)) - floor, 0)
    for i, (l, r) in enumerate(off):
        print(f"picture {i}: away from the calm one by {100 * l:.2f} % left, {100 * r:.2f} % right")
    l, r = (off.sum(0) + .001) / (off[0] + .001)  # against where that eye started
    ok = max(l, r) / min(l, r) < 1.6
    print(f"time to calm down: left {l:.2f}, right {r:.2f}: " + ("alike" if ok else "ONE EYE TAKES LONGER"))
    return bool(ok)


def noise(d):
    a = both(d, "still")
    rest = a - a.mean(0)
    sd = rest.std(0)
    print(f"flicker: left {100 * sd[0].mean():.3f} %, right {100 * sd[1].mean():.3f} % (worst tiles {100 * np.percentile(tiles(sd[0]), 98):.2f}, {100 * np.percentile(tiles(sd[1]), 98):.2f})")
    ratio = (sd[0].mean() + 2e-4) / (sd[1].mean() + 2e-4)
    n, reach, screen, things = 60, 24, [], []
    m = a.mean(0)
    np.seterr(invalid="ignore", divide="ignore")
    for y in range(0, 1080, n):
        for x in range(n, 960 - 2 * n, n):
            t = m[0, y:y + n, x:x + n]
            if t.std() < .01 or sd[0, y:y + n, x:x + n].mean() < .002:
                continue  # nothing to match the eyes by, or no noise
            like = [np.corrcoef(t.ravel(), m[1, y:y + n, x + s:x + s + n].ravel())[0, 1] for s in range(-reach, reach + 1)]
            s = int(np.argmax(like)) - reach
            if not max(like) >= .8 or abs(s) < 4:
                continue  # at screen depth the two can't be told apart
            r = rest[:, 0, y:y + n, x:x + n].ravel()
            with_ = lambda k: np.corrcoef(r, rest[:, 1, y:y + n, x + k:x + k + n].ravel())[0, 1]
            screen.append(with_(0)), things.append(with_(s))
    if len(screen) < 5:
        verdict = "too little noise away from screen depth to tell"
        print(verdict)
    else:
        p, q = float(np.median(screen)), float(np.median(things))
        verdict = "AT SCREEN DEPTH" if p > .1 and p > 1.5 * q else "on the things" if q > .1 and q > 1.5 * p else "different in the two eyes"
        print(f"the noise of {len(screen)} tiles away from screen depth: {p:.2f} alike at the same place, {q:.2f} at the same thing: {verdict}")
    if not .67 < ratio < 1.5:
        print("ONE EYE FLICKERS MORE")
    return verdict, bool(.67 < ratio < 1.5)


def selftest():
    rng = np.random.default_rng(1)

    def save(p, a):
        a = np.clip(a, 0, 1)
        a = np.where(a <= .0031308, a * 12.92, 1.055 * a ** (1 / 2.4) - .055)
        Image.fromarray((a * 255 + .5).astype("uint8")).save(p)

    base = .2 + .05 * rng.random((1080, 960))
    for kind, want in (("view", "VIEW"), ("order", "ORDER"), ("none", "no difference here now")):
        with tempfile.TemporaryDirectory() as d:
            for n in ("normal", "swap", "zero"):
                for i in range(4):
                    l, r = (base + .01 * rng.standard_normal(base.shape) for _ in "lr")
                    if kind == "order":
                        l[600:720, 300:420] += .2
                    if kind == "view" and n != "zero":
                        (l if n == "normal" else r)[600:720, 300:420] += .2
                    save(f"{d}/{n}-{i}.png", np.hstack([l, r]))
            assert glint(d) == want, kind
    with tempfile.TemporaryDirectory() as d:
        for shift in (0, 7):
            save(d + "/x.png", np.hstack([base, np.roll(base, shift, 1)]) + .002 * rng.standard_normal((1080, 1920)))
            assert depth(d + "/x.png") == (shift > 0)
    with tempfile.TemporaryDirectory() as d:
        a = np.asarray(Image.fromarray((rng.random((9, 16)) * 200 + 20).astype("uint8")).resize((1920, 1080), Image.BICUBIC), dtype=float) / 255
        save(d + "/off.png", a)
        save(d + "/good.png", np.hstack([a[:, ::2], np.roll(a[:, ::2], 6, 1)]))
        save(d + "/cut.png", a)  # each half shows half the picture
        save(d + "/black.png", np.hstack([a[:, ::2], 0 * a[:, ::2]]))
        assert whole(d + "/off.png", d + "/good.png") and not whole(d + "/off.png", d + "/cut.png") and not whole(d + "/off.png", d + "/black.png")
        assert same(d + "/off.png", d + "/cut.png") and not same(d + "/off.png", d + "/good.png")
    with tempfile.TemporaryDirectory() as d, open(d + "/times.txt", "w") as f:
        yy, xx = np.mgrid[0:200, 0:400]
        look = lambda t: .4 + .3 * np.sin(xx / 25 + t * .8)  # drifts slowly
        for n, (vl, vr) in {"off": (1, 1), "d": (1, 1), "e": (2, 2)}.items():
            t = 50 * rng.random()
            for i in range(24):
                t += .35 + .1 * rng.random()
                a = look(t) if n == "off" else np.hstack([look(t * vl)[:, ::2], look(t * vr)[:, ::2]])
                save(f"{d}/{n}-{i:02d}.png", a + .01 * rng.standard_normal(a.shape))
                f.write(f"{n}-{i:02d}.png {t}\n")
        f.flush()
        v = rate(d, (0, 0, 400, 200))
        assert .85 < v["d left"] < 1.15 and 1.7 < v["e left"] < 2.3 and 1.7 < v["e right"] < 2.3
    with tempfile.TemporaryDirectory() as d, open(d + "/times.txt", "w") as f:  # one effect that doubles, one that doesn't
        yy, xx = np.mgrid[0:120, 0:960]
        for n, fast in {"off": 1, "once0": 2, "once1": 1}.items():
            t = 50 * rng.random()
            for i in range(24):
                t += .35 + .1 * rng.random()
                a = np.full((1080, 960), .2)
                a[120:240] = .4 + .3 * np.sin(xx / 60 + yy / 40 + t * .8 * fast)
                a[600:720] = .4 + .3 * np.sin(xx / 50 + t * .7)
                a = np.repeat(a, 2, 1) if n == "off" else np.hstack([a, a])
                save(f"{d}/{n}-{i:02d}.png", a + .01 * rng.standard_normal(a.shape))
                f.write(f"{n}-{i:02d}.png {t}\n")
        f.flush()
        got = speeds(d)
        assert got and len(got) >= 6 and all(y == 1 for x, y in got), got
    from PIL import ImageFilter
    grain = lambda *s: np.asarray(Image.fromarray((rng.random(s) * 255).astype("uint8")).filter(ImageFilter.GaussianBlur(2)), dtype=float) / 255
    room = .2 + .5 * grain(1080, 1000)
    eyes = lambda n1, n2: np.clip(np.hstack([room[:, 20:980] + n1, room[:, 10:970] + n2]), 0, 1)  # everything 10 px apart
    raw = lambda p, a: Image.fromarray((np.clip(a, 0, 1) * 255 + .5).astype("uint8")).save(p)
    for kind, want in (("screen", "AT SCREEN DEPTH"), ("things", "on the things"), ("own", "different in the two eyes"), ("none", "too little noise away from screen depth to tell")):
        with tempfile.TemporaryDirectory() as d:
            for i in range(8):
                n = .03 * rng.standard_normal((1080, 1000)) * (kind != "none")
                raw(f"{d}/still-{i}.png", eyes(n[:, 20:980], n[:, 20:980] if kind == "screen" else n[:, 10:970] if kind == "things" else .03 * rng.standard_normal((1080, 960)) * (kind == "own")))
            assert noise(d) == (want, True), kind
    for slow in (0, 1):
        with tempfile.TemporaryDirectory() as d:
            for i in range(10):
                ghost = np.zeros((1080, 960))
                ghost[300:700, 200:600] = .3
                raw(f"{d}/settle-{i}.png", eyes(ghost * .4 ** i, ghost * (.4 + .4 * slow) ** i))
            assert settle(d) == (not slow)
    print("selftest passed")


if __name__ == "__main__":
    a = sys.argv[1:]
    if a[:1] == ["selftest"]:
        selftest()
    elif a[:1] == ["glint"] and len(a) in (2, 3):
        glint(a[1], crop_of(a[2]) if len(a) == 3 else None)
    elif a[:1] == ["rate"] and len(a) == 3:
        rate(a[1], crop_of(a[2]))
    elif a[:1] == ["speeds"] and len(a) == 2:
        speeds(a[1])
    elif a[:1] == ["whole"] and len(a) == 3:
        sys.exit(not whole(a[1], a[2]))
    elif a[:1] == ["same"] and len(a) == 3:
        sys.exit(not same(a[1], a[2]))
    elif a[:1] == ["settle"] and len(a) == 2:
        sys.exit(not settle(a[1]))
    elif a[:1] == ["noise"] and len(a) == 2:
        sys.exit(not noise(a[1])[1])
    elif a[:1] == ["depth"] and len(a) == 2:
        sys.exit(not depth(a[1]))
    else:
        sys.exit(__doc__)
