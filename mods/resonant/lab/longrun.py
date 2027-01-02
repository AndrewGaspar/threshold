#!/usr/bin/env python3
"""Runs on rayblaster, in ~/.cache/aberrant-long, beside the guard (lab/guard), so that a lost connection doesn't matter. lab/longrun starts it.
  longrun.py launch INSTANCE [plain] [CAP]  the game (plain: without the mod) with the folder `run`; its last line says "launched: 0" if it went well. CAP: it may not
                                    present much faster than that in the first menu
  longrun.py monitor INSTANCE       every 3 s: pairs, stops, memory, temperature, with the part's name (samples.jsonl). At the first
                                    fault it turns 3D and rays off and leaves BAD; without a guard it takes the instance down
  longrun.py flat INSTANCE          3D and rays off, and look that they are; else the instance goes down
  longrun.py act INSTANCE PART[:SECONDS] ...   one part after the other; it presses nothing that opens a menu
  longrun.py report DIR             the table and what isn't covered (on any machine)
Parts: first (refused without the option, then a minute of path tracing), stand, walk, open (walk, in an open place), turn, fight (attacks, dodges, abilities), scene
(no input), stills (8 pictures, camera still), switch (path tracing and DLSS sizes changed with 3D on), options (the mod's, with 3D on),
heavy (frame rates at three DLSS modes under the GPU lock), costs (the same for the HUD at its depths and for stage f).
Ends: STOP here, BAD here, or ABORT in the guard's folder."""
import glob, json, os, random, statistics, subprocess, sys, time

HERE = os.path.expanduser("~/.cache/aberrant-long")
GUARD = os.path.expanduser("~/.cache/aberrant-guard")
MOST = 29000  # MiB of graphics memory, desktop included
SIZE = {"U": "1280x720", "P": "1920x1080", "Q": "2560x1440"}
QUICK = float(os.environ.get("QUICK", 1))  # the rehearsal's: seconds are that much shorter


def nap(s):
    time.sleep(s * QUICK)


def lab(*a, t=30):
    try:
        r = subprocess.run(["quiver", "lab", *a], capture_output=True, text=True, timeout=t, stdin=subprocess.DEVNULL)
        return r.stdout if r.returncode == 0 else None
    except Exception:
        return None


def ini():
    return os.path.expanduser(f"~/Games/quiver-lab/instances/{inst}/install/aberrant.ini")


def conf(key):
    try:
        with open(ini()) as f:
            return next((l.split("=", 1)[1].strip() for l in f if l.split("=")[0].strip() == key), "")
    except OSError:
        return ""


def put(**kv):
    """Options as Quiver would write them; true when the mod has read them."""
    kv = {k: str(v) for k, v in kv.items() if conf(k) != str(v)}
    if not kv:
        return True
    lab("set", inst, *(f"install:aberrant.ini:[{'debug' if k in ('renderer', 'ui_dump', 'max_fps', 'culling', 'hiss_mask') else 'stereo'}]{k}={v}" for k, v in kv.items()), "--wait")
    ok = all(conf(k) == v for k, v in kv.items())
    say(f"set {kv}{'' if ok else ': NOT WRITTEN'}")
    nap(1)
    return ok


def state():
    try:
        d = json.loads(lab("call", inst, "stereo") or "")
        return d.get("result", d)
    except ValueError:
        return None


def say(s):
    print(time.strftime("%T"), s, flush=True)


def part():
    try:
        return open("PART").read().strip()
    except OSError:
        return "?"


def ended():
    return next((n for n in ("STOP", "BAD", GUARD + "/ABORT") if os.path.exists(n)), None)


def guarded():
    try:
        return b"guard" in open(f"/proc/{int(open(GUARD + '/pid').read())}/cmdline", "rb").read()
    except (OSError, ValueError):
        return False


def fault(why):
    say("BAD: " + why)
    with open("BAD", "a") as f:
        f.write(f"{time.strftime('%F %T')} in {part()}: {why}\n")
    with open("bad-state.json", "w") as f:
        json.dump(state(), f)
    flat_or_down()


