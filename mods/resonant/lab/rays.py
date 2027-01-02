"""On rayblaster: what ray tracing and path tracing cost ONE eye, 3D off, camera still (session rays starts it).
  rays.py INSTANCE ROUNDS      out in rays/: variants.json, state.txt (what the game says is on), shots, bench/, card.csv
  rays.py report DIR           the table, and what two eyes would cost by it (on any machine)
The mod changes the game's settings live ([debug]renderer, src/live.cpp), so one launch does it all."""
import csv, glob, json, os, statistics, subprocess, sys, threading, time

SIZES = {"Q": "2560x1440", "B": "2227x1253", "P": "1920x1080", "U": "1280x720"}
NONE = "reflections0,transparent0,diffuse0,direct0,direct_denoise0,debris0,pt0,pt_denoise0,rr0"
REFL = NONE.replace("reflections0", "reflections2")
ALL = "reflections2,transparent2,diffuse2,direct2,direct_denoise1,debris1,pt0,pt_denoise0,rr0"
PT = "reflections0,transparent3,diffuse0,direct2,direct_denoise1,debris1,pt3,pt_denoise2,rr1"  # the person's


def variants():
    v = {}
    add = lambda name, what, render, more="": v.__setitem__(name, f"{what},fg0,output3840x2160,render{render}{more}")
    for m in "QP":
        add(f"none-{m}", NONE, SIZES[m])
    for m, r in SIZES.items():
        add(f"refl-{m}", REFL, r)
        add(f"all-{m}", ALL, r)
        add(f"pt-{m}", PT, r)
    for q in (1, 2):
        add(f"pt{q}-P", PT.replace("pt3", f"pt{q}"), SIZES["P"])
    for m, n in (("P", 1), ("P", 2), ("P", 3), ("Q", 3)):  # generated frames per rendered one
        v[f"pt-{m}-fg{n + 1}x"] = v[f"pt-{m}"].replace("fg0", f"fg{n}")
    for m, r in (("Q", "1280x1440"), ("P", "960x1080"), ("U", "640x720")):  # one half of the display, not squeezed from a whole
        v[f"pt-{m}-half"] = v[f"pt-{m}"].replace("3840x2160", "1920x2160").replace(SIZES[m], r)
    return v


# What matters most first: each group is prepared and measured before the next one starts.
def groups(v):
    first = [n for n in v if n.startswith("pt-") and "fg" not in n] + ["none-P"]
    second = [n for n in v if "fg" in n]
    return [first, second, [n for n in v if n not in first + second]]


def lab(*a, t=60):
    r = subprocess.run(["quiver", "lab", *a], capture_output=True, text=True, timeout=t)
    return r.stdout if r.returncode == 0 else ""


def measure(inst, rounds):
    os.environ["PATH"] = ":".join(os.path.expanduser(p) for p in ("~/.local/bin", "~/.cargo/bin")) + ":" + os.environ["PATH"]
    os.environ["QUIVER_SOURCE"], os.environ["QUIVER_LAB_OWNER"] = "agent:aberrant", "claude:aberrant"
    os.makedirs("rays/shots", exist_ok=True)
    ini = os.path.expanduser(f"~/Games/quiver-lab/instances/{inst}/install/aberrant.ini")
    V, done = variants(), threading.Event()
    json.dump(V, open("rays/variants.json", "w"), indent=1)
    names = {what: n for n, what in V.items()}
    gone = lambda: os.path.exists("ABORT")

    def card():
        with open("rays/card.csv", "w") as f:
            while not done.is_set():
                try:
                    now = next((l.split("=", 1)[1].strip() for l in open(ini) if l.startswith("renderer")), "")
                    q = subprocess.run(["nvidia-smi", "--query-gpu=memory.used,power.draw,clocks.gr,temperature.gpu,utilization.gpu",
                                        "--format=csv,noheader,nounits"], capture_output=True, text=True, timeout=10).stdout.strip()
                    f.write(f"{time.time():.1f},{names.get(now, '')},{q.replace(' ', '')},{os.getloadavg()[0]:.2f}\n")
                    f.flush()
                except Exception as e:
                    print("card:", e, flush=True)
                time.sleep(1)

    threading.Thread(target=card, daemon=True).start()
    codes = [group(inst, rounds, {n: V[n] for n in names_}, k, gone) for k, names_ in enumerate(groups(V))]
    done.set()
    lab("set", inst, "install:aberrant.ini:[debug]renderer=", "--wait")
    print("end: " + ("measured" if not any(codes) else f"bench said {codes}"), flush=True)


