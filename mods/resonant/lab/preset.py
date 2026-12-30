#!/usr/bin/env python3
"""The settings for path tracing in 3D, put into a Quiver profile's OWN copy of the game's settings and into the mod's options there.
Runs on the machine that has the profile. For the person's profile only with their word.
  preset.py show  TARGET [--3d-on]    what would change; writes nothing
  preset.py apply TARGET [--3d-on]    the same, with a backup first
  preset.py undo  TARGET              the last apply back; what was changed again since then stays, and is named
TARGET: a profile's name or id, or --file RENDERER.INI for a file alone (a copy, a lab instance's), without the mod's options.
  --3d-on also sets the mod's 3D mode to side by side; without it that option isn't touched.
For a profile it refuses while any copy of the game runs or a game is being played; also for a profile that shares the game's own settings, and a mod version without the options.
Backups: ~/.local/share/aberrant-preset (or $PRESET_BACKUPS)."""
import json, os, re, subprocess, sys, time

GAME, SURFACE, EXE = "steam:3669870", "aberrant", "CONTROLResonant.exe"
DIR = "drive_c/users/steamuser/AppData/Local/Remedy/CONTROLResonant"
SETTINGS = {
    "m_iOutputResolutionX": 3840, "m_iOutputResolutionY": 2160,
    "m_iRenderResolutionX": 1920, "m_iRenderResolutionY": 1080,  # DLSS Performance
    "m_eDLSSFGMode": 0, "m_eFSRFGMode": 0,
}
# Needed too, but the person's choice: named when it isn't so, never changed.
EXPECTED = {"m_eSSAAMethod": (2, "DLSS isn't the upscaler"), "m_ePTQuality": (None, "path tracing is off"), "m_DLSSRR": (True, "Ray Reconstruction is off")}
OPTIONS = {"stereo.ray_tracing": "true", "stereo.half_width": "true"}
BACKUPS = os.environ.get("PRESET_BACKUPS") or os.path.expanduser("~/.local/share/aberrant-preset")


def quiver(*a):
    try:
        r = subprocess.run(["quiver", *a], capture_output=True, text=True, stdin=subprocess.DEVNULL, timeout=60)
    except (OSError, subprocess.TimeoutExpired) as e:
        sys.exit(f"quiver doesn't answer ({e}): nothing done")
    return r.stdout if r.returncode == 0 else None


def running():
    """The game rewrites its settings, so nothing here while it runs. Not knowing counts as running."""
    for d in os.listdir("/proc"):
        if d.isdigit():
            try:
                if EXE.encode() in open(f"/proc/{d}/cmdline", "rb").read() and int(d) != os.getpid():
                    return EXE
            except OSError:
                pass
    try:
        p = json.loads(quiver("playing", "--json") or "")
        return ", ".join(str(g.get("name")) for g in p["playing"]) if p["connected"] else "quiverd doesn't say what is being played"
    except (ValueError, KeyError):
        return "quiver doesn't say what is being played"


text_of = json.dumps


def read(path):
    with open(path, newline="") as f:
        text = f.read()
    return text, json.loads(text)


def with_values(text, values):
    """Only these values change; every other byte of the file stays."""
    for k, v in values.items():
        text, n = re.subn(rf'("{re.escape(k)}"\s*:\s*)[^,\s}}]+', lambda m: m[1] + text_of(v), text)
        if n != 1:
            sys.exit(f"{k} is in the file {n} times: nothing written")
    now = json.loads(text)
    if any(now[k] != v for k, v in values.items()):
        sys.exit("the new file isn't what it should be: nothing written")
    return text


def write(path, text):
    mode = os.stat(path).st_mode
    with open(path + ".new", "w", newline="") as f:
        f.write(text)
        f.flush()
        os.fsync(f.fileno())
    os.chmod(path + ".new", mode & 0o7777)
    os.replace(path + ".new", path)


class Options:
    def __init__(self, profile):
        self.at = ["mods", GAME, "options", "--profile", profile]

    def get(self, id):
        out = quiver(*self.at, "get", SURFACE, id, "--json")
        if out is None:
            sys.exit(f"the mod in this profile has no option {id} (it needs Aberrant 0.3.0): nothing done")
        d = json.loads(out)
        return {"text": d["text"], "default": d["from"]["kind"] == "default"}

    def set(self, values):  # None: back to the default
        a = [f"{k}={'' if v is None else v}" for k, v in values.items()]
        ok = not a or quiver(*self.at, "set", SURFACE, *a, "--no-live", "-m", "Aberrant: path tracing in 3D") is not None
        return ok and all(v is None or same(self.get(k)["text"], v) for k, v in values.items())


def same(a, b):
    n = {"1": "true", "on": "true", "yes": "true", "0": "false", "off": "false", "no": "false"}
    return n.get(str(a).lower(), str(a).lower()) == n.get(str(b).lower(), str(b).lower())


