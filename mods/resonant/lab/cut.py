"""A piece of aberrant.log with [debug] probe = 1: when the halves weren't alike, and what the probe saw at those pairs.
  cut.py LOG"""
import re, sys

lines = open(sys.argv[1], errors="replace").read().splitlines()
pic = re.compile(r"picture: pair (\d+): (alike|both black|LEFT BLACK|RIGHT BLACK|left darker|right darker) after (\d+) pictures, (\d+) ms of ([\w ]+?) \(")
spells, start = [], None
for l in lines:
    if m := pic.search(l):
        pair, now, n, ms, was = int(m[1]), m[2], int(m[3]), int(m[4]), m[5]
        if was != "alike":
            spells.append((start if start is not None else pair - n, pair, was, n, ms))
        start = pair
print(f"{len(spells)} times the halves weren't both lit alike:")
for a, b, was, n, ms in spells:
    print(f"  pairs {a} to {b}: {was}, {n} pictures, {ms} ms")
odd = [s for s in spells if s[2] not in ("both black",)]
for a, b, was, n, ms in odd[:6]:
    print(f"\nfrom 5 pairs before to the end of {was} at {a}:")
    near = [l for l in lines if (m := re.search(r"(?:probe: |picture: pair )(\d+):", l)) and a - 5 <= int(m[1]) <= b + 1]
    for l in near[:80]:
        print("  " + re.sub(r"^\[[^]]*\] ", "", l)[:220])
    if len(near) > 80:
        print(f"  ... {len(near) - 80} more in the log")
print("" if lines else "the log is empty")
