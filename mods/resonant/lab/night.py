#!/usr/bin/env python3
"""Runs on rayblaster, in ~/.cache/aberrant-long, beside lab/longrun.py: the comparisons of one evening, each a list of settings and pictures of the
same place. lab/night starts it. The guard and longrun.py's monitor watch it like the long run's parts: at a fault 3D and rays go off and it stops.
  night.py ini FILE SECTION.KEY=VALUE ...   puts values into a settings file; what isn't there is added
  night.py act INSTANCE PART [ARG ...]      one part; it presses nothing but walking and looking, in `forms` the one key it is given, in `fight` attacks and dodges
  night.py times                            how long the parts take, counted from the same lists (on any machine)
"""
import json, os, subprocess, sys, threading, time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import longrun as lr

NO_RAYS = "reflections0,transparent0,diffuse0,direct0,direct_denoise0,debris0,pt0,pt_denoise0,rr0"


def ini(path, pairs):
    text = open(path).read().split("\n")
    for kv in pairs:
        name, _, value = kv.partition("=")
        section, _, key = name.partition(".")
        heads = [i for i, l in enumerate(text) if l.strip().startswith("[")]
        at = next((i for i in heads if text[i].strip() == f"[{section}]"), None)
        if at is None:
            text += [f"[{section}]"]
            at = len(text) - 1
        end = next((i for i in heads if i > at), len(text))
        line = next((i for i in range(at + 1, end) if text[i].partition("=")[0].strip() == key and "=" in text[i]), None)
        if line is None:
            text.insert(at + 1, f"{key} = {value}")
        else:
            text[line] = f"{key} = {value}"
    with open(path, "w") as f:
        f.write("\n".join(text).rstrip("\n") + "\n")


home = {}  # each value touched, as the launch had it


def arm(name, kv, settle=6, pictures=2, then=None):
    """These settings on top of the launch's own; the game's renderer changes only while 3D is off."""
    if lr.ended():
        return
    for k in kv:
        home.setdefault(k, lr.conf(k))
    want = {**home, **{k: str(v) for k, v in kv.items()}}
    if want.get("renderer", "") != (lr.conf("renderer") if "renderer" in want else ""):
        home.setdefault("mode", lr.conf("mode"))
        want.setdefault("mode", home["mode"])
        lr.put(mode="off")
        lr.put(renderer=want["renderer"])
        lr.nap(4)
    lr.put(**want)
    lr.nap(settle)
    with open("PART", "w") as f:
        f.write(f"{part}-{name}")
    s = lr.state()
    with open("arms.jsonl", "a") as f:
        f.write(json.dumps({"part": part, "arm": name, "set": want, "t": time.time(), "state": s}) + "\n")
    if s and want.get("mode", lr.conf("mode")) == "sbs" and s["pair"]["why"] not in ("", "-"):
        lr.say(f"{name}: NO 3D: {s['pair']['why']}")
    for _ in range(pictures):
        lr.shot()
    if then:
        then()


