#!/usr/bin/env python3
"""Checks every picture that reached the screen, generated ones too: reads rows-NAME.bin ([debug] record, src/record.h).

still FILE [N [REF]]   camera still. Each half must show its own eye in every picture. REF: a recording from the same place without
                  frame generation: tells which eye is which, also when every picture is wrong in the same way
pan FILE [N]      camera turning. Besides, both halves must move, evenly, by the same amount from picture to picture: a half
                  whose generated pictures are copies stands still in between
selftest          made-up recordings, right and with each fault
N: generated pictures per rendered one (default 1); any: not known (dynamic).
Exit code 1 if a check fails. Needs numpy.
"""
import struct, sys
import numpy as np

HEAD = struct.Struct("<8s6I")


def reach(w):
    """The most a half of that width may move between two pictures, in its own pixels."""
    return max(40, w // 24)


def read(path):
    b = open(path, "rb").read()
    magic, w, rows, texel, fmt, count, missed = HEAD.unpack_from(b)
    if magic[:7] != b"ABROWS1":
        sys.exit("not a recording")
    dt = np.dtype([("pair", "<u8"), ("ms", "<f8"), ("px", "u1", (rows, w, texel))])
    a = np.frombuffer(b, dt, count, HEAD.size)
    px = a["px"]
    if fmt == 24:  # R10G10B10A2
        v = px.copy().view("<u4")[..., 0]
        light = ((v & 1023) + (v >> 10 & 1023) * 2.0 + (v >> 20 & 1023)) / 4092
    elif fmt == 10:  # half floats
        f = px.copy().view("<f2").astype(np.float32)
        light = np.clip((f[..., 0] + 2 * f[..., 1] + f[..., 2]) / 4, 0, 4)
    else:
        light = (px[..., 0] * 1.0 + px[..., 1] * 2.0 + px[..., 2]) / 1020
    return a["pair"].astype(int), a["ms"], light.astype(np.float32), missed


def halves(light):
    w = light.shape[2] // 2
    return light[:, :, :w], light[:, :, w:2 * w]


def apart(a, b):
    return np.abs(a - b).mean(axis=(-1, -2))


def lively(h):
    """What changes in a turning half. The rest is left out: the HUD, the character, black walls. In a dark place they outweigh the scene
    (2026-12-30, 3840x2160 HDR)."""
    SHIFT = reach(h.shape[2])
    out = (np.abs(h - np.median(h, 0)) > .015).mean(0) > .15
    return out if out[:, SHIFT:-SHIFT].mean() >= .02 else np.ones_like(out)


def shifts(froms, tos, ma, mb):
    """For each pair of pictures, how far `to` is moved against `from`: (pixels with a fraction). ma, mb: what counts in each."""
    w = froms.shape[2]
    SHIFT = reach(w)
    by = range(-SHIFT, SHIFT + 1)
    use = [ma[:, SHIFT + s:w - SHIFT + s] & mb[:, SHIFT:w - SHIFT] for s in by]
    size = np.array([max(1, u.sum()) for u in use])
    enough = size > size.max() / 4
    out = np.zeros(len(froms))
    for i, (a, b) in enumerate(zip(froms, tos)):
        core = b[:, SHIFT:w - SHIFT]
        e = np.array([((a[:, SHIFT + s:w - SHIFT + s] - core)[u] ** 2).sum() for s, u in zip(by, use)]) / size
        e[~enough] = e.max()
        k = int(e.argmin())
        f = 0.0
        if 0 < k < 2 * SHIFT:
            d = e[k - 1] - 2 * e[k] + e[k + 1]
            f = .5 * (e[k - 1] - e[k + 1]) / d if d > 0 else 0
        out[i] = k - SHIFT + f
    return out


def moves(h):
    """How far each picture moved from the one before."""
    m = lively(h)
    return shifts(h[:-1], h[1:], m, m)


def check(pair, ms, light, missed, n, pan):
    bad, l, r = [], *halves(light)
    known = n is not None
    n = n if known else 1
    count, cycle = len(light), n + 1
    if count < 8 * cycle:
        return ["too few pictures: %d" % count]
    span = (ms[-1] - ms[0]) / 1000
    pairs = pair[-1] - pair[0]
    per = (count - 1) / pairs if pairs else 0
    print(f"{count} pictures in {span:.2f} s ({(count - 1) / span if span else 0:.0f} per s), {per:.2f} per pair, {missed} not read")
    if missed > count * .05:
        bad.append(f"{missed} pictures weren't read")
    if known and abs(per - cycle) > .15 * cycle:
        bad.append(f"{per:.2f} pictures per pair, not {cycle}")
    lit = np.maximum(l.max((1, 2)), r.max((1, 2))) > .02
    black = [i for i in range(count) if min(l[i].max(), r[i].max()) <= .01 < max(l[i].max(), r[i].max())]
    if black:
        bad.append(f"a half is black in {len(black)} pictures: {black[:8]}")
    if lit.mean() < .9:
        bad.append("mostly dark: nothing to see here")
    # Own eye: each half against the halves of the pictures around it (not itself), its own eye's and the other's.
    near = max(2 * cycle, 4)
    own, other = np.zeros((2, count)), np.zeros((2, count))
    for i in range(count):
        j = [k for k in range(max(0, i - near), min(count, i + near + 1)) if k != i]
        for e, (a, b) in enumerate(((l, r), (r, l))):
            own[e, i], other[e, i] = np.median(apart(a[j], a[i])), np.median(apart(b[j], a[i]))
    views = np.median(apart(l, r))
    print(f"left against right {views:.4f}; each half against its own eye {np.median(own):.4f}, against the other's {np.median(other):.4f}")
    if views < 4 / 1020 or views < 1.5 * np.median(own) and not pan:
        bad.append("the halves show the same view: nothing can be said about the eyes")
    if not pan:
        wrong = [i for i in range(count) if (own[:, i] > .7 * other[:, i]).any()]
        if wrong:
            bad.append(f"a half doesn't show its own eye in {len(wrong)} of {count} pictures: {wrong[:8]}")
        for name, h in (("left", l), ("right", r)):
            step, turn = np.median(apart(h[1:], h[:-1])), np.median(apart(h[cycle:], h[:-cycle]))
            if known and n and step > 2 * turn + 1 / 255:
                bad.append(f"the {name} half's pictures alternate: {step:.4f} from one to the next, {turn:.4f} a cycle later")
        odd = [i for i in range(count) if (own[:, i] > 4 * np.median(own, axis=1) + 2 / 255).any()]
        if odd:
            bad.append(f"{len(odd)} pictures unlike the ones around them: {odd[:8]}")
    else:
        # Left against right of the same picture: turning moves both, their distance stays.
        d = shifts(l, r, lively(l), lively(r))
        mid = np.median(d[np.abs(d) > 2]) if (np.abs(d) > 2).mean() > .2 else np.median(d)  # the scene's, not the HUD's
        # In a dark place the HUD, which sits at 0 in both halves, may outweigh the scene: that is no fault. The other side of 0 is the other eye.
        near = 3 * max(1, l.shape[2] / 960)  # near and far things are apart by more in a wider picture
        fits = lambda x: min(mid, 0) - near <= x <= max(mid, 0) + near
        off = [i for i in range(count) if not fits(d[i])]
        if off:  # something close to the camera (a weapon) may outweigh the rest in a picture: then most rows still say what they should
            rows = [shifts(l[off][:, q:q + 1], r[off][:, q:q + 1], lively(l)[q:q + 1], lively(r)[q:q + 1]) for q in range(l.shape[1])]
            off = [i for i, x in zip(off, np.median(rows, 0)) if not fits(x)]
        print(f"the right half's view sits {mid:.1f} px from the left's, {np.percentile(np.abs(d - mid), 95):.1f} px off at most in 95 of 100")
        if len(off) > count * .03:
            bad.append(f"the eyes are apart by another distance in {len(off)} pictures: {off[:8]}")
        ml, mr = moves(l), moves(r)
        turning = np.nonzero(np.maximum(np.abs(ml), np.abs(mr)) > .7)[0]  # the turn may begin after the recording and end before it
        if len(turning) and turning[-1] - turning[0] >= 8 * cycle:
            a = turning[0] - turning[0] % cycle
            ml, mr = ml[a:turning[-1] + 1], mr[a:turning[-1] + 1]
            print(f"turning in {len(ml)} of {count - 1} steps")
        speed = np.median(np.abs(ml))
        print(f"from picture to picture: left {np.median(ml):+.2f} px, right {np.median(mr):+.2f} px")
        if speed > .9 * reach(l.shape[2]):
            bad.append("the camera moves too fast to follow: turn slower (PAN_STEP)")
        elif speed < .7:
            bad.append("the camera hardly moves: pan faster")
        else:
            for name, m, o in (("left", ml, mr), ("right", mr, ml)):
                still = (np.abs(m) < .25 * speed) & (np.abs(o) > .5 * speed)
                if still.mean() > .1:
                    bad.append(f"the {name} half stands still in {still.sum()} of {len(m)} steps while the other moves")
            uneven = np.abs(ml - mr) > max(.35 * speed, .5)
            if uneven.mean() > .1:
                bad.append(f"the halves move differently in {uneven.sum()} of {len(ml)} steps")
            by = [np.median(ml[k::cycle]) for k in range(cycle)], [np.median(mr[k::cycle]) for k in range(cycle)]
            for name, x in zip(("left", "right"), by):
                if known and n and min(map(abs, x)) < .25 * max(map(abs, x)):
                    bad.append(f"the {name} half doesn't move at one place in the cycle: a generated picture is a copy")
            print("by place in the cycle: left " + " ".join(f"{x:+.2f}" for x in by[0]) + ", right " + " ".join(f"{x:+.2f}" for x in by[1]))
    return bad


def against(light, ref):
    """Is the left half the left eye? The camera may have moved a little since REF: both halves by the same shift."""
    (l, r), (a, b) = halves(light), halves(ref)
    if l.shape[1:] != a.shape[1:]:
        return ["the recording to compare with has another size"]
    a, b, w = np.median(a, 0), np.median(b, 0), l.shape[2]
    SHIFT = reach(w)
    pick = range(0, len(l), max(1, len(l) // 24))
    def far(x, y):
        core = x[:, SHIFT:w - SHIFT]
        return np.array([((y[:, SHIFT + s:w - SHIFT + s] - core) ** 2).mean() for s in range(-SHIFT, SHIFT + 1)])
    right = np.array([(far(l[i], a) + far(r[i], b)).min() for i in pick]) ** .5
    swapped = np.array([(far(l[i], b) + far(r[i], a)).min() for i in pick]) ** .5
    print(f"against the pictures without frame generation: {np.median(right):.4f}, with the eyes swapped {np.median(swapped):.4f}")
    bad = [i for i, x, y in zip(pick, right, swapped) if x > y]
    if len(bad) > .1 * len(right):
        return [f"the eyes are swapped in {len(bad)} of {len(right)} pictures looked at: {bad[:8]}"]
    return [] if np.median(right) < .8 * np.median(swapped) else ["can't tell the eyes apart: did the place change?"]


def made(pan, n, fault, seed=3):
    """A recording of a scene at one depth, 7 px apart between the eyes; the camera turns by 2 px a picture if it pans."""
    rng = np.random.default_rng(seed)
    w, rows, count = 480, 9, 96
    scene = rng.random((rows, w + 600))
    for _ in range(3):
        scene = (np.roll(scene, 1, 1) + 2 * scene + np.roll(scene, -1, 1)) / 4
    scene = (scene - scene.min()) / np.ptp(scene) * .8 + .1
    out = np.zeros((count, rows, 2 * w), np.float32)
    at = lambda i, eye: scene[:, 100 + (2 * i if pan else 0) + 7 * eye:][:, :w]
    for i in range(count):
        gen = i % (n + 1) != n
        eyes = [at(i, 0), at(i, 1)]
        if gen and fault == "copy":
            eyes[1] = at(i // (n + 1) * (n + 1) - 1 if i > n else 0, 1)
        if gen and fault == "copy-both":
            eyes = [at(i // (n + 1) * (n + 1) - 1 if i > n else 0, e) for e in (0, 1)]
        if gen and fault == "swap":
            eyes = eyes[::-1]
        if gen and fault == "black":
            eyes[1] = np.zeros_like(eyes[1])
        if gen and fault == "left-twice":
            eyes[1] = eyes[0]
        if fault == "same":
            eyes[1] = eyes[0]
        if fault == "alternate" and gen:
            eyes[1] = eyes[1][:, ::-1]
        out[i] = np.hstack(eyes) + rng.normal(0, .004, (rows, 2 * w))
    pair = np.arange(count) // (n + 1)
    if fault == "no-generated":
        pair = np.arange(count)
    return pair, np.arange(count) * 1000 / 120, out, 10 if fault == "missed" else 0


def selftest():
    rc = 0
    for pan in (False, True):
        for n in (1, 3):
            for fault in ("", "copy", "copy-both", "swap", "black", "left-twice", "same", "alternate", "no-generated", "missed"):
                if fault.startswith("copy") and not pan or fault == "same" and pan:
                    continue  # looks right while nothing moves; and turning, a flat scene seen twice looks like one far away
                print(f"-- {'pan' if pan else 'still'}, {n} generated, {fault or 'right'}")
                bad = check(*made(pan, n, fault), n, pan)
                print("   " + ("; ".join(bad) or "ok"))
                if bool(bad) != bool(fault):
                    print("FAIL"), (rc := 1)
    print("FAILED" if rc else "PASSED")
    return rc


if __name__ == "__main__":
    a = sys.argv[1:]
    if a == ["selftest"]:
        sys.exit(selftest())
    if len(a) not in (2, 3, 4) or a[0] not in ("still", "pan"):
        sys.exit(__doc__)
    got = read(a[1])
    bad = check(*got, (None if a[2] == "any" else int(a[2])) if len(a) > 2 else 1, a[0] == "pan")
    if len(a) > 3:
        bad += against(got[2], read(a[3])[2])
    print("BAD: " + "; ".join(bad) if bad else "every picture ok")
    sys.exit(bool(bad))
