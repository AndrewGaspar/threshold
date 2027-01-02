#!/usr/bin/env python3
"""What else kept the processor busy during a measurement (runs on rayblaster, reads /proc only).
  others.py watch FILE GAME      once a second until FILE.stop is there: processor time of every process outside GAME's container, and
                                 which processor GAME's busiest thread is on
  others.py report FILE DIR...   per round of `quiver lab bench` in DIR/out (*.samples.jsonl: written when the window ends): who was busy.
                                 Fails if a round was touched: over the quietest round by 0.3 cores, or a process that isn't in it"""
import json, os, sys, time
from pathlib import Path

HZ = os.sysconf("SC_CLK_TCK")


def stat(path):
    s = open(path).read()
    a, b = s.index("("), s.rindex(")")
    f = s[b + 2:].split()
    return s[a + 1:b], int(f[11]) + int(f[12]), f[19], int(f[36])   # name, time used, start, processor


def cgroup(pid):
    try: return open(f"/proc/{pid}/cgroup").read()
    except OSError: return None


def procs():
    for p in os.listdir("/proc"):
        if p.isdigit():
            try: yield p, *stat(f"/proc/{p}/stat")
            except (OSError, ValueError): pass


def big():
    """The logical processors with the largest last-level cache; none if all have the same."""
    size = {}
    for c in Path(os.environ.get("CPUS", "/sys/devices/system/cpu")).glob("cpu[0-9]*"):
        try: size[int(c.name[3:])] = int((c / "cache/index3/size").read_text().rstrip("K\n"))
        except (OSError, ValueError): pass
    top = max(size.values(), default=0)
    return {c for c, s in size.items() if s == top} if len(set(size.values())) > 1 else set()


def watch(file, game):
    last, threads, ours, wide, busy0, t0 = {}, {}, None, big(), None, None
    with open(file, "a", buffering=1) as out:
        while not os.path.exists(file + ".stop"):
            now, seen, rows = time.time(), {}, []
            f = [int(x) for x in open("/proc/stat").readline().split()[1:9]]
            busy = sum(f) - f[3] - f[4]
            pid = None
            for p, name, used, start, _ in procs():
                seen[p, start] = used
                if name == game[:15] and (pid is None or used > seen[pid]): pid = (p, start)
                d = used - last.get((p, start), 0 if last else used)
                if d: rows.append([d, p, name])
            if pid and (ours is None or cgroup(pid[0]) != ours): ours = cgroup(pid[0])
            line = {}
            if t0:
                n = (now - t0) * HZ
                mine = lambda p: p == str(os.getpid()) or (ours and cgroup(p) == ours)
                other = [[round(d / n, 3), name] for d, p, name in rows if not mine(p)]
                gone = busy - busy0 - sum(r[0] for r in rows)   # used by processes that came and went, and by the kernel itself
                line = dict(t=now, s=now - t0, other=sorted(other, reverse=True)[:12], sum=round(sum(o[0] for o in other), 3), unseen=round(max(0, gone) / n, 3))
            if pid:
                now_t = {}
                for t in os.listdir(f"/proc/{pid[0]}/task") if os.path.isdir(f"/proc/{pid[0]}/task") else ():
                    try: _, used, _, cpu = stat(f"/proc/{pid[0]}/task/{t}/stat"); now_t[t] = (used, cpu)
                    except OSError: pass
                d = [(u - threads[t][0], c) for t, (u, c) in now_t.items() if t in threads]
                if line and d: line["cpu"] = max(d)[1]; line["big"] = max(d)[1] in wide if wide else None
                threads = now_t
            if line: print(json.dumps(line), file=out)
            last, busy0, t0 = seen, busy, now
            time.sleep(max(0, 1 - (time.time() - now)))


def report(file, dirs):
    lines = [json.loads(l) for l in open(file) if l.strip()]
    rounds = []
    for d in dirs:
        for f in Path(d, "out").glob("*.samples.jsonl"):
            t = [json.loads(l)["t_s"] for l in open(f) if l.strip()]
            end = f.stat().st_mtime; start = end - (t[-1] if t else 20)
            rows = [l for l in lines if l["t"] - l["s"] / 2 >= start - .5 and l["t"] - l["s"] / 2 <= end + .5]
            if not rows: print(f"{f.name}: nothing recorded"); return 1
            who = {}
            for l in rows:
                for c, n in l["other"]: who[n] = who.get(n, 0) + c * l["s"]
            span = sum(l["s"] for l in rows)
            big_ = [l["big"] for l in rows if l.get("big") is not None]
            rounds.append(dict(name=(Path(d).name + "/" if len(dirs) > 1 else "") + f.name.split(".")[0], start=start, end=end, who={n: c / span for n, c in who.items()},
                               sum=sum((l["sum"] + l["unseen"]) * l["s"] for l in rows) / span, big=100 * sum(big_) / len(big_) if big_ else None))
    if not rounds: print("no rounds"); return 1
    rounds.sort(key=lambda r: r["start"]); quiet = min(rounds, key=lambda r: r["sum"]); touched = 0
    for r in rounds:
        new = [n for n, c in r["who"].items() if c >= .1 and quiet["who"].get(n, 0) < .02]
        bad = r["sum"] > quiet["sum"] + .3 or new; touched += bool(bad)
        clock = lambda t: time.strftime("%H:%M:%S", time.localtime(t))
        print(f"{'TOUCHED' if bad else 'quiet  '} {r['name']:14} {clock(r['start'])}-{clock(r['end'])}  others {r['sum']:.2f} cores: "
              + ", ".join(f"{n} {c:.2f}" for n, c in sorted(r["who"].items(), key=lambda x: -x[1])[:5] if c >= .02)
              + ("" if r["big"] is None else f"; the game's busiest thread on the large cache {r['big']:.0f} %"))
    return bool(touched)


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "watch": watch(*sys.argv[2:])
    elif len(sys.argv) > 3 and sys.argv[1] == "report": sys.exit(report(sys.argv[2], sys.argv[3:]))
    else: sys.exit(__doc__)