def flat_or_down():
    if flat():
        return say("3D and rays are off")
    say("3D doesn't go off: down")
    for verb in ("kill", "down"):
        lab(verb, inst, t=90)


def flat():
    """3D and rays off; true only once it is so: in the file, and no more pairs."""
    for _ in range(3):
        for k, v in (("mode", "off"), ("ray_tracing", "0")):
            lab("set", inst, f"install:aberrant.ini:[stereo]{k}={v}", "--wait")
        nap(2)
        a = state()
        nap(1)
        b = state()
        if conf("mode") == "off" and conf("ray_tracing") == "0" and a and b and a["pair"]["pairs"] == b["pair"]["pairs"]:
            return True
    return False


def monitor():
    dumb = refused = 0
    spoke = False  # the mod has answered; before that the game is starting
    alone = None  # "alone" counts the harmless first step too, once per pair while all rays are off: only new ones are a fault
    while not os.path.exists("STOP") and not os.path.exists(GUARD + "/ABORT"):
        if not guarded():
            say("the guard is gone: down")
            for verb in ("kill", "down"):
                lab(verb, inst, t=90)
            return
        s = state()
        try:
            card = subprocess.run(["nvidia-smi", "--query-gpu=memory.used,temperature.gpu,power.draw", "--format=csv,noheader,nounits"],
                                  capture_output=True, text=True, timeout=10).stdout
            card = [float(x) for x in card.split(",")]
        except Exception:
            card = []
        spoke = spoke or s is not None
        dumb = dumb + 1 if spoke and s is None else 0
        if s:
            p = s["pair"]
            alone = p["rays"]["second_alone"] if alone is None else alone
            row = {"t": time.time(), "part": part(), "pairs": p["pairs"], "single": p["single"], "stopped": p["stopped"], "why": p["why"],
                   "restarts": p["restarts"], "late": s["late"], "late_ms": s["late_ms"], "half": p["half"].get("on"), "rays": p["rays"].get("allowed"),
                   "alone": p["rays"]["second_alone"], "done": p["rays"]["done"][2], "skipped": p["rays"]["skipped"][2], "count": p["rays"]["count"],
                   "near": p["closeup"]["near_m"], "scene": p["closeup"].get("cinematic"), "mm": p["closeup"].get("separation_mm"),
                   "hud": p.get("markers", {}).get("stopped", ""), "mode": conf("mode"), "ray_tracing": conf("ray_tracing"), "renderer": conf("renderer"), "card": card}
            with open("samples.jsonl", "a") as f:
                f.write(json.dumps(row) + "\n")
            on = row["mode"] == "sbs" and row["ray_tracing"] == "1"
            # With frame generation on from the start, 3D waits for the world: until then the upscaler isn't chosen.
            waits = row["part"] in ("menu", "load") and p["why"].startswith("frame generation is on")
            refused = refused + 1 if on and not waits and p["why"] not in ("", "-") else 0  # twice: a switch takes a moment
            why = ("3D stopped itself: " + p["why"] if p["stopped"] else "the right eye built a scene of its own" if row["alone"] > alone
                   else "no 3D: " + p["why"] if refused > 1 else f"graphics memory {card[0]:.0f} MiB" if card and card[0] >= MOST else "")
            if why and not os.path.exists("BAD"):
                fault(why)
        if dumb == 6 and not os.path.exists("BAD"):  # the guard sees a game that is gone or hangs
            fault("the mod doesn't answer")
        time.sleep(3 * QUICK)
    say(f"end: {ended()}")


def launch():
    plain = sys.argv[3:4] == ["plain"]  # without the mod nobody counts the pictures: vkd3d's limit is all there is
    out = lab("launch", inst, *(["--no-mod"] if plain else ["--mod", HERE + "/run"]), "--wait", "frame", "--timeout", "180", t=240)
    say(out or "")
    ok, cap = out is not None, 0 if plain else int((sys.argv[3:] or [0])[0])
    if ok and not plain:
        a, t = state(), time.time()
        time.sleep(3)
        b = state()
        rate = (b["presents"] - a["presents"]) / (time.time() - t) if a and b else None
        print("menu:", "the mod doesn't answer" if rate is None else f"{rate:.0f} pictures a second", f"(limit {cap or 'none'})", flush=True)
        ok = not cap or rate is not None and rate < 1.3 * cap
    print("launched:", 0 if ok else 1, flush=True)


