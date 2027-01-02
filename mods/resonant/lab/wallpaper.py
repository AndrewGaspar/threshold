#!/usr/bin/env python3
"""Runs on rayblaster, beside the guard: the person's video wallpaper (mpvpaper) paused while a game of ours runs, and then as it was.
  wallpaper.py hold @EPOCH    note `pause` in wallpaper.json, set it, check that it took, and keep it until `restore` or EPOCH, whichever is
                              first. Exit code 1: it isn't paused, don't start. A keeper stays in the background; it needs no laptop
  wallpaper.py restore        end the keeper and give back what was noted. Any number of times, by anyone: the guard after every take-down,
                              the lab scripts at the end and when a launch fails, the keeper itself at EPOCH
  wallpaper.py state          what it is now; changes nothing
Only mpv's property `pause`, over mpvpaper's own socket: the process is never stopped or started. Everything goes into wallpaper.log with times.

mpvpaper -p pauses by itself while windows hide it, and by itself plays again when it can be seen (its source: update_mpv_pause_state). So:
- A `pause` that goes off during the hold is set again at once. mpvpaper then takes it for the person's own and leaves it alone.
- What is given back is what `pause` would be without us: what was noted, or "off" if somebody or mpvpaper itself turned it off meanwhile.
  Else a wallpaper that was merely hidden at the start would stay frozen for good."""
import json, os, pwd, signal, socket, subprocess, sys, time

me = os.path.abspath(__file__)
os.chdir(os.path.dirname(me))
STATE, LOG, PID = "wallpaper.json", "wallpaper.log", "wallpaper.pid"
SOCK = os.environ.get("WALLPAPER_SOCKET") or f"/run/user/{os.getuid()}/mpvpaper.sock"
# In a rehearsal's throwaway home the socket has to be given: never this machine's real wallpaper.
REAL = bool(os.environ.get("WALLPAPER_SOCKET")) or os.path.expanduser("~") == pwd.getpwuid(os.getuid()).pw_dir


def say(s):
    now = time.time()
    line = time.strftime("%F %T", time.localtime(now)) + f".{int(now * 1000) % 1000:03d} {s}"
    with open(LOG, "a") as f:
        f.write(line + "\n")
    print(line, flush=True)


class Mpv:
    def __init__(self):
        self.s = socket.socket(socket.AF_UNIX)
        self.s.settimeout(3)
        self.s.connect(SOCK)
        self.buf, self.n, self.events = b"", 0, []

    def line(self, wait):
        self.s.settimeout(wait)
        while b"\n" not in self.buf:
            d = self.s.recv(65536)
            if not d:
                raise OSError("the socket was closed")
            self.buf += d
        l, self.buf = self.buf.split(b"\n", 1)
        return json.loads(l)

    def ask(self, *c):
        self.n += 1
        self.s.sendall(json.dumps({"command": c, "request_id": self.n}).encode() + b"\n")
        end = time.time() + 5
        while time.time() < end:
            m = self.line(5)
            if "event" in m:
                self.events.append(m)
            elif m.get("request_id") == self.n:
                if m.get("error") != "success":
                    raise OSError(f"{c}: {m.get('error')}")
                return m.get("data")
        raise OSError("no answer")

    def pause(self):
        return self.ask("get_property", "pause")

    def set(self, on):
        self.ask("set_property", "pause", on)

    def pid(self):
        return self.ask("get_property", "pid")


def runs():
    """Is there a wallpaper at all? One without its socket can't be held: that is no "none"."""
    return subprocess.run(["pgrep", "-x", "mpvpaper"], stdout=subprocess.DEVNULL).returncode == 0


def noted():
    try:
        with open(STATE) as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def note(st):
    with open(STATE + ".new", "w") as f:
        json.dump(st, f)
        f.flush()
        os.fsync(f.fileno())
    os.replace(STATE + ".new", STATE)


def word(on):
    return "paused" if on else "playing"


def take(m, end):
    """Notes what is there and pauses it. True once it stays paused."""
    now, pid, st = m.pause(), m.pid(), noted()
    if st and st["pid"] == pid:
        st["until"], st["pause"] = end, st["pause"] and now
        say(f"now {word(now)}; an earlier hold wasn't given back: what is given back stays {word(st['pause'])}")
    else:
        st = {"pid": pid, "pause": now, "until": end}
        say(f"found {word(now)}, mpvpaper {pid}")
    note(st)
    for _ in range(3):
        m.set(True)
        time.sleep(.7)
        if m.pause():
            say("held: pause is on, read back")
            return True
    say("pause did not take")
    return False