def group(inst, rounds, V, k, gone):
    good = {}
    with open("rays/state.txt", "a") as f:  # once through all of them: shaders get compiled, and each is what it says
        for n, what in V.items():
            if gone():
                sys.exit("end: stopped")
            lab("set", inst, f"install:aberrant.ini:[debug]renderer={what}", "--wait")
            time.sleep(float(os.environ.get("RAYS_WAIT", 6)))
            s = json.loads(lab("call", inst, "renderer") or "{}")
            s = s.get("result", s)
            lab("shot", inst, f"rays/shots/{n}.png", "--settle", "0")
            state = s.get("state", "")
            size = what.rsplit("render", 1)[1]
            fg = what.split(",fg")[1][0]
            want = [f"path tracing {int(',pt0' not in what)},", f"ray reconstruction {int('rr1' in what)},", f"frame generation {fg},",
                    f"render {size},", f"ray tracing {int(not n.startswith('none'))},"]
            odd = [w for w in want if w not in state]
            good[n] = not any(w.startswith(("path", "render")) for w in odd)  # the rest is noted and measured all the same
            f.write(f"{'BAD' if not good[n] else 'odd' if odd else 'ok '} {n}: {state} | {s.get('settings', '')}\n")
            f.flush()
            print(n, "ok" if not odd else "NOT AS ASKED: " + " ".join(odd), flush=True)
    a = ["bench", inst, "--gpu", "--frames", "--power", "--rounds", str(rounds), "--settle", "5", "--window", "8", "--samples", "0", "--out", f"rays/bench{k}"]
    for n, what in V.items():
        if good[n]:
            a += ["--variant", f"{n}=install:aberrant.ini:[debug]renderer={what}"]
    r = subprocess.run(["quiver", "lab", *a], capture_output=True, text=True)
    print(r.stdout[-6000:], r.stderr[-2000:], sep="\n", flush=True)
    return r.returncode


def report(d):
    res = {r["label"]: r["samples"] for f in sorted(glob.glob(d + "/**/bench.json", recursive=True)) for r in json.load(open(f))["results"]}
    mem = {}
    for row in csv.reader(open(d + "/card.csv")):
        if row[1]:
            mem.setdefault(row[1], []).append(float(row[2]))
    ms = {n: statistics.mean(s["frame_ms"]) for n, s in res.items()}
    print(f"{'':14} {'fps':>7} {'ms':>7} {'p99':>7} {'+-%':>5} {'GB':>5}")
    for n, s in res.items():
        cv = 100 * statistics.stdev(s["frame_ms"]) / ms[n] if len(s["frame_ms"]) > 1 else 0
        print(f"{n:14} {1000 / ms[n]:7.1f} {ms[n]:7.2f} {statistics.mean(s['frame_ms.p99']):7.2f} {cv:5.1f} {max(mem.get(n, [0])) / 1024:5.1f}")
    # time = fixed + per pixel, over the render sizes: the fixed part is what a smaller render size can't save.
    px = {m: (lambda w, h: w * h / 1e6)(*map(int, s.split("x"))) for m, s in SIZES.items()}
    for kind in ("refl", "all", "pt"):
        p = [(px[m], ms[f"{kind}-{m}"]) for m in SIZES if f"{kind}-{m}" in ms]
        if len(p) > 2:
            b, a = statistics.linear_regression(*zip(*p))
            print(f"{kind}: {a:.2f} ms + {b:.2f} ms per million pixels, off by {max(abs(a + b * x - y) for x, y in p):.2f} ms at most")
    print("two eyes, at 1.98 times one eye (3D without ray tracing, measured) and at 1.85 (if the shared scene build saves that much):")
    for n in ms:
        if n.startswith("pt") and "fg" not in n:
            print(f"{n:14} {1000 / ms[n] / 1.98:6.1f} to {1000 / ms[n] / 1.85:.1f} pairs per second")
    base = "pt-P"
    for n in ms:
        if n.startswith(base + "-fg") and base in ms:
            k = int(n[-2])
            print(f"{n}: {1000 / ms[n]:.1f} presented; one rendered frame takes {ms[n] * k:.2f} ms, {ms[n] * k - ms[base]:.2f} more than without")


if __name__ == "__main__":
    report(sys.argv[2]) if sys.argv[1] == "report" else measure(sys.argv[1], int(sys.argv[2]))