# --- the parts -------------------------------------------------------------------------------------------------------
shots = 0


def shot(settle="0"):
    global shots
    lab("shot", inst, f"shots/{len(glob.glob('shots/*.png')):03}-{part()}.png", "--settle", settle)


def together(*cmds):
    ps = [subprocess.Popen(["quiver", "lab", *c], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL) for c in cmds]
    for p in ps:
        try:
            p.wait(30)
        except subprocess.TimeoutExpired:
            p.kill()


def key(k, hold):
    return ["key", inst, k, "--hold", str(int(hold * QUICK))]


def mouse(dx, dy=0, steps=40):
    return ["mouse", inst, str(dx), str(dy), "--steps", str(steps)]


def click(button):
    return ["click", inst, ".5", ".5", "--button", str(button)]


def loop(seconds, move, every=20):
    """MOVE again and again, a picture every so often, until the time is over or the run has ended."""
    end, last = time.time() + seconds * QUICK, 0
    while time.time() < end and not ended():
        move()
        if time.time() - last > every * QUICK:
            last = time.time()
            shot()


def walk():
    r = random.random()
    turn = random.choice((-1, 1)) * random.randint(150, 900)
    if r < .75:
        together(key("w", random.randint(1500, 3500)), mouse(turn, random.randint(-40, 40)))
    elif r < .9:
        together(key(random.choice("asd"), 900), mouse(turn))
    else:
        together(key("w", 1500), key("space", 150))


def turning():
    together(mouse(random.choice((-1, 1)) * random.randint(600, 2400), random.randint(-120, 120), random.choice((15, 40, 90))))
    nap(random.random())


def fight():
    r = random.random()
    if r < .45:
        for _ in range(3):
            together(click(1))
    elif r < .6:
        together(click(3))
    elif r < .75:
        together(key("shift", 120), key(random.choice("wasd"), 500))
    elif r < .9:
        together(key(random.choice("123"), 150))
    else:
        together(key("w", 1200), mouse(random.choice((-1, 1)) * random.randint(200, 1200)))


def debug_key():
    """The lab's switch for the game's settings isn't in the package's file; only this instance's copy gets it, after the launch."""
    text = open(ini()).read()
    if "\nrenderer = " not in text:
        with open(ini() + ".new", "w") as f:
            f.write(text.replace("\n[debug]\n", "\n[debug]\nrenderer = \n") if "\n[debug]\n" in text else text + "\n[debug]\nrenderer = \n")
        os.replace(ini() + ".new", ini())
        nap(2)


def unlimited(measure):
    """The limit on pictures a second goes only while something is timed. vkd3d's can't go: then nothing is timed."""
    try:
        with open("VKCAP") as f:  # written by the launch
            vkd3d = f.read().strip() not in ("", "0")
    except OSError:
        vkd3d = True
    if vkd3d:
        return say("FAILED: not timed, this launch is limited by vkd3d")
    cap = conf("max_fps")
    if cap:
        put(max_fps=0)
    try:
        measure()
    finally:
        if cap:
            put(max_fps=cap)


def pairs_go(what):
    a = state()
    nap(5)
    b = state()
    n = b["pair"]["pairs"] - a["pair"]["pairs"] if a and b else 0
    say(f"{what}: {n} pairs in 5 s")
    if n < 20 * QUICK and not ended():
        fault(what + ": no pairs")


def first():
    put(mode="off", ray_tracing=0, half_width=0)
    shot("1")
    put(mode="sbs")
    nap(4)
    why = (state() or {"pair": {"why": "?"}})["pair"]["why"]
    say("without the option: " + why)
    if "path tracing with Ray Reconstruction" not in why or "Ray tracing in both eyes" not in why:  # the game took the settings, too
        return fault("path tracing with Ray Reconstruction isn't on, or isn't refused as it should be")
    shot("1")
    put(mode="off", ray_tracing=1, half_width=1)
    put(mode="sbs")
    nap(4)
    pairs_go("path tracing in both eyes")
    loop(55, lambda: nap(2), 15)


