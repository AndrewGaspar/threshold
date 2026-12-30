#!/usr/bin/env python3
"""Counts small black specks in one place of both halves: specks.py X0 Y0 X1 Y1 PICTURE...   (the box in pixels of the LEFT half; both halves are searched,
the right one a little wider for the disparity). `specks.py selftest` puts some in. A speck: 2 to 60 pixels in one piece, darker than 0.4 of the
median around them. Black print and creases stay in every picture: compare the arms of a test, not one number."""
import sys
import numpy as np
from PIL import Image, ImageFilter


def specks(light):
    """light: u8 picture. How many, and where (x, y)."""
    around = np.asarray(Image.fromarray(light).filter(ImageFilter.MedianFilter(15)), np.float32)
    dark = (light < .4 * around) & (around > 40)
    found, left = [], set(zip(*np.nonzero(dark)))
    while left:
        piece, todo = [], [left.pop()]
        while todo:
            y, x = todo.pop()
            piece.append((y, x))
            for n in ((y + a, x + b) for a in (-1, 0, 1) for b in (-1, 0, 1)):
                if n in left:
                    left.remove(n), todo.append(n)
        if 2 <= len(piece) <= 60:
            found.append(tuple(int(v) for v in np.mean(piece, 0)[::-1]))
    return found


def halves(picture, box):
    a = np.asarray(picture.convert("L"))
    w, (x0, y0, x1, y1) = a.shape[1] // 2, box
    more = w // 50
    return specks(a[y0:y1, x0:x1]), specks(a[y0:y1, w + max(0, x0 - more):min(2 * w, w + x1 + more)])


def main(box, files):
    n = [0, 0], [0, 0]
    for f in files:
        got = halves(Image.open(f), box)
        for i in (0, 1):
            n[i][0] += bool(got[i])
            n[i][1] += len(got[i])
        print(f"{f}: left half {got[0]}, right half {got[1]}")
    for name, (some, all_) in zip(("left", "right"), n):
        print(f"{name} half: specks in {some} of {len(files)} pictures, {all_} in all")
    return n


if __name__ == "__main__":
    if sys.argv[1:] == ["selftest"]:
        a = np.full((200, 800, 3), 170, np.uint8)
        a[60:120, 100:104] = a[60:120, 490:494] = 20  # a crease: too large
        a[90:93, 150:153] = a[40:43, 200:202] = 5
        got = halves(Image.fromarray(a), (50, 20, 300, 180))
        ok = sorted(got[0]) == [(101, 71), (150, 21)] and got[1] == []
        print("PASSED" if ok else f"FAILED {got}")
        sys.exit(not ok)
    main([int(v) for v in sys.argv[1:5]], sys.argv[5:])
