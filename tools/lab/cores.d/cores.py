#!/usr/bin/env python3
"""What the CPUs with the large L3 bring a running game of ours (7950X3D). Runs on rayblaster, from the folder of a run. The method is that of
lab/perf cache on wip/overlap (Alan Wake 2): the affinity of our instance's game is changed live, in turn, each time `quiver lab bench` for
2D and 3D under the GPU lock, 6 s of settling and 20 s measured; others.py (from there, unchanged) says which windows other work touched.
  cores.py run CONF.json      writes DIR (CONF's folder): SPOT-ARM-ROUND/, threads.jsonl, others, masks; everything put back at the end
  cores.py report DIR         the table: frames, the busiest threads and where they ran, processor or card
  cores.py cold DIR INSTANCE GAME    a start with nothing in the shader caches: processor time, threads, updates, until DIR/stop
Arms: all (as the game was), big (every thread on the CPUs with the largest L3), some (all, and only the busiest threads on them)."""
import glob, json, os, re, signal, statistics as st, subprocess, sys, threading, time
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import others

SYS = os.environ.get("CPUS", "/sys/devices/system/cpu")
SECONDS = json.loads(os.environ.get("SECONDS_", "[6, 20, 3]"))  # settle, window, looking for the busiest threads; shorter in the rehearsal
HOME = os.path.expanduser("~")


def big():
    """The CPUs with the largest L3, by its size in sysfs. Empty if they all have the same."""
    size = {}
    for c in glob.glob(SYS + "/cpu[0-9]*"):
        try: size[int(c.rsplit("cpu", 1)[1])] = int(open(c + "/cache/index3/size").read().strip().rstrip("K"))
        except (OSError, ValueError): pass
    return {c for c, s in size.items() if s == max(size.values())} if len(set(size.values())) > 1 else set()


def show(cpus):
    out, cpus = [], sorted(cpus)
    for c in cpus:
        if out and c == out[-1][1] + 1: out[-1][1] = c
        else: out.append([c, c])
    return ",".join(f"{a}-{b}" if a != b else str(a) for a, b in out)


def threads(pid):
    """{thread: (name, processor time used in ticks, where it ran last)}"""
    r = {}
    for t in os.listdir(f"/proc/{pid}/task"):
        try: name, used, _, cpu = others.stat(f"/proc/{pid}/task/{t}/stat")
        except (OSError, ValueError): continue
        r[int(t)] = (name, used, cpu)
    return r


def busiest(pid, seconds, cpu=False):
    a, t0 = threads(pid), time.time(); time.sleep(seconds); b = threads(pid); d = (time.time() - t0) * others.HZ
    return sorted(((b[t][1] - a[t][1]) / d, t, b[t][0]) for t in b if t in a)[::-1]


def game_pid(instance, game, events=0):
    """Of our instance only: what its supervisor said, and it must still be that program."""
    with open(f"{HOME}/Games/quiver-lab/instances/{instance}/events.jsonl") as f:
        f.seek(events); got = re.findall(r"process up \(pid (\d+)", f.read())
    if not got: return None
    try: return int(got[-1]) if others.stat(f"/proc/{got[-1]}/stat")[0] == game[:15] else None
    except OSError: return None


def lab(*a, **k): return subprocess.run(["quiver", "lab", *a], capture_output=True, text=True, stdin=subprocess.DEVNULL, **k)


def say(*a): print(time.strftime("%T"), *a, flush=True)


class Masks:
    """The game's own affinity, thread by thread, and back to it whatever happens."""
    def __init__(self, pid):
        self.pid = pid
        self.own = self.now()
        each = [frozenset(m) for m in self.own.values()]
        self.all = max(set(each), key=each.count)

    def now(self):
        r = {}
        for t in os.listdir(f"/proc/{self.pid}/task"):
            try: r[int(t)] = os.sched_getaffinity(int(t))
            except OSError: pass
        return r

    def put(self, want):  # want: a function of the thread. Twice: threads born meanwhile have their maker's
        for _ in range(2):
            for t in self.now():
                try: os.sched_setaffinity(t, want(t))
                except OSError: pass

    def back(self): self.put(lambda t: self.own.get(t, self.all))
    def said(self):
        n = [show(m) for m in self.now().values()]
        return "; ".join(f"{n.count(m)} on {m}" for m in sorted(set(n)))


