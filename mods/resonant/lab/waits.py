#!/usr/bin/env python3
"""Runs on rayblaster beside a game of ours: once a second what its threads and the card do, for the question what a slow picture waits for. Only reads.
  waits.py SECONDS FILE      a JSON line a second: the busiest threads (share of a core, the share of looks asleep or waiting), the card, pressure
  waits.py report FILE       the means, the threads in order"""
import collections, glob, json, subprocess, sys, time

CARD = ["utilization.gpu", "utilization.memory", "clocks.sm", "clocks.mem", "power.draw", "temperature.gpu", "memory.used", "clocks_event_reasons.active", "pcie.link.gen.current", "pcie.link.width.current"]


def game():
    best = None
    for d in glob.glob("/proc/[0-9]*"):
        try:
            if "CONTROLResonant" in open(d + "/comm").read() or b"CONTROLResonant.exe" in open(d + "/cmdline", "rb").read().split(b"\0")[0]:
                n = int(open(d + "/stat").read().rsplit(")", 1)[1].split()[21])
                best = max(best or (0, ""), (n, d))
        except (OSError, IndexError, ValueError):
            pass
    return best and best[1]


def threads(d):
    out = {}
    for t in glob.glob(d + "/task/*"):
        try:
            name, rest = open(t + "/stat").read().split("(", 1)[1].rsplit(")", 1)
            f = rest.split()
            out[t.rsplit("/", 1)[1]] = (name, int(f[11]) + int(f[12]), f[0], int(f[7]) + int(f[9]))
        except (OSError, IndexError):
            pass
    return out


def main(seconds, file):
    d = game()
    if not d:
        sys.exit("no game")
    a, ta = threads(d), time.time()
    with open(file, "a") as out:
        for _ in range(seconds):
            looks = collections.Counter()
            for _ in range(10):
                time.sleep(.08)
                for t, v in threads(d).items():
                    looks[t] += v[2] in "SD"
            b, tb = threads(d), time.time()
            top = sorted(((b[t][1] - a[t][1]) / (tb - ta), t) for t in b if t in a)[::-1][:12]
            q = subprocess.run(["nvidia-smi", "--query-gpu=" + ",".join(CARD), "--format=csv,noheader,nounits"], capture_output=True, text=True).stdout.strip().split(", ")
            press = {k: {l.split()[0]: int(l.rsplit("=", 1)[1]) for l in open("/proc/pressure/" + k)} for k in ("cpu", "memory", "io")}
            out.write(json.dumps({"t": tb, "threads": [[b[t][0], t, round(p, 1), looks[t] * 10] for p, t in top], "faults": sum(b[t][3] - a[t][3] for t in b if t in a),
                                  "card": dict(zip(CARD, q)), "pressure": press}) + "\n")
            out.flush()
            a, ta = b, tb


def report(file):
    rows = [json.loads(l) for l in open(file)]
    share, sleep = collections.defaultdict(list), collections.defaultdict(list)
    for r in rows:
        for n, t, p, s in r["threads"]:
            share[n, t].append(p), sleep[n, t].append(s)
    print(len(rows), "s")
    for k in sorted(share, key=lambda k: -sum(share[k]))[:10]:
        print(f"{k[0]:16} {k[1]:8} {sum(share[k]) / len(rows):5.1f} % of a core, asleep in {sum(sleep[k]) / len(sleep[k]):3.0f} % of the looks")
    for c in CARD:
        v = [r["card"].get(c, "") for r in rows]
        try:
            f = [float(x) for x in v]
            print(f"{c}: {sum(f) / len(f):.0f} ({min(f):.0f} to {max(f):.0f})")
        except ValueError:
            print(c, collections.Counter(v).most_common(4))
    a, b = rows[0], rows[-1]
    print({k: {w: f"{(b['pressure'][k][w] - a['pressure'][k][w]) / 1e6 / max(b['t'] - a['t'], 1) * 100:.1f} %" for w in b["pressure"][k]} for k in b["pressure"]}, "page reads", sum(r["faults"] for r in rows))


if sys.argv[1] == "report":
    report(sys.argv[2])
else:
    main(int(sys.argv[1]), sys.argv[2])
