#!/usr/bin/env python3
"""What the frame listings of `lab/night inspect` say, in numbers only: listings.py FOLDER OUR_DLL FRAME_DIFF
FOLDER has two/, one/ and two2/, each a folder of `quiver lab frame`. The whole comparison goes to FOLDER/*.txt, which hold names and hashes of the
game's: they stay there. Here: how many shaders and copies ran how often with two fluids and with one, and how often ours ran."""
import collections, importlib.machinery, importlib.util, os, re, subprocess, sys

to, dll, tool = sys.argv[1:4]
load = importlib.machinery.SourceFileLoader("frame_diff", tool)
sys.dont_write_bytecode = True
fd = importlib.util.module_from_spec(importlib.util.spec_from_loader("frame_diff", load))
load.exec_module(fd)

arms = {n: fd.load(f"{to}/{n}") for n in ("two", "one", "two2") if os.path.isdir(f"{to}/{n}")}
for n, frames in arms.items():
    print(f"{n}: steps {[len(f.d['steps']) for f in frames]}" + ("" if all(f.d["complete"] for f in frames) else ", INCOMPLETE"))
if not {"two", "one"} <= set(arms):
    sys.exit("two and one are needed")
with open(dll, "rb") as f:
    ours = [h for _, h in fd.shaders(f.read())]
bad = []


def often(frames, what):
    n = {len(f.groups.get(what, [])) for f in frames}
    return n.pop() if len(n) == 1 else None


def table(a, b):
    """{(a, b): [what]}, of what has one number in all frames of each, and two different ones."""
    out = collections.defaultdict(list)
    for w in dict.fromkeys(w for f in arms[a] + arms[b] for w in f.groups):
        n = often(arms[a], w), often(arms[b], w)
        if None not in n and n[0] != n[1]:
            out[n].append(w)
    return out


for a, b in (("two", "one"), ("two2", "one"), ("two", "two2")):
    if {a, b} <= set(arms):
        with open(f"{to}/{a}-{b}.txt", "w") as f:
            f.write(fd.compare(arms[a], arms[b])[0] + "\n")
        t = table(a, b)
        print(f"{a} against {b}: {sum(map(len, t.values()))} differ")
        for n, whats in sorted(t.items(), reverse=True):
            kinds = collections.Counter(w.split()[0] + (" (ours)" if any(h in w for h in ours) else "") for w in whats)
            print(f"  {n[0]} : {n[1]}   " + ", ".join(f"{c} {k}" for k, c in kinds.items()))
t = table("two", "one")
half = [w for n, ws in t.items() if n[0] == 2 * n[1] for w in ws]
mine = {h: {n: often(fs, next((w for f in fs for w in f.groups if h in w), "")) for n, fs in arms.items()} for h in ours}
print(f"half as often with one fluid: {len(half)} shaders or copies, {sum(often(arms['one'], w) for w in half)} steps a frame saved")
print("ours, runs a frame: " + "; ".join(f"step {i + 1}: " + ", ".join(f"{n} {c}" for n, c in m.items()) for i, m in enumerate(mine.values())))
if not half:
    bad.append("nothing runs half as often with one fluid")
if not ours or any(m["two"] or m["one"] != 1 for m in mine.values()):
    bad.append("our steps don't run once with one fluid and never with two")
if "two2" in arms and len([w for ws in table("two2", "one").values() for w in ws if w in half]) < len(half):
    bad.append("with two fluids again it isn't as before")
print("NOT AS EXPECTED: " + "; ".join(bad) if bad else "as expected"); sys.exit(bool(bad))
