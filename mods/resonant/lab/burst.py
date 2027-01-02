"""On rayblaster: screenshots one after the other, about one a second at 3840x2160. More loops at once
all get the same picture, so something as short as a fade is caught by luck only (the probe catches it).
  burst.py INSTANCE SECONDS     small pictures in burst/, one line each: time, brightness of the left and the right half (0 to 1)"""
import os, subprocess, sys, threading, time

os.environ["PATH"] = ":".join(os.path.expanduser(p) for p in ("~/.local/bin", "~/.cargo/bin")) + ":" + os.environ["PATH"]
os.environ["QUIVER_SOURCE"], os.environ["QUIVER_LAB_OWNER"] = "agent:aberrant", "claude:aberrant"
inst, seconds, loops = sys.argv[1], float(sys.argv[2]), 1
os.makedirs("burst", exist_ok=True)
t0, taken = time.time(), []


def loop(k):
    n = 0
    time.sleep(k * .12)
    while time.time() - t0 < seconds and not os.path.exists("ABORT"):
        f, a = f"burst/{k}-{n:02}.png", time.time() - t0
        r = subprocess.run(["quiver", "lab", "shot", inst, f, "--settle", "0"], capture_output=True, text=True, timeout=30)
        if r.returncode == 0:
            taken.append((a, time.time() - t0, f))
        else:
            print("no shot:", r.stderr.strip()[-120:], flush=True)
        n += 1


threads = [threading.Thread(target=loop, args=(k,)) for k in range(loops)]
[t.start() for t in threads]
[t.join() for t in threads]
for i, (a, b, f) in enumerate(sorted(taken)):  # each was taken somewhere between a and b
    small = f"burst/{i:03}.png"
    subprocess.run(["magick", f, "-resize", "640x360!", small])
    half = [float(subprocess.run(["magick", small, "-crop", c, "-colorspace", "Gray", "-format", "%[fx:mean]", "info:"], capture_output=True, text=True).stdout or -1)
            for c in ("320x360+0+0", "320x360+320+0")]
    os.remove(f)
    print(f"{i:03} {a:6.2f} to {b:6.2f} s  left {half[0]:.4f}  right {half[1]:.4f}", flush=True)