def slow_turn(px=240, times=4):
    """A little to the right with pictures on the way, and back."""
    def go():
        for d in (px, -px):
            for _ in range(times):
                if lr.ended():
                    return
                lr.together(lr.mouse(d // times, 0, 30))
                lr.shot()
    return go


def basics():
    arm("hud", {}, then=slow_turn(400))
    lr.put(ui_dump=2)  # what stands on the page, into the log
    lr.nap(2)
    lr.put(ui_dump=0)
    arm("hud-flat", {"ui_markers": 0, "ui_reticle": 0})
    arm("fade", {"ui_hidden": "fade"})
    arm("fade30", {"ui_hidden": "fade", "ui_fade": 30})
    arm("fade100", {"ui_hidden": "fade", "ui_fade": 100})
    arm("fade-front", {"ui_hidden": "fade_front"})
    arm("2d", {"mode": "off"})
    arm("half", {"half_width": 1}, settle=8)
    arm("again", {"half_width": 0}, settle=8)


def look():
    """Whatever is in view (a jump point, an enemy, a prompt, a dialog): a dump of the page and four pictures, two of them while turning."""
    arm("now", {}, settle=0, then=slow_turn(200, 1))
    lr.put(ui_dump=2)
    lr.nap(2)
    lr.put(ui_dump=0)


def sinkhole():
    arm("half", {"half_width": 1}, settle=8, then=slow_turn())
    arm("full", {"half_width": 0}, settle=8, then=slow_turn())
    arm("half-again", {"half_width": 1}, settle=8, then=slow_turn())


def sinkhole_more():
    """Only if a second picture is still there with 0.3.1: which switch changes it."""
    for name, kv in (("steps", {"effects_once": 1}), ("f", {"stage": "f"}), ("transparent", {"renderer": "transparent2"}), ("no-pt", {"renderer": "pt0"})):
        arm(name, {"half_width": 1, **kv}, settle=8)


def hallway():
    arm("2d", {"mode": "off"})
    for f in (0, 1, 2):
        arm(f"feedback{f}", {"feedback": f}, then=slow_turn())
    arm("2-swapped", {"feedback": 2, "swap_eyes": 1})
    arm("2-no-depth", {"feedback": 2, "separation": 0})
    arm("2-half", {"feedback": 2, "half_width": 1}, settle=8)
    arm("2-no-pt", {"feedback": 2, "renderer": "pt0"}, settle=8)
    arm("2-again", {"feedback": 2}, settle=8)
    for keys in ("ws" if "walk" in args else ""):  # towards the opening and back; only if there is room
        for _ in range(4):
            if lr.ended():
                return
            lr.together(lr.key(keys, 500))
            lr.shot()


def during(cmd):
    """Pictures one after the other while it moves: about one a second."""
    t = threading.Thread(target=lr.together, args=(cmd,))
    t.start()
    while t.is_alive() and not lr.ended():
        lr.shot()
    t.join()


def hallway_motion():
    """Turning slowly there and back, walking up and back, with pictures all the time; the same as the game has it, for comparison."""
    def go():
        for cmd in (lr.mouse(500, 0, 400), lr.mouse(-500, 0, 400), lr.key("w", 2500), lr.key("s", 2500)):
            if not lr.ended():
                during(cmd)
    for name, kv in (("moving2", {"feedback": 2}), ("moving0", {"feedback": 0})):
        arm(name, kv, pictures=1, then=go)


def hallway_costs():
    a = ["bench", lr.inst, "--gpu", "--frames", "--rounds", "3", "--settle", "4", "--window", "12", "--samples", "0", "--out", "costs"]
    for f in (0, 1, 2):
        a += ["--variant", f"feedback{f}=install:aberrant.ini:[stereo]feedback={f}"]
    lr.put(feedback=2)  # so that the first variant changes something: `bench` waits for the mod's reload line
    time.sleep(1)
    lr.say("costs " + ("measured" if lr.lab(*a, t=600) is not None else "FAILED"))
    lr.put(feedback=2)


def specks():
    """args: Y H, the strip of the picture that has the jacket in both halves. Nobody touches anything meanwhile. The test for what is hidden: as the
    game has it (specks in the first eye), corrected, none, corrected for particles too; feasibility.md section 19 says what each outcome means."""
    y, h = int(args[0]), int(args[1])

    def strip(n):
        def go():
            for i in range(n):
                if lr.ended():
                    return
                lr.lab("shot", lr.inst, f"shots/{open('PART').read()}-{i:02}.png", "--settle", "0", "--crop", f"3840x{h}+0+{y}")
        return go
    for name, kv, n in (("game", {"culling": 0}, 30), ("corrected", {"culling": 1}, 30), ("none", {"culling": 3}, 30), ("particles", {"culling": 2}, 30),
                        ("game-again", {"culling": 0}, 10), ("corrected-again", {"culling": 1}, 10)):
        arm(name, kv, settle=4, pictures=0, then=strip(n))


def gaps():
    """Whether a corrected test takes away what it should not: whole pictures of the same view, standing still, then turning there and back.
    Without the test (none) nothing is taken away, so that is what the others are held against (lab/culling.py)."""
    for name, kv in (("none", {"culling": 3}), ("corrected", {"culling": 1}), ("particles", {"culling": 2}), ("game", {"culling": 0}), ("none-again", {"culling": 3})):
        arm(name, kv, settle=4, pictures=8, then=None if name == "none-again" else lambda: [during(lr.mouse(d, 0, 200)) for d in (400, -400)])


def forms():
    """args: MODE KEY. The page is one key away from showing the number: that key, then pictures one after the other."""
    arm("before-" + args[0], {"mode": args[0]}, pictures=1)
    if lr.ended():
        return
    lr.together(lr.key(args[1], 120))
    for _ in range(15):
        lr.shot()


def gap():
    for name, kv in (("e", {}), ("f", {"stage": "f"}), ("e2", {}), ("f2", {"stage": "f"}), ("2d", {"mode": "off"})):
        arm(name, kv, then=slow_turn())


def flames():
    """args: METRES, how far the Hiss flames are. A still camera on them, nobody touches anything. What each outcome means: LAB.md, "The Hiss' flames"."""
    m = {"hiss_mask": args[0]}
    for name, kv in (("game", {}), ("moved", m), ("game2", {}), ("moved2", m), ("shared", {"feedback": 0}), ("swapped", {"swap_eyes": 1}),
                     # In this order: the second one's two fluids start as copies of the first one's only one.
                     ("no-sep-shared", {"separation": 0, "feedback": 0}), ("no-sep", {"separation": 0})):
        arm(name, kv, settle=5, pictures=15)


def flames_once():
    """The same camera on the flames, a fluid for each eye and one for both in turn, nobody touches anything; then each while the camera turns and the character walks."""
    for name, kv in (("two", {"hiss_once": 0}), ("one", {"hiss_once": 1}), ("two2", {"hiss_once": 0}), ("one2", {"hiss_once": 1})):
        arm(name, kv, settle=5, pictures=15)
    arm("one-swapped", {"hiss_once": 1, "swap_eyes": 1}, settle=5, pictures=8)
    arm("one-half", {"hiss_once": 1, "half_width": 1}, settle=8, pictures=8)

    def go():
        for cmd in (lr.mouse(300, 0, 300), lr.mouse(-300, 0, 300), lr.key("a", 900), lr.key("d", 900)):
            if not lr.ended():
                during(cmd)
    for name, v in (("moving-one", 1), ("moving-two", 0)):
        arm(name, {"hiss_once": v}, settle=5, pictures=1, then=go)


def recorded(name, frames=4):
    """`quiver lab frame`: the next frames, step by step. They stay in the run's folder; where is in listings.jsonl. The guard is told that the game may stand still."""
    def until(s):
        with open(lr.GUARD + "/RECORDING.new", "w") as f:
            f.write(str(time.time() + s))
        os.replace(lr.GUARD + "/RECORDING.new", lr.GUARD + "/RECORDING")
    before, t = lr.state(), time.time()
    until(100)
    try:
        r = subprocess.run(["quiver", "lab", "frame", lr.inst, "--frames", str(frames), "--json"], capture_output=True, text=True, timeout=90, stdin=subprocess.DEVNULL)
        code, out, err = r.returncode, r.stdout, r.stderr
    except subprocess.TimeoutExpired:
        code, out, err = -1, "", "no answer within 90 s"
    until(15)
    took = time.time() - t
    try:
        d = json.loads(out) if code == 0 else {}
    except ValueError:
        d, err = {}, "not json: " + out[:200]
    got = d.get("frames", [])
    if len(got) != frames:
        lr.say(f"{name}: FAILED: no listing: {err.strip()[:400]}")
    with open("listings.jsonl", "a") as f:
        f.write(json.dumps({"name": name, "dir": d.get("dir"), "took": took, "complete": [x["complete"] for x in got], "gaps": [x["gaps"] for x in got],
                            "steps": [sum(x["steps"].values()) for x in got], "before": before, "after": lr.state()}) + "\n")
    lr.say(f"{name}: {len(got)} frames in {took:.0f} s, complete {[x['complete'] for x in got]}, steps {[sum(x['steps'].values()) for x in got]}")
    lr.nap(8)
    if got and not lr.ended():
        lr.pairs_go(name + ", after the recording")


def inspect():
    """The frames' steps with a fluid for each eye, with one for both, and once more with two: the same camera on the flames, nobody touches anything."""
    for name, v in (("two", 0), ("one", 1), ("two2", 0)):
        arm(name, {"hiss_once": v}, settle=6, pictures=1, then=lambda: lr.ended() or recorded(name))


def curtain():
    for name, kv in (("3d-pt", {}), ("2d-pt", {"mode": "off"}), ("2d-no-pt", {"mode": "off", "renderer": "pt0"}), ("3d-no-pt", {"renderer": "pt0"}),
                     ("2d-no-rays", {"mode": "off", "renderer": NO_RAYS}), ("3d-pt-again", {})):
        arm(name, kv, settle=8)


def dump():
    lr.put(ui_dump=2)
    lr.nap(2)
    lr.put(ui_dump=0)


def same():
    """Where the save starts, before anything is pressed: 3D, then our mod with 3D off. For `lab/night start plain`."""
    arm("3d", {}, settle=0)
    arm("2d", {"mode": "off"})
    arm("3d-again", {}, pictures=1)


def page():
    """The screen that is open: pictures, and what the mod makes of its elements in the log."""
    arm("now", {}, settle=0, pictures=3, then=dump)


def watch():
    """args: N pictures one after the other, nothing pressed."""
    arm("now", {}, settle=0, pictures=int(args[0]))


def fight():
    """args: N, five at most: then look, for a dead character's menu gets the same keys. Each time a dodge and two hits, with a picture meanwhile; the page into the log before and after."""
    def go():
        dump()
        for i in range(min(int(args[0]), 5)):
            if lr.ended():
                return
            t = threading.Thread(target=lambda: [lr.together(*c) for c in ((lr.key("shift", 120), lr.key("asd"[i % 3], 450)), (lr.click(1),), (lr.click(1),))])
            t.start()
            lr.shot()
            t.join()
        dump()
    arm("now", {}, settle=0, pictures=1, then=go)


def halves():
    """Half width on and off again where the character stands, then once more while turning."""
    arm("full", {"half_width": 0})
    arm("half", {"half_width": 1}, then=slow_turn())
    arm("full-again", {"half_width": 0}, then=slow_turn())


PARTS = {"basics": basics, "look": look, "sinkhole": sinkhole, "sinkhole-more": sinkhole_more, "hallway": hallway, "hallway-motion": hallway_motion, "hallway-costs": lambda: lr.unlimited(hallway_costs),
         "costs": lambda: lr.unlimited(lr.costs), "specks": specks, "gaps": gaps, "forms": forms, "gap": gap, "curtain": curtain, "flames": flames, "flames-once": flames_once, "inspect": inspect, "same": same, "page": page, "watch": watch, "fight": fight, "halves": halves}


def act():
    lr.say(f"part {part} {' '.join(args)}")
    PARTS[part]()
    if not lr.ended() and home:
        arm("end", {}, settle=2, pictures=0)
    with open("PART", "w") as f:
        f.write("between")
    lr.say(f"end: {lr.ended() or 'done'}")


def times():
    """Runs the parts against a clock."""
    global part, args
    import tempfile
    os.chdir(tempfile.mkdtemp())
    now, values = [0.0], {}
    # Seconds a call takes on rayblaster, over the laptop's figures for the same lab commands.
    each = {"shot": 1.3, "set": 1, "call": .3, "key": .7, "mouse": .7}

    def lab(*a, t=30):
        now[0] += each.get(a[0], 0)
        if a[0] == "bench":
            f = lambda k: float(a[a.index(k) + 1])
            now[0] += f("--rounds") * a.count("--variant") * (f("--settle") + f("--window")) + 10
        for kv in a[2:] if a[0] == "set" else ():
            if kv.startswith("install:"):
                k, _, v = kv.split("]", 1)[1].partition("=")
                values[k] = v
        return '{"pair": {"why": ""}}' if a[0] == "call" else ""

    global recorded
    recorded = lambda name: nap(50)  # a guess; nobody has done it with a game

    def nap(s):
        now[0] += s
    lr.inst, lr.lab, lr.nap, lr.say, lr.ended = "x", lab, nap, lambda s: None, lambda: None
    lr.together = lambda *c: nap(each["key"])
    lr.conf = lambda k: values.get(k, "sbs" if k == "mode" else "")
    for part in PARTS:
        now[0], args = 0.0, {"specks": ["900", "600"], "forms": ["sbs", "Return"], "hallway": ["walk"], "flames": ["11"], "watch": ["40"], "fight": ["40"]}.get(part, [])
        home.clear()
        act()
        print(f"{part:14} {now[0] / 60:4.1f} min")


part, args = "", []
if __name__ == "__main__":
    if sys.argv[1] == "ini":
        ini(sys.argv[2], sys.argv[3:])
    elif sys.argv[1] == "times":
        times()
    else:
        lr.inst, part, args = sys.argv[2], sys.argv[3], sys.argv[4:]
        os.environ["PATH"] = ":".join(os.path.expanduser(p) for p in ("~/.local/bin", "~/.cargo/bin")) + ":" + os.environ["PATH"]
        os.environ["QUIVER_SOURCE"], os.environ["QUIVER_LAB_OWNER"] = "agent:aberrant", "claude:aberrant"
        os.chdir(lr.HERE)
        os.makedirs("shots", exist_ok=True)
        act()