def options():
    for kv in ({"half_width": 0}, {"half_width": 1}, {"mode": "off"}, {"mode": "sbs"}, {"ray_tracing": 0}, {"ray_tracing": 1},
               {"ui_markers": 0, "ui_reticle": 0}, {"ui_markers": 1, "ui_reticle": 1}, {"ui_hidden": "fade"}, {"ui_hidden": "front"}, {"feedback": 0}, {"feedback": 2}, {"stage": "f"}, {"stage": "e"}):
        if ended():
            return
        put(**kv)
        nap(4)
        shot()
    pairs_go("after the options")


def switch():
    debug_key()
    for what in ("pt0", "", "render1280x720", "render2560x1440", "", "pt0", ""):
        if ended():
            return
        put(renderer=what)
        nap(6)
        shot()
        together(mouse(500))
    pairs_go("after the game's settings")


def heavy():
    debug_key()
    put(renderer="render1920x1080")
    a = ["bench", inst, "--gpu", "--frames", "--power", "--rounds", "3", "--settle", "8", "--window", "15", "--samples", "0", "--out", "perf"]
    for n, s in SIZE.items():
        a += ["--variant", f"{n}=install:aberrant.ini:[debug]renderer=render{s}"]
    out = lab(*a, t=900)
    say("frame rates " + ("measured" if out is not None else "FAILED"))
    put(renderer="")


def costs():
    """What the HUD in both eyes costs, and stage f: the same place, under the GPU lock."""
    a = ["bench", inst, "--gpu", "--frames", "--rounds", "3", "--settle", "4", "--window", "15", "--samples", "0", "--out", "costs"]
    for n, m, e in (("e", 1, "e"), ("e-flat-hud", 0, "e"), ("f", 1, "f")):
        a += ["--variant", n + "=" + ";".join(f"install:aberrant.ini:[stereo]{k}={v}" for k, v in (("ui_markers", m), ("ui_reticle", m), ("stage", e)))]
    put(ui_markers=0, ui_reticle=0, stage="f")  # `bench` waits for the mod's reload line, and there's none if the first variant changes nothing
    time.sleep(1)
    out = lab(*a, t=600)
    say("costs " + ("measured" if out is not None else "FAILED"))
    put(ui_markers=1, ui_reticle=1, stage="e")


def stills():
    nap(10)  # the histories are calm
    for _ in range(8):
        shot()


def act(parts):
    for p in parts:
        name, _, secs = p.partition(":")
        if ended():
            break
        with open("PART", "w") as f:
            f.write(name)
        secs = float(secs or 60)
        say(f"part {name}")
        {"first": first, "options": options, "switch": switch, "heavy": lambda: unlimited(heavy), "costs": lambda: unlimited(costs), "stills": stills,
         "stand": lambda: loop(secs, lambda: nap(2)), "scene": lambda: loop(secs, lambda: nap(1), 10),
         "walk": lambda: loop(secs, walk), "open": lambda: loop(secs, walk), "turn": lambda: loop(secs, turning), "fight": lambda: loop(secs, fight, 10)}[name]()
        with open("PART", "w") as f:
            f.write("between")
    say(f"end: {ended() or 'done'}")


# --- the report ------------------------------------------------------------------------------------------------------
JUMPS = ("load", "options", "switch", "heavy", "costs", "first", "between", "menu")  # pictures may come late and histories restart there


