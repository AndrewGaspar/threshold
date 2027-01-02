#!/usr/bin/env python3
"""Does a value of debug.culling take things out of the picture? culling.py DIR: the folder a `night gaps` part came back to.
Per eye, against the pictures without the test (none):
  missing   blocks of 16 x 16 texels whose middle picture differs from none's by more than anything that moves by itself, in per mille; `none-again` says
            how much that is without any change
  flicker   blocks that come and go within one setting, in per mille
Where: MARKED.png in DIR, the differing blocks in red. Smoke, light and people move: compare the rows, and look.
  culling.py specks DIR X0 Y0 X1 Y1    a `night specks` part, a box within the jacket in the LEFT half, in texels of the strip (well within: at the outline the
            two eyes differ by themselves): per setting and eye, in how many pictures something is much darker than in the other eye, and how many texels on average
`culling.py selftest` takes pieces out."""
import glob, os, re, sys
import numpy as np
from PIL import Image, ImageFilter

ORDER = ("none", "none-again", "corrected", "particles", "game")


def small(im):
    im = im.convert("L")
    return np.asarray(im.resize((im.width // 16, im.height // 16), Image.BOX), np.float32)


def compare(stacks):
    """name -> pictures (n, h, w), both halves. Rows of (name, eye, missing, flicker) and the maps."""
    base = np.median(stacks["none"], 0)
    own = stacks["none"].max(0) - stacks["none"].min(0)  # what moves by itself
    rows, maps = [], {}
    for name, s in stacks.items():
        mid = np.median(s, 0)
        gone = np.abs(mid - base) > np.maximum(10, 2 * own)
        jumps = (np.abs(np.diff(s, axis=0)) > 25).sum(0) >= 2
        maps[name], w = gone, base.shape[1] // 2
        for eye, cut in (("left", np.s_[:, :w]), ("right", np.s_[:, w:])):
            rows.append((name, eye, 1000 * gone[cut].mean(), 1000 * jumps[cut].mean()))
    return rows, maps


def main(d):
    stacks, first = {}, {}
    for name in ORDER:
        files = [f for f in sorted(glob.glob(f"{d}/shots/*")) if re.fullmatch(rf"\d+-gaps-{name}\.\w+", os.path.basename(f))][:8]  # the ones standing still
        if len(files) < 4:
            print(f"{name}: only {len(files)} pictures")
            continue
        first[name] = files[0]
        stacks[name] = np.stack([small(Image.open(f)) for f in files])
    if "none" not in stacks:
        sys.exit("no pictures without the test")
    rows, maps = compare(stacks)
    print(f"{'':12} {'eye':6} {'missing':>8} {'flicker':>8}   per mille of the blocks")
    for r in rows:
        print("%-12s %-6s %8.2f %8.2f" % r)
    for name, m in maps.items():
        if name != "none" and m.any():
            im = np.asarray(Image.open(first[name]).convert("RGB")).copy()
            for y, x in zip(*np.nonzero(m)):
                im[16 * y:16 * y + 16, 16 * x:16 * x + 16, 0] = 255
            Image.fromarray(im).save(f"{d}/MARKED-{name}.png")


def dark_spots(eye, other):
    """How many texels of one eye's cloth are much darker than the other eye has it anywhere within 3 texels, in the same picture: the figure moves, so other pictures are no measure."""
    least = np.asarray(Image.fromarray(other.astype(np.uint8)).filter(ImageFilter.MinFilter(7)), np.float32)
    return int(((eye < .7 * least) & (least > 12)).sum())


def specks(d, box):
    x0, y0, x1, y1 = box
    print(f"{'':16} {'eye':6} {'pictures':>8} {'with':>5} {'texels':>7}")
    for name in ("game", "corrected", "none", "particles", "game-again", "corrected-again"):
        n = {"left": [], "right": []}
        for f in sorted(glob.glob(f"{d}/shots/specks-{name}-*.png")):
            if re.fullmatch(rf"specks-{name}-\d+\.png", os.path.basename(f)):
                p = np.asarray(Image.open(f).convert("L"), np.float32)
                w = p.shape[1] // 2
                l, r = p[y0:y1, x0:x1], p[y0:y1, w + x0:w + x1]
                n["left"].append(dark_spots(l, r))
                n["right"].append(dark_spots(r, l))
        for eye, v in n.items():
            if v:
                print(f"{name:16} {eye:6} {len(v):8} {sum(k >= 2 for k in v):5} {np.mean(v):7.1f}")


def selftest():
    rng = np.random.default_rng(1)
    scene = rng.uniform(60, 200, (40, 80)).astype(np.float32)
    shots = lambda s, n=8: np.stack([s + rng.normal(0, 1.5, s.shape) for _ in range(n)])
    hole = scene.copy()
    hole[10:14, 10:14] = 5
    blink = shots(scene)
    blink[::2, 20:22, 60:62] = 5
    rows, _ = compare({"none": shots(scene), "none-again": shots(scene), "corrected": shots(hole), "particles": blink})
    got = {(n, e): (round(m, 1), round(f, 1)) for n, e, m, f in rows}
    assert got["none-again", "left"] == got["none-again", "right"] == (0, 0), got
    assert got["corrected", "left"] == (10, 0) and got["corrected", "right"] == (0, 0), got
    assert got["particles", "right"][1] == 2.5 and got["particles", "left"][1] == 0, got
    cloth = np.full((60, 80), 90.) + rng.normal(0, 3, (60, 80))
    bad = cloth.copy()
    bad[20:23, 30:33] = 4
    assert dark_spots(cloth, cloth) == 0 and dark_spots(bad, cloth) == 9 and dark_spots(cloth, bad) == 0
    print("culling.py: ok")


if sys.argv[1] == "selftest":
    selftest()
elif sys.argv[1] == "specks":
    specks(sys.argv[2], [int(v) for v in sys.argv[3:7]])
else:
    main(sys.argv[1])