def watch(pid, dir, stop, poll):
    """Once a second: the busiest threads and the CPU each ran on last; the card's load; every other second the mod's count of updates."""
    gpu = [None]

    def card():
        p = subprocess.Popen(["nvidia-smi", "--query-gpu=utilization.gpu,clocks.sm,power.draw", "--format=csv,noheader,nounits", "-l", "1"], stdout=subprocess.PIPE, text=True)
        stop.append(p.kill)
        for l in p.stdout: gpu[0] = l.strip()

    def updates():
        with open(dir / "updates.jsonl", "a", buffering=1) as f:
            while not stop[0]:
                r = lab(*poll["call"], timeout=20)
                try:
                    v = json.loads(r.stdout)
                    for k in poll["key"]: v = v[k]
                    print(json.dumps([time.time(), v]), file=f)
                except (ValueError, KeyError, TypeError): pass
                time.sleep(SECONDS[1] / 10)
    for f in [card] + ([updates] if poll else []): threading.Thread(target=f, daemon=True).start()

    def loop():
        last, t0 = threads(pid), time.time()
        with open(dir / "threads.jsonl", "a", buffering=1) as f:
            while not stop[0]:
                time.sleep(1)
                try: now = threads(pid)
                except OSError: return
                t = time.time(); d = (t - t0) * others.HZ
                rows = sorted(([round((u - last[i][1]) / d, 3), i, n, c] for i, (n, u, c) in now.items() if i in last), reverse=True)
                print(json.dumps(dict(t=t, s=t - t0, all=round(sum(r[0] for r in rows), 2), top=rows[:8], gpu=gpu[0])), file=f)
                last, t0 = now, t
    threading.Thread(target=loop, daemon=True).start()


def run(conf):
    dir = Path(conf).resolve().parent; c = json.load(open(conf)); wide = big()
    pid = game_pid(c["instance"], c["game"])
    if not pid or not wide: say("no game of ours, or no CPUs with a larger L3"); return 1
    m = Masks(pid)
    if not wide < set(m.all): say(f"the game isn't on all CPUs: {show(m.all)}"); return 1
    say(f"game {pid}: all = {show(m.all)}, {len({frozenset(x) for x in m.own.values()})} different masks; large L3 = {show(wide)}")
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(1)); signal.signal(signal.SIGHUP, signal.SIG_IGN)
    w = subprocess.Popen([sys.executable, "-I", others.__file__, "watch", str(dir / "others"), c["game"]], stderr=open(dir / "watch.err", "w"))
    stop = [False]
    watch(pid, dir, stop, c.get("poll"))
    try:
        for spot in c["spots"]:
            if lab("set", c["instance"], *spot["before"]).returncode: say(f"{spot['name']}: the settings weren't taken"); return 1
            say(f"== {spot['name']}"); time.sleep(spot.get("wait", 8))
            arms = spot["arms"]
            for k in range(1, c.get("rounds", 3) + c.get("extra", 2) + 1):
                if k > c.get("rounds", 3):
                    short = missing(dir, spot["name"], arms, c.get("rounds", 3))
                    if not short: break
                    say("one more round, touched so far: " + ", ".join(short))
                for i in range(len(arms)):  # each arm comes first, second, last in turn
                    arm = arms[(i + k - 1) % len(arms)]
                    # As in Alan Wake 2: not already what the first variant asks for, or the bench waits for a change that doesn't come.
                    lab("set", c["instance"], *spot["before"]); time.sleep(2 if SECONDS[0] > 2 else 0)
                    m.back()
                    if arm == "big": m.put(lambda t: wide)
                    if arm == "some":
                        top = [x for x in busiest(pid, SECONDS[2]) if x[0] >= .5][:4] or busiest(pid, SECONDS[2])[:1]
                        for _, t, _ in top: os.sched_setaffinity(t, wide)
                        say("the busiest: " + ", ".join(f"{n} ({t}) {100 * u:.0f} %" for u, t, n in top))
                    d = dir / f"{spot['name']}-{arm}-{k}"; d.mkdir(); said = m.said()
                    say(f"{d.name}: {said}")
                    a = [x for v, s in spot["variants"].items() for x in ("--variant", f"{v}=" + ";".join(s))]
                    r = lab("bench", c["instance"], "--gpu", "--frames", "--power", "--rounds", "1", "--settle", str(SECONDS[0]), "--window", str(SECONDS[1]), "--samples", "0", "--out", str(d / "out"), *a)
                    (d / "log").write_text(r.stdout + r.stderr)
                    if game_pid(c["instance"], c["game"]) != pid: say("the game is gone"); return 1
                    if r.returncode: say("the bench failed: " + r.stderr[-300:]); return 1
                    now = {frozenset(x) for x in m.now().values()}
                    if arm == "big" and now != {frozenset(wide)}: say(f"  the game changed its affinity itself: {m.said()}")
        return 0
    finally:
        try: m.back(); say("put back: " + m.said())
        except OSError: say("nothing to put back: the game is gone")
        if c.get("after"): lab("set", c["instance"], *c["after"])
        stop[0] = True; (dir / "others.stop").touch()
        for f in stop[1:]: f()
        w.wait(20)