def report(d):
    rows = [json.loads(l) for l in open(d + "/samples.jsonl")]
    bad, by, tracing = [], {}, 0
    for a, b in zip(rows, rows[1:]):
        dt, n = b["t"] - a["t"], b["pairs"] - a["pairs"]
        if dt <= 0 or n < 0 or dt > 120:
            continue
        q = by.setdefault(b["part"], {"s": 0, "rate": [], "single": 0, "restarts": 0, "late": 0, "mem": [], "deg": [], "near": []})
        q["s"] += dt
        q["single"] += b["single"] - a["single"]
        q["restarts"] += b["restarts"] - a["restarts"]
        q["late"] += b["late"] - a["late"]
        q["mem"] += b["card"][:1]
        q["deg"] += b["card"][1:2]
        if n:
            q["rate"].append(n / dt)
            q["near"].append(b["near"])
            if b["ray_tracing"] == "1" and not b["renderer"].startswith("pt0"):
                tracing += dt
        if b["part"] not in JUMPS and a["count"] and abs((b["done"] - a["done"]) - (b["count"] - a["count"])) > 1:
            bad.append(f"{b['part']}: {b['done'] - a['done']} scene builds, counted {b['count'] - a['count']}")
        if b["late"] > a["late"] and b["late_ms"] > 1000 and b["part"] not in JUMPS:
            bad.append(f"{b['part']}: a picture {b['late_ms']} ms late")
        if b["restarts"] > a["restarts"] and b["part"] in ("stand", "stills", "turn"):
            bad.append(f"{b['part']}: histories restarted")
    print(f"{'part':9} {'min':>5} {'pairs/s':>8} {'lowest 5%':>9} {'lowest':>7} {'single':>6} {'restarts':>8} {'late':>4} {'MiB':>6} {'deg':>4} {'near m':>6}")
    for n, q in by.items():
        r = sorted(q["rate"]) or [0]
        print(f"{n:9} {q['s'] / 60:5.1f} {statistics.median(r):8.1f} {r[len(r) // 20]:9.1f} {r[0]:7.1f} {q['single']:6} {q['restarts']:8} {q['late']:4} "
              f"{max(q['mem'] or [0]):6.0f} {max(q['deg'] or [0]):4.0f} {min(q['near'] or [0]):6.2f}")
    mem = [r["card"][0] for r in rows if r["card"] and r["mode"] == "sbs"]
    k = max(1, len(mem) // 10)
    print(f"path tracing in both eyes for {tracing / 60:.1f} minutes; graphics memory {statistics.median(mem[:k] or [0]):.0f} MiB at first, {statistics.median(mem[-k:] or [0]):.0f} at the end")
    for f in glob.glob(d + "/perf/**/bench.json", recursive=True) + glob.glob(d + "/costs/**/bench.json", recursive=True):
        for r in json.load(open(f))["results"]:
            ms, hi = (statistics.mean(r["samples"][k]) for k in ("frame_ms", "frame_ms.p99"))
            print(f"{'costs' if '/costs/' in f else 'heavy, DLSS'} {r['label']}: {1000 / ms:.1f} pairs a second, p99 {hi:.1f} ms")
    if os.path.exists(d + "/BAD"):
        bad.append(open(d + "/BAD").read().strip())
    if tracing < 20 * 60 * QUICK:
        bad.append("less than 20 minutes of path tracing in this launch")
    if any(r.get("hud") for r in rows):
        bad.append("markers went back to the screen: " + next(r["hud"] for r in rows if r.get("hud")))
    missing = [p for p in ("first", "walk", "turn", "fight", "scene", "load", "open", "options", "switch", "heavy") if p not in by]
    print("not covered: " + (", ".join(missing) or "nothing") + " (by the parts' names: the pictures say whether there was a fight, an open place, a scene)")
    print("BAD: " + "\n     ".join(bad) if bad else "ok by the numbers: look at the pictures too")
    sys.exit(bool(bad))


if __name__ == "__main__":
    if sys.argv[1] == "report":
        report(sys.argv[2])
    inst = sys.argv[2]
    os.environ["PATH"] = ":".join(os.path.expanduser(p) for p in ("~/.local/bin", "~/.cargo/bin")) + ":" + os.environ["PATH"]
    os.environ["QUIVER_SOURCE"], os.environ["QUIVER_LAB_OWNER"] = "agent:aberrant", "claude:aberrant"
    os.chdir(HERE)
    os.makedirs("shots", exist_ok=True)
    {"monitor": monitor, "launch": launch, "flat": flat_or_down, "act": lambda: act(sys.argv[3:])}[sys.argv[1]]()
