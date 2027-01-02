"""On rayblaster, beside the guard, so that a slow connection doesn't matter (lab/session starts it).
  watch.py INSTANCE record SECONDS   the mod's state several times a second, a shot every 4 s
  watch.py INSTANCE one-eye PIXELS   orbits the camera by PIXELS in steps of 3 (about 3 cm at the character's distance) and
                                     stops where a light stays visible to one eye only; shots there
Everything goes into out/; the last line of the output starts with "end". It stops when the guard ended the run."""
import json, os, subprocess, sys, time

os.environ["PATH"] = ":".join(os.path.expanduser(p) for p in ("~/.local/bin", "~/.cargo/bin")) + ":" + os.environ["PATH"]
os.environ["QUIVER_SOURCE"], os.environ["QUIVER_LAB_OWNER"] = "agent:aberrant", "claude:aberrant"
inst, what, amount = sys.argv[1], sys.argv[2], float(sys.argv[3])
os.makedirs("out", exist_ok=True)
t0 = time.time()


def lab(*a):
    return subprocess.run(["quiver", "lab", *a], capture_output=True, text=True, timeout=20).stdout


def state():
    return json.loads(lab("call", inst, "stereo"))


def shot(name):
    lab("shot", inst, f"out/{name}.png", "--settle", "0")
    print(f"{time.time() - t0:7.2f} shot {name}", flush=True)


def gone():
    return os.path.exists("ABORT")


def one_eye():
    """Lights that one eye alone saw, per pair, while the camera stands."""
    a = state()["pair"]
    time.sleep(.25)
    b = state()["pair"]
    n = b["pairs"] - a["pairs"]
    return (b["flares"]["one_eye"] - a["flares"]["one_eye"]) / n if n > 0 else 0


def record():
    last, n, late = 0, 0, None
    while time.time() - t0 < amount and not gone():
        s = state()
        c = s["pair"]["closeup"]
        if s["late"] != late:
            print(f"{time.time() - t0:7.2f} late pictures {s['late']}, the last by {s['late_ms']} ms", flush=True)
            late = s["late"]
        print(f"{time.time() - t0:7.2f} near {c['near_m']:.2f} asked {c['asked_percent']:.2f} mm {c['separation_mm']:.2f} "
              f"{'cut' if c['cinematic'] else 'play'} signal {c['signal']} cuts {c['cuts']} presents {s['presents']} pairs {s['pair']['pairs']}", flush=True)
        if time.time() - last > 4:
            last = time.time()
            shot("s%03d" % n)
            n += 1
        time.sleep(.05)


def orbit():
    moved, best = 0, (0, 0)
    while moved < amount and not gone():
        r = one_eye()
        if r > best[0]:
            best = r, moved
        if r > .5:
            r = one_eye()  # still so: not just the character moving
            print(f"{moved} px: one eye alone sees {r:.2f} lights per pair", flush=True)
            if r > .5:
                for i in range(4):
                    shot(f"one-eye-{i}")
                r = one_eye()
                print(f"after the shots {r:.2f}: {'held' if r > .5 else 'may have ended before them'}", flush=True)
                return print("end found", flush=True)
        lab("mouse", inst, "3", "0")
        moved += 3
        time.sleep(.15)
    print(f"end not found; most {best[0]:.2f} per pair at {best[1]} px", flush=True)


try:
    record() if what == "record" else orbit()
except Exception as e:
    print(f"end with {e!r}", flush=True)
if what == "record":
    print("end", flush=True)