def windows(dir):
    """{(spot, arm, round, variant): was it quiet}, by others.py's own report."""
    d = sorted(str(x.parent) for x in Path(dir).glob("*-*-*/out"))
    if not d: return {}, ""
    # Each kind of picture against its own quietest round: at another spot the machine around may be busier. One folder alone has no name in the report.
    got, text = {}, ""
    for spot in sorted({Path(x).name.rsplit("-", 2)[0] for x in d}):
        mine = [x for x in d if Path(x).name.rsplit("-", 2)[0] == spot]
        r = subprocess.run([sys.executable, "-I", others.__file__, "report", str(Path(dir) / "others"), *mine], capture_output=True, text=True).stdout
        text += r
        for q, name, v in re.findall(r"^(TOUCHED|quiet  ) (?:(\S+)/)?(\w+)-r1", r, re.M):
            a = (name or Path(mine[0]).name).rsplit("-", 2); got[a[0], a[1], int(a[2]), v] = q != "TOUCHED"
    return got, text


def missing(dir, spot, arms, want):
    got, _ = windows(dir); vs = {k[3] for k in got if k[0] == spot}
    return [f"{a} {v}: {n} clean" for a in arms for v in sorted(vs) if (n := sum(q for (s, b, _, w), q in got.items() if (s, b, w) == (spot, a, v))) < want]


def lines(f): return [json.loads(l) for l in open(f) if l.strip()] if os.path.exists(f) else []