def target(args):
    if args[:1] == ["--file"] and len(args) == 2:
        path = os.path.realpath(args[1])
        return "file" + path.replace("/", "_"), path, None
    if len(args) != 1 or args[0].startswith("-") or args[0] == "vanilla":
        sys.exit(__doc__)
    try:
        d = json.loads(quiver("profiles", GAME, "show", args[0], "--json") or "")
        profile = d["profile"]["id"]
        own = [c["upper"] for c in d["config_dirs"] if c["dir"] == DIR and DIR in d["profile"]["profile_config"]]
    except (ValueError, KeyError):
        sys.exit(f"no profile {args[0]}")
    if len(own) != 1 or not os.path.isfile(own[0] + "/renderer.ini"):
        sys.exit("this profile has no copy of its own of the game's settings: nothing done")
    # Never the game's own file by way of a link.
    path = os.path.realpath(own[0] + "/renderer.ini")
    if f"/profiles/{profile}/" not in path:
        sys.exit(f"{path} isn't in the profile's folder: nothing done")
    return profile, path, Options(profile)


def plan(path, options, mode):
    _, now = read(path)
    for k in SETTINGS:
        if k not in now:
            sys.exit(f"{path} has no {k}: not the file it should be, nothing done")
    files = {k: v for k, v in SETTINGS.items() if now[k] != v}
    want = (OPTIONS | ({"stereo.mode": "sbs"} if mode else {})) if options else {}
    was = {k: options.get(k) for k in want}
    opts = {k: v for k, v in want.items() if not same(was[k]["text"], v)}
    print(path)
    for k, v in files.items():
        print(f"  {k}: {text_of(now[k])} -> {text_of(v)}")
    for k, v in opts.items():
        print(f"  option {k}: {was[k]['text']} -> {v}")
    if not files and not opts:
        print("  everything is set already")
    for k, (v, what) in EXPECTED.items():
        if not now.get(k) if v is None else now.get(k) != v:
            print(f"  NOTE, not changed: {what} ({k} is {text_of(now.get(k))})")
    if options and not mode:
        print(f"  3D mode stays as it is: {options.get('stereo.mode')['text']}")
    return now, files, was, opts


def apply(name, path, options, mode):
    now, files, was, opts = plan(path, options, mode)
    if not files and not opts:
        return
    text, _ = read(path)
    new = with_values(text, files)
    d = os.path.join(BACKUPS, name, time.strftime("%Y%m%d-%H%M%S"))
    os.makedirs(d)
    with open(d + "/renderer.ini", "w", newline="") as f:
        f.write(text)
    before = {k: None if was[k]["default"] else was[k]["text"] for k in opts}
    with open(d + "/changes.json", "w") as f:
        json.dump({"path": path, "files": {k: [now[k], v] for k, v in files.items()}, "options": {k: [before[k], v] for k, v in opts.items()}}, f, indent=1)

    def give_up(why):
        if opts:
            options.set(before)
        back = all(same(options.get(k)["text"], was[k]["text"]) for k in opts)
        os.rename(d, d + ".failed")
        sys.exit(f"{why}. The game's settings weren't changed; the options are {'as they were' if back else 'NOT all back: look at them'}")

    if opts and not options.set(opts):
        give_up("Quiver didn't take the options")
    try:
        write(path, new)
    except OSError as e:
        give_up(f"the file couldn't be written ({e})")
    print(f"done; backup in {d}")


def undo(name, path, options):
    base = os.path.join(BACKUPS, name)
    left = sorted(d for d in (os.listdir(base) if os.path.isdir(base) else []) if "." not in d)
    if not left:
        sys.exit("nothing to undo here")
    d = os.path.join(base, left[-1])
    c = json.load(open(d + "/changes.json"))
    if c["path"] != path:
        sys.exit(f"the last backup is for {c['path']}: nothing done")
    text, now = read(path)
    files, opts = {}, {}
    changed = {k for k, (_, new) in c["files"].items() if now.get(k) != new}
    for k, (old, new) in c["files"].items():
        other = k[:-1] + {"X": "Y", "Y": "X"}.get(k[-1], k[-1])  # a width and its height go together
        if k not in changed and other not in changed:
            files[k] = old
            print(f"  {k}: {text_of(new)} -> {text_of(old)}")
        else:
            print(f"  {k} stays {text_of(now.get(k))}: changed since" + (" with its other half" if k not in changed else ""))
    for k, (old, new) in c["options"].items():
        got = options.get(k)["text"]
        if same(got, new):
            opts[k] = old
            print(f"  option {k}: {got} -> {'its default' if old is None else old}")
        else:
            print(f"  option {k} stays {got}: changed since")
    text = with_values(text, files)
    if opts and not options.set(opts):
        sys.exit("Quiver didn't take the options: the game's settings weren't touched, run undo again")
    write(path, text)
    os.rename(d, d + ".undone")
    print(f"undone; the file as it was before is in {d}.undone")


if __name__ == "__main__":
    args = [a for a in sys.argv[1:] if a != "--3d-on"]
    if args[:1] not in (["show"], ["apply"], ["undo"]):
        sys.exit(__doc__)
    name, path, options = target(args[1:])
    if args[0] == "show":
        plan(path, options, "--3d-on" in sys.argv)
        sys.exit()
    busy = running() if options else ""
    if busy:
        sys.exit(f"not now: {busy}. Nothing done")
    apply(name, path, options, "--3d-on" in sys.argv) if args[0] == "apply" else undo(name, path, options)