def keeper():
    try:
        with open(PID) as f:
            pid = int(f.read())
        with open(f"/proc/{pid}/cmdline") as f:
            return pid if "wallpaper.py\0keep" in f.read() else 0
    except (OSError, ValueError):
        return 0


def end_keeper():
    pid = keeper()
    if pid == os.getpid():
        return
    if pid:
        os.kill(pid, signal.SIGTERM)
        for _ in range(50):
            if keeper() != pid:
                break
            time.sleep(.1)
    try:
        os.remove(PID)
    except OSError:
        pass


def restore(why=""):
    end_keeper()
    st = noted()
    if not st:
        return True
    for n in range(3):
        try:
            m = Mpv()
            if m.pid() != st["pid"]:
                say(f"another mpvpaper runs since ({m.pid()}, not {st['pid']}): left as it is, {word(m.pause())}")
            else:
                was = m.pause()
                if was != st["pause"]:
                    m.set(st["pause"])
                    time.sleep(.3)
                # One that can't be seen may pause itself again a moment later: as it would without us.
                say(f"given back{why}: was {word(was)}, now {word(m.pause())}, noted {word(st['pause'])}")
            os.remove(STATE)
            return True
        except OSError as e:
            say(f"not given back yet: {e}")
            if REAL and not os.environ.get("WALLPAPER_SOCKET") and not runs():
                say("no mpvpaper any more: nothing to give back")
                os.remove(STATE)
                return True
            time.sleep(1)
    say(f"NOT GIVEN BACK, still noted: {word(st['pause'])}")
    return False


def keep(end):
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))  # `restore` ends it so
    m, again = None, 0
    while time.time() < end:
        try:
            if m is None:
                m = Mpv()
                st = noted()
                if st and m.pid() != st["pid"]:
                    say("mpvpaper was started again")
                    take(m, end)
                m.ask("observe_property", 1, "pause")
            try:
                e = m.events.pop(0) if m.events else m.line(max(.1, min(5, end - time.time())))
            except TimeoutError:
                continue
            if e.get("event") == "property-change" and e.get("name") == "pause" and e.get("data") is False:
                st = noted()
                if st and st["pause"]:
                    st["pause"] = False
                    note(st)
                again += 1
                if again <= 20:
                    say("it began to play (it can be seen again, or somebody turned it on): paused again, will be given back playing")
                time.sleep(.1 if again <= 20 else 1)  # mpvpaper has to see the change, or it won't know about ours
                m.set(True)
        except OSError as e:
            if m is not None:
                say(f"lost the socket: {e}")
            m = None
            time.sleep(2)
    say("the end time")
    restore(" by the keeper")


cmd = sys.argv[1] if len(sys.argv) > 1 else ""
if cmd in ("hold", "restore") and not REAL:
    print("wallpaper: no socket given")
elif cmd == "hold":
    end = float(sys.argv[2].lstrip("@"))
    end_keeper()
    try:
        ok = take(Mpv(), end)
    except OSError as e:
        if not runs() and not os.environ.get("WALLPAPER_SOCKET"):
            say("no mpvpaper runs: nothing to pause")
            sys.exit(0)
        say(f"can't pause it: {e}")
        ok = False
    if not ok:
        restore()
        sys.exit(1)
    p = subprocess.Popen([sys.executable, "-I", me, "keep", str(end)], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                         stderr=open("wallpaper.err", "w"), start_new_session=True)
    with open(PID, "w") as f:
        f.write(str(p.pid))
    time.sleep(1)
    try:
        ok = p.poll() is None and Mpv().pause()
    except OSError:
        ok = False
    if not ok:
        say("the keeper isn't there, or it plays again")
        restore()
        sys.exit(1)
    say("until " + time.strftime("%T", time.localtime(end)) + " at the latest")
elif cmd == "keep":
    keep(float(sys.argv[2]))
elif cmd == "restore":
    sys.exit(not restore())
elif cmd == "state":
    try:
        print(word(Mpv().pause()), "noted:", noted(), "keeper:", keeper() or "none")
    except OSError as e:
        print(e, "noted:", noted())
else:
    sys.exit(__doc__)