def report(dir):
    dir, wide = Path(dir), big(); quiet, text = windows(dir); print(text, end="")
    if not quiet: print("no windows"); return 1
    th, up, got, bad = lines(dir / "threads.jsonl"), lines(dir / "updates.jsonl"), {}, 0
    for (spot, arm, k, v), clean in quiet.items():
        if not clean: continue
        o = dir / f"{spot}-{arm}-{k}" / "out"
        s = next(r["samples"] for r in json.load(open(o / "bench.json"))["results"] if r["label"] == v)
        f = o / f"{v}-r1.samples.jsonl"; t = lines(f); end = f.stat().st_mtime; start = end - t[-1]["t_s"]
        rows = [r for r in th if start - .5 <= r["t"] - r["s"] / 2 <= end + .5]
        use = {}
        for r in rows:
            for u, i, n, c in r["top"]: x = use.setdefault((i, n), [0, 0]); x[0] += u * r["s"]; x[1] += u * r["s"] * (c in wide)
        span = sum(r["s"] for r in rows) or 1
        top = sorted(((u / span, n, i, 100 * b / u if u else 0) for (i, n), (u, b) in use.items()), reverse=True)[:3]
        gpu = [float(r["gpu"].split(",")[0]) for r in rows if r["gpu"]]
        p = [x for x in up if start <= x[0] <= end]
        g = got.setdefault((spot, arm, v), {})
        for key, x in (("fps", s["fps"][0]), ("low", s["fps.low1"][0]), ("ms", s["frame_ms"][0]), ("gpu", st.mean(gpu) if gpu else None), ("cores", sum(r["all"] * r["s"] for r in rows) / span),
                       ("up", (p[-1][1] - p[0][1]) / (p[-1][0] - p[0][0]) if len(p) > 1 else None), ("top", top)):
            if x is not None: g.setdefault(key, []).append(x)
    names = {"all": "all CPUs", "big": "large L3 only", "some": "busiest on it"}
    for spot in dict.fromkeys(k[0] for k in got):
        print(f"\n{spot}\n{'':21}{'fps':>7}{'slowest 1%':>12}{'ms':>7}{'updates':>9}{'card %':>8}{'cores':>7}  each round")
        for v in sorted({k[2] for k in got if k[0] == spot}):
            for a in names:
                g = got.get((spot, a, v))
                if not g: continue
                md = lambda k: st.median(g[k]) if g.get(k) else float("nan")
                print(f"{v} {names[a]:18}{md('fps'):7.1f}{md('low'):12.1f}{md('ms'):7.2f}{md('up'):9.1f}{md('gpu'):8.0f}{md('cores'):7.1f}  " + ", ".join(f"{x:.1f}" for x in g["fps"]))
                print(f"{'':6}busiest: " + "; ".join(f"{n} ({i}) {100 * u:.0f} %, {b:.0f} % of it on the large L3" for u, n, i, b in g["top"][len(g["top"]) // 2]))
                if len(g["fps"]) < 3: bad = 1; print(f"{'':6}ONLY {len(g['fps'])} clean rounds")
            base = got.get((spot, "all", v))
            if not base: continue
            u, card = max(t[0][0] for t in base["top"] if t), st.median(base["gpu"]) if base.get("gpu") else float("nan")
            print(f"   {v} is limited by " + ("one thread" if u > .85 and card < 90 else "the card" if card >= 95 else "neither for certain") + f" (busiest thread {100 * u:.0f} %, card {card:.0f} %)")
            for a in ("big", "some"):
                if (g := got.get((spot, a, v))):
                    for key, what in (("up", "updates") if base.get("up") and g.get("up") else ("fps", "fps"),):
                        x, y = base[key], g[key]
                        print(f"   {v} {names[a]}: {100 * (st.median(y) / st.median(x) - 1):+.1f} % {what}, {100 * (st.median(g['low']) / st.median(base['low']) - 1):+.1f} % slowest 1 %" +
                              ("" if min(y) > max(x) or max(y) < min(x) else "; rounds overlap: no difference shown"))
    return bad


def cold(dir, instance, game):
    dir = Path(dir); dir.mkdir(parents=True, exist_ok=True)
    at = os.path.getsize(f"{HOME}/Games/quiver-lab/instances/{instance}/events.jsonl"); pid = None; t0 = time.time()
    while not pid:
        if time.time() - t0 > 600 or (dir / "stop").exists(): say("the game never came"); return 1
        time.sleep(.1); pid = game_pid(instance, game, at)
    say(f"game {pid}")
    with open(dir / "cold.jsonl", "a", buffering=1) as f:
        while not (dir / "stop").exists():
            try: s = others.stat(f"/proc/{pid}/stat"); n = len(os.listdir(f"/proc/{pid}/task")); on = len(os.sched_getaffinity(pid))
            except OSError: say("the game has ended"); break
            row = dict(t=time.time(), cpu=s[1] / others.HZ, start=int(s[2]) / others.HZ, threads=n, on=on)
            try: v = json.loads(lab("call", instance, "stereo", timeout=10).stdout); row.update(presents=v["presents"], late=v["late"], late_ms=v["late_ms"], pairs=v["pair"]["pairs"])
            except (ValueError, KeyError, subprocess.TimeoutExpired): pass
            print(json.dumps(row), file=f); time.sleep(.25)
    return 0


def cold_report(dir):
    r, m = lines(Path(dir) / "cold.jsonl"), json.load(open(Path(dir) / "marks.json"))
    boot = next(float(l.split()[1]) for l in open("/proc/stat") if l.startswith("btime"))
    start = boot + r[0]["start"]; at = lambda t: max((x for x in r if x["t"] <= t), key=lambda x: x["t"], default=r[0])
    peak = max((b["cpu"] - a["cpu"]) / (b["t"] - a["t"]) for a, b in zip(r, r[4:]))
    first = next((x["t"] for x in r if x.get("presents")), None)
    print(f"{r[0]['on']} CPUs, {max(x['threads'] for x in r)} threads at most, at most {peak:.1f} cores busy over a second")
    if first: print(f"first picture {first - start:.1f} s after the start, {at(first)['cpu']:.0f} s of processor time until then")
    before = at(m["continue"]).get("pairs", 0); world = next((x for x in r if x["t"] > m["continue"] and x.get("pairs", 0) > before + 5), None)
    if not world: print("the world never came"); return 1
    end = at(world["t"] + 40); k = at(m["continue"])
    print(f"Continue to the world: {world['t'] - m['continue']:.1f} s, {world['cpu'] - k['cpu']:.0f} s of processor time")
    late = [(x["t"] - world["t"], (y["presents"] - x["presents"]) / (y["t"] - x["t"])) for x, y in zip(r, r[4:]) if x["t"] >= world["t"] and "presents" in x and "presents" in y]
    print(f"first {end['t'] - world['t']:.0f} s there: {end['cpu'] - world['cpu']:.0f} s of processor time, {end['late'] - world['late']} late updates; slowest second {min(v for _, v in late):.0f} updates, seconds below 50: {sum(v < 50 for _, v in late[::4])}")
    return 0


if __name__ == "__main__":
    a = sys.argv[1:]
    if a[:1] == ["run"] and len(a) == 2:
        rc = 1
        try: rc = run(a[1])
        finally: Path(a[1]).resolve().with_name("done").write_text(f"exit {rc}\n")
        sys.exit(rc)
    if a[:1] == ["report"] and len(a) == 2: sys.exit(report(a[1]))
    if a[:1] == ["cold"] and len(a) == 4: sys.exit(cold(*a[1:]))
    if a[:1] == ["cold-report"] and len(a) == 2: sys.exit(cold_report(a[1]))
    sys.exit(__doc__)
