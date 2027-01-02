# Overlap: first lab runs

Written 2026-12-28, before any run; **run 1 (2026-12-29) froze in the world, see the results at the end**. "Expect" lines come from the code of this branch and from static
analysis ([feasibility note](../../games/alan-wake-2/feasibility.md)). The log's start-up lines were seen in a small test program under Wine.
**Don't launch until the coordinator clears it. The person's play comes first.**

## 0. Rules for these runs

- **Stop at the first GPU fault.** Before each launch note the time (`date '+%F %T'`), and after each step below run on the lab machine
  (`tools/lab/rb bash -c '…'`): `journalctl -k --since '<that time>' | grep -iE 'NVRM|Xid'`. On an Xid, a device-lost message in `game.log`, `stall: no present` in `overlap.log`
  that doesn't clear in 30 s, or a frozen picture: `quiver … lab kill overlap`, save the logs, end the session and report. Don't relaunch to see if it happens again.
- **Legal prompts are the person's.** If a licence, privacy, health-data or terms screen shows up, take a screenshot, stop and report. Press nothing on it.
  The same goes for a sign-in.
- One instance in the world at a time. Use our own instance `overlap`; leave `aw2-ge1119` and everybody else's alone.
- Look at a screenshot before every key press in the menus.
- Ray tracing, path tracing, Ray Reconstruction and frame generation stay off for all of steps 1 and 2.

```sh
export QUIVER_SOURCE=agent:overlap
Q="quiver --machine rayblaster lab"
```

**`lab/slot` does all of the below as single commands** (`check`, `create`, `up`, `run0`, `key`, `trace`, `eye`, `stop`), with a guard that takes the instance down on a GPU fault
or when the person starts a game. Only its read-only `check` has been run. The commands here say what it does.

**Saves.** The lab's gold copy of the game holds the person's saves, and `create` clones it whole. Making the instance therefore needs their OK for that copy.

## 1. Set up (once, no launch)

```sh
scripts/build alan-wake-2 -j6                      # build/alan-wake-2/mod
$Q host                                            # is a game of the person's running? how much VRAM is free (want 12 GB)?
$Q list
$Q create epic:dc9d2e595d0e4650b35d659f90d41059 --name overlap --display 1920x1080@60 --proton GE-Proton11-12-hypxr-aw2
$Q edit overlap mod_dir=$PWD/build/alan-wake-2/mod dll.dxgi=n,b env.VKD3D_DEBUG=info \
   reload_pattern='config reloaded' log_file=run:overlap.log
$Q show overlap                                    # expect: proton = "GE-Proton11-12-hypxr-aw2", net quiver-only
$Q up overlap
```

**Settings.** The game reads `renderer.ini` (JSON) at start. Edit the instance's clone through `lab exec` only (inside the container the clone is mounted at the
original's path; over plain SSH the same path is the person's own prefix):

```sh
cat > /tmp/overlap-settings.sh <<'S'
f="$1/drive_c/users/steamuser/AppData/Local/Remedy/AlanWake2/renderer.ini"
cp "$f" "$f.before-overlap"
set_() { sed -i -E "s/(\"$1\": )[^,]*(,?)\$/\1$2\2/" "$f"; }
for k in m_ePTQuality m_ePTDenoisingQuality m_eRTReflectionQuality m_eRTTransparentQuality m_eRTIndirectDiffuseQuality m_eRTReSTIRQuality \
         m_eRTDirectLightDenoisingQuality m_eRTDebrisQuality m_eDLSSFGMode m_eFSRFGMode m_eMotionBlur; do set_ $k 0; done
for k in m_DLSSRR m_bFilmGrain m_bLensDistortion m_bVignette m_bDepthOfField; do set_ $k false; done
set_ m_iOutputResolutionX 1920; set_ m_iOutputResolutionY 1080; set_ m_iRenderResolutionX 1280; set_ m_iRenderResolutionY 720
grep -E 'PT|RT|FG|DLSSRR|Resolution[XY]|Grain|Distortion|Blur|OfField' "$f"
S
P=$($Q show overlap | sed -n 's/^prefix = "\(.*\)"/\1/p' | head -1); echo "$P"
# If --machine mangles the quoting, copy the script into the instance's run folder and run it from there.
$Q exec overlap -- bash -c "$(cat /tmp/overlap-settings.sh)" x "$P"
```

*Expect* every PT, RT, FG and RR value 0 or false. The key names are from the laptop's `renderer.ini` (read there); that 0 means off is confirmed by run 1's `flags=` line, not before.

**Is the right Proton in use?** Stock GE-Proton11-12 hangs the GPU in this game by itself (Xid 109/13), which would look like our fault. Two checks:

```sh
$Q exec overlap -- sha256sum "$P/drive_c/windows/system32/d3d12core.dll"      # after the first launch
#   e93902bd04233670a19659f0e3dc0b5733084706aed2851fe883452ba8f875ae   right (vkd3d-proton 623c11ae)
#   9cc2ab2c367e17923c0b9401c399b0514f1182f65bafed63485525a74776a251   stock: stop
grep -h 'vkd3d-proton - build' "$($Q logs overlap | grep -oE '/[^ ]*' | head -1)"/game.log       # expect 623c11ae…
```

## 2. Run 0: mod in, everything off

```sh
$Q launch overlap --wait frame && $Q shot overlap --settle 3
$Q logs overlap
```

Expect in `overlap.log`:

```
overlap 0.1.0 (built …), game image … size 0x3e6c000
overlap: exe version …, timestamp 0x6acc184a, image 0x3e6c000: known build (Epic 1.2.11)
overlap: trace and stereo are off: no engine hook installed
CreateSwapChainForHwnd(1920x1080 …) = 0x0
swapchain …: 1920x1080 …
first present
```

- `UNKNOWN BUILD`: the game was updated. Stop; the addresses must be redone.
- No `overlap.log` at all: the proxy didn't load (check `dll.dxgi`).
- No swapchain or `first present` line although a picture shows: Streamline opens dxgi by full path. That is a finding, not a failure; the engine hooks don't need it. Go on.
- `is of another class … not hooked`: Streamline's wrapped factory or swapchain reached our hooks too. Note the line.

Menus: screenshot, then one key at a time (Return or Escape), to the main menu and **Continue** with the existing save. Don't start a new game (it would show first-run screens).
Stay in a quiet indoor spot. Take a 2-minute baseline there, and the Xid check.

## 3. Run 1: the trace (step 1)

Live, in the world:

```sh
$Q set overlap 'install:overlap.ini:[trace]enabled=1' --wait
$Q wait overlap rendering-world --timeout 30
sleep 60; $Q call overlap calls; $Q call overlap view; $Q status overlap
```

Expect, within a second, `overlap: 5 of 5 engine hooks installed`, then every 5 s a block like this:

```
trace: thread a = … "RendererThread"
trace: new order, update N: a:F[wh](W() H() E()) P(D)
trace: rendering-world
trace:   last_second=updates 60, frames 60, world 60, hud 60, cuts 0
trace:   view.check=ok
trace:   frame=temporal N (step 1), counter N
trace:   eye=game camera
trace:   presents=engine N, reached our dxgi N (last second 60, 60), on thread …
trace:   swapchain=game … Present in sl.interposer.dll+0x…; ours …
trace:   flags=pt 0, rt 0, fg 0, dlss 1, rr 0, aa 2, sl viewport 1, render 1280x720, output 1920x1080
```

F = frame, W = world, H = HUD, E = end of frame, P = the engine's present, D = a present reaching our dxgi.

| Look at | Decides |
|---|---|
| `5 of 5` hooks | The addresses hold in the running game |
| Order and threads | One W per F on one thread, H and E inside F: the double render can sit inside F, as designed. More than one W, or W on several threads: step 3 needs a rule for which one to double |
| `view.check=ok` | The view layout is right. If not, step 2 will refuse to move the camera and say why; stop there |
| `step 1` | The frame counter moves once per frame, outside W |
| `D` inside `P`; "reached our dxgi" equal to "engine"; whose Present the game calls | Streamline's calls pass through our proxy, and where side-by-side output can go |
| `flags` | RT, PT, FG are really off; which of our flag addresses are right. Compare with the settings |
| `rt.builds` line | With RT off, expect no line or static counts that stay 0. If counts move, structures are built even with RT off, and step 3 must handle them from the start |
| Orders in the menu, in a loading screen, in a cutscene, in the pause menu | Frames with no W, or F without P |

Then open and close the pause menu, let one area load, run the Xid check, and turn the trace off and on once (`[trace]enabled=0`, `1`).

## 4. Run 2: one moved eye (step 2)

In the same spot, camera still, trace on. `clock=virtual:62.5` isn't needed.

```sh
S='install:overlap.ini:[stereo]'
$Q shot overlap --settle 3                              # reference
$Q set overlap "${S}mode=left" "${S}separation=0" --wait;  $Q shot overlap --settle 3
$Q set overlap "${S}separation=32.5" --wait;               $Q shot overlap --settle 3
$Q set overlap "${S}mode=right" --wait;                    $Q shot overlap --settle 3
$Q set overlap "${S}separation=100" --wait;                $Q shot overlap --settle 3      # exaggerated: easier to judge edges
$Q set overlap "${S}mode=off" --wait;                      $Q shot overlap --settle 3
```

Expect (numbers may differ in the last digit):

```
stereo: rendering left eye: asked -0.0325 m, renderer's main view moved -0.0325 m along right, 0.0325 m in all; convergence 4 m
stereo: rendering right eye: asked +0.0325 m, renderer's main view moved +0.0325 m along right, 0.0325 m in all; convergence 4 m
stereo: rendering the game camera
```

| Look at | Decides |
|---|---|
| "moved" equals "asked" | The renderer uses our copy. 0 = it took the camera from somewhere else; another number = the read-back address or the units are wrong |
| Separation 0 against the reference: same picture apart from noise | Copying the view has no side effect |
| Near things shift one way, far things the other, things about 4 m away stay put | Signs, units (metres assumed) and convergence |
| Shadows, reflections, fog, lights and decals stay on their surfaces, best seen at 100 mm | No pass still uses the unmoved camera |
| Left and right edges of the picture | Culling keeps up with the moved, sheared view |
| No smear once settled; a smear for some frames after a switch is normal | Temporal passes get a consistent previous camera |
| HUD and in-world markers | The HUD should not move. Markers projected by the game's code will be off by the disparity: expected, for a later step |
| Mode off: picture as the reference | Everything is undone |

Then 10 minutes of walking in `left` at 32.5 with one area change, a cutscene if one is near, and the Xid check.

## 5. End

`$Q kill overlap; $Q down overlap`. Report: the log, the screenshots, the Xid check of each run, and which rows above came out otherwise than expected.

## Results: run 1, 2026-12-29 00:12-00:17 [live]

rayblaster, GE-Proton11-12-hypxr-aw2 (DLL hash checked), 1080p, RT, PT, FG and RR off, DLSS on. Trace on from 34.6 s, stereo off throughout. **The game stopped presenting 80 frames after it
started the world, of which only the first rendered a world. No Xid or NVRM line, GPU idle.** Taken down after more than 40 s. Cause not known.

**Worked**

- The proxy loads; exe 0.564.904.9, known build; with everything off, no engine hook. Live reload of the ini; 5 of 5 hooks installed while the game ran.
- Presents reach our dxgi, one for one and inside the engine's present (`P(D)`), on the render thread. The game holds Streamline's swapchain (`sl.interposer.dll`), ours is another object below it.
- Order: `F[-h](H() E()) P(D)` without a world, `F[wh](W() H() E()) P(D)` with one. One thread for all. No other order in 7,559 updates. **Only one update had a world.**
- `view.check=ok` in the world: left-handed, projection centred and without jitter, m23 = 1, near 0.2.
- The frame counter moves by 1 per frame. Flags as set: pt, rt, fg, rr 0; dlss 1; sl viewport 1; aa 0 in menus, 2 in the world.
- With RT off the structure counters stayed 0, but one world frame proves little.

**Other than expected**

- The swapchain comes through `CreateSwapChain`, not `CreateSwapChainForHwnd`.
- The camera-cut flag is set in every frame before the first world render: treat it as a cut only when the world renders.
- The `rt.builds` line shows with RT off too (all 0).
- The main menu is a video: no world render there.
- Start-up shows an HDD notice, then an Epic sign-in error, because the lab's filter answers 403 to the account lookup. "Continue Offline" in that box goes on. Then a save notice and a photosensitivity
  notice (nothing to accept). After loading, Space starts the world.
- The first world frame stops the render thread for 5 to 10 s while DLSS sets itself up.

**The freeze: what is known**

- **One world frame, not 80** (an earlier version of this note was wrong). The lab's events say `rendering-world` once, at 00:16:06, then `rendering-no-world` at :16 and :17 and `not-rendering` from :18. The camera
  position is the same in all 11 summaries. So after the first world frame the game went back to frames without a world, then stopped. That is either a freeze or a long block in a second loading phase.
- The last present falls between 00:16:16 and 00:16:18. The driver's shader cache was last written at 00:16:15, and no file of the game's after that, saves not looked at. Epic traffic: last at 00:16:03. No log shows a DLL load
  or a thread start at that moment, but none of them records those.
- Two of 100 threads were running, not waiting, 35 s later. Which ones is not known.
- Our `DllMain` turns thread notifications off, starts one thread and waits for nothing. All other start-up work is outside the loader lock.

- The nearest lab command before it was a screenshot about 3 s earlier; the next came about 7 s after.
- Not our locks: the reporter thread took the trace's lock, ours, the log's and the lab channel's every second until the end.
- Not the hooks' signatures, by static check: none of the five functions reads an XMM or stack argument, and no caller uses a returned value.
- vkd3d's 14 "pending command lists" errors are not special: five of six runs of `aw2-ge1119` have 19 to 55 of them (another Proton, no Overlap).
- The core's stall watchdog should have reported this stall 5 s in, and never did. After its 5 s wait it can only block in suspending the render thread, reading it, or looking up module names, which takes the loader lock.
  So the loader lock may have been held by a stuck thread [inference].
- Not known: whether the render thread was inside one of our hooks, and whether the game freezes here without the mod.

The run planned here was made as runs 2 and 3, below.

## Results: runs 2 and 3, 2026-12-29 00:22-00:28 [live], and the freeze's analysis

Same save, settings and keys as run 1.

| Run | Mod | After Space |
|---|---|---|
| r1 | trace on | about 10 s stall, 79 frames without a world, frozen |
| r2 | loaded, trace and stereo off, no engine hook | about 10 s stall, a few frames at most, frozen for 86 s or more |
| r3 | `--no-mod` | cutscene played for at least 40 s; no stall of 4 s or more |

One run each, always in this order. r2 and r3 started from the same vkd3d and driver cache files. No Xid or NVRM line.

**Run 2 froze when a Wine thread died** [live, logs]

- `game.log` ends with `wine client error:284: read: Invalid argument`, written at 00:23:57.027. The last present was at 00:23:57.02 (from the watchdog's log line).
- The host-side capture shows one thread fewer from 00:23:57.8. The one gone (host 1747304, one of the game's earliest) was in a wait during the stall. From then on the main thread spins and the render thread has nothing to do.
- Wine prints that line in `read_reply_data` (ntdll/unix/server.c) when reading the thread's own reply pipe fails, then ends the thread [static]. A pipe doesn't give `EINVAL`. The likely
  reason is that the pipe's descriptor number was closed by other code and reused for something else [inference]. `lab/fdwatch.c`'s test reproduces the same error that way.
- r1 has no such line. The same fault can be silent: if the number now gives an end of file, Wine ends the thread without a message. Not shown for r1.
- r3 has no such line, and none of the other runs on rayblaster has this one. Two runs of `ffxiii-pulse` have a relative, `write: Bad file descriptor`.
- **Who closes the descriptor is not known.** Our DLL makes only Win32 calls, which don't close Unix descriptors directly. Open: something in Wine, the Vulkan driver, the Sight layer or this Proton build that our DLL's
  presence provokes or only makes likelier (it opens and closes files 20 or more times a second), or chance.

**The stall watchdog is not the cause, as far as a test can show** [laptop, same Proton build]. It suspends the render thread during DLSS's `vkCreateComputePipelines`, so it was the main suspect. A small program had its thread
suspended and read the same way about 35,000 times, in waits, clock reads and pipeline compiles of 3 to 4 s: no wrong result, damaged register or hang. Not covered: DLSS itself, and the RTX 5090's driver.
The watchdog's second report stopped short because the module lookup blocked, which fits a lock left held by the dead thread [inference].

**Also excluded**: engine hooks and trace (r2 had none), missing or wrong dxgi exports, a second swapchain, our `DllMain`.

**Next run** (made as r4; the cause is in the last section): the current DLL, everything off, with the watcher.

    lab/slot watch on; lab/slot up; lab/slot run0      # then Continue and Space as before
    lab/slot fds                                       # after the freeze: who closed the descriptor
    lab/slot freeze; lab/slot stop; lab/slot watch off

`fdwatch.log` names the code that closed it. If it freezes with nothing in the log, the descriptor theory is wrong and `lab/slot freeze` gives the game's stacks (`lab/stacks`; run 2's `bt all` never reached the game). If it
doesn't freeze, repeat once: the watcher changes timing. To narrow it down by parts, `MOD=build/variants/{bare,nohooks,nowatchdog} lab/slot run0` launches a DLL that only forwards, one without swapchain hooks, or one
without the watchdog (local builds, not in the repo).

**What else differed in run 3** [lab events, lab source, file times]

- **Runs 1 and 2 were each the first launch in a fresh container. Run 3 was the second launch in run 2's.** Not controlled for; the bisect starts a fresh container every time.
- Same as run 2: DLL override (`dxgi=n,b`), environment (both come from the instance's settings, mod or not), Proton, and the vkd3d and driver caches (last written during run 1). So a cache warmed by run 2 isn't visible in the files.
- Missing: the mod folder's files (`dxgi.dll`, the ini), and with them the mod SDK connection.

**Fallback if the watcher is inconclusive: a bisect** (`lab/diag`, diagnostic builds only, never shipped)

    lab/slot watch off; lab/diag/build        # variants into build/variants; switches come from parts-off.patch
    lab/diag/bisect next                      # the next test and why
    lab/diag/bisect start                     # fresh container, launch; then the menus by `slot key`, looking at each shot
    lab/diag/bisect world                     # Space, 90 s, verdict, down

`TH_DIAG_OFF` turns off `sdk`, `lab`, `config`, `watchdog`, `dxgi`, or `all`. First test: all off. If that freezes: no mod in a fresh container, a DLL that only forwards, DXVK's own dxgi.dll in the game folder, a mod folder
without a DLL. If it runs: all on, then halves. One frozen run counts, clean needs two. A launch takes about 4 minutes (95 s of it menus and loading, 90 s in the world); 2 to 11 launches in the simulations.
Two clean runs still miss a freeze that happens half the time in one case of four.

Tested offline: the decision logic against 12 simulated causes, the verdict on run 2's and 3's captures, and `sdk`, `lab`, `config` off under Wine. Not run: `watchdog` and `dxgi` off (the Wine test has no swapchain), and the scripts against the lab.

## The freeze: cause found, 2026-12-29 01:34-02:05 [live, source, laptop test]

**A bug in Proton's Wine, not in Overlap. Under fsync, a thread that made an alertable wait and then ends closes a descriptor that isn't its own.**

- `get_inproc_alert_fd` (ntdll/unix/sync.c) stores the thread's fsync slot number in `alert_fd`. `pthread_exit_wrapper` (thread.c) closes `alert_fd` as if it were a descriptor. Whatever has that number is closed [source].
- Seen in the game (mod1): thread 690 ended and closed descriptor 131, Wine's reply pipe of thread 241. 37 s later that thread read from 131, by then `/dev/nvidia0`, and Wine ended it. Presents stopped then. In r4 the victim was
  again thread 241 and descriptor 131, by then one of the game's data files; that read gave an end of file, so no message. This also fits run 1's silent freeze [inference].
- Valve fixed it on 2026-11-18 (wine `707bb01fbfc`, "Don't store fsync shm idx in thread data alert_fd, so it is not closed as fd"). The binaries on rayblaster, by disassembly: GE-Proton 11-6, 11-12 and both 11-12-hypxr builds have the
  faulty store; 11-19 and 11-19-hypxr-aw2 don't.
- Only fsync is affected. The lab's container has no `/dev/ntsync`, so all 2,145 lab runs on rayblaster that name a method say fsync. The host has the device; there Proton should pick ntsync [not checked in a real session].
- `lab/alertable.cpp` reproduces it without the game: with fsync and alertable waits Wine threads die, with or without the watcher; with plain waits, or with ntsync, none do.

| Fresh container, same Proton and save | Runs | Result |
|---|---|---|
| mod, fsync | r1, r2, r4, mod1 | 4 of 4 frozen |
| mod, `PROTON_NO_FSYNC=1` | fix1, fix2 | 2 of 2 clean, 75 s past the freeze point (correction below), no wrong close by an ending thread |
| no mod, fsync | nomod1, nomod2 | 2 of 2 clean, but ending threads still closed wrong numbers; none was a Wine reply pipe |

**Why with the mod**: the bug is there without it. Which descriptor is hit depends on how many descriptors and slots exist, and our DLL's files and threads shift those numbers; with it, slot 131 meets a live pipe [inference: the no-mod
log can't show what had number 131]. Another mod, driver or game version could hit or miss just the same.

**Consequence**: `lab/slot run0` now sets `PROTON_NO_FSYNC=1`. The bisect isn't needed. GE-Proton11-19-hypxr-aw2 should do without the switch; not run with the game here.

Pharos held rayblaster's GPU lock for a moment at about 01:36. r4 froze at 01:36:57.3, so close to it, but the other three froze without it.
A second double close, in `crypt32.so` at start-up, showed in most runs, clean ones too. The watcher logs it only when the number isn't open, so whether it ever hit something isn't known.

**Correction (02:30).** The clean runs of that table, r2a below and run 3 did not sit in the live world. Continue leads into a pre-rendered opening: one world frame, then no world renders. They did pass the point where the
frozen runs stopped, just after Space, so the finding stands. For live gameplay: pause, Load, the manual save.

## Results: the trace and a moved camera, r10, 2026-12-29 02:06-02:11 [live]

GE-Proton11-12-hypxr-aw2, fsync off, 1280x720 to 1920x1080 with DLSS, RT, PT and FG off. No freeze, no Xid.

- **One world render per frame**: `F[wh](W() H() E()) P(D)` for about 6,770 updates in a row, one HUD and one present each, all on one thread, 60 fps.
- Opening video, menus and loading: no world render, `F[-h](H() E()) P(D)`. The camera-cut flag is set on every frame while loading. No other order was seen.
- **Moved camera**: moved by exactly what was asked (32.5 and 100 mm, both ways); `off` gives the game's camera back.

Position in the right shot minus the left, by template matching, convergence at 4 m (px at 1920; match 0.87 to 0.99):

| | 32.5 mm | 100 mm | Ratio (expected 3.08) | Depth it implies |
|---|---|---|---|---|
| Far window | +8.5 | +26.4 | 3.09 | 6.5 m |
| Wall clock | +7.7 | +23.5 | 3.07 | 6.1 m |
| Thermos | +1.2 | +4.0 | 3.30 | 4.2 m |
| Stool | -6.2 | -19.2 | 3.09 | 3.1 m |
| Desk, front | -12.7 | -37.8 | 2.97 | 2.6 m |

Signs and ratios are right; the true depths aren't known, the implied ones are plausible. By eye: light patches and shadows stay on their surfaces, nothing is missing at the picture's edges.
An in-world prompt did not follow the separation: 0 px in the left eye at both, 2 and 3 px in the right with as much vertical drift. So **the HUD is placed with the game's camera, at the plane of the screen**, not at its object's depth.
Not covered: reflections, depth of field (off), fast motion.

## Results: GE-Proton11-19-hypxr-r2 with fsync on, 2026-12-29 [live]

Our mod, a fresh container each, trace and stereo off until past the freeze point. The log says `fsync: up and running` in all three.

| Run | Result |
|---|---|
| r11 (r2a), 02:11 | Clean past the freeze point; opening video only |
| r12 (r2b), 02:14 | **Void.** First picture after 135 s, then a black screen for at least 90 s from the Epic sign-in, one thread at 128 % CPU. No wrong close, no error, no Xid. Cause unknown; the menu script's output was lost |
| r13 (r2c), 02:24 | Clean: usual start-up, then the manual save, live world at 60 fps, one world render per frame |

No ending thread closed a Wine pipe in any of them. So the freeze did not come back in two usable runs of two, and **r12's black screen is open**: once in three starts on r2, not seen in our runs on 11-12. The instance stays on r2.

### r12's start against the other runs

2026-12-29, from the saved logs only. Seconds after the game's start:

| Run | Swapchain | Telemetry name lookup | First Epic connection | Sign-in finished |
|---|---|---|---|---|
| r1, r2, r4, r10 | 28.5, 23.7, 39.1, 25.3 | 61, 41, 61, 46 | 40.0, 34.8, 50.2, 36.4 | 41.2, 35.9, 51.3, 37.5 |
| r11 | 26.0 | 46 | 37.5 | 38.6 |
| **r12** | **135.0** | 61 | 146.3 | 147.4 |
| r13 | 24.3 | 46 | 35.3 | 36.4 |

- **It diverged before any sign-in**, between 0.5 s (our DLL loaded) and the swapchain. The first Epic connection comes about 11 s after the swapchain in every run, r12 included, so the sign-in can't have caused the 135 s.
  Part of the game ran on meanwhile: the telemetry lookup came at 61 s.
- **Then a second time, after the sign-in.** It got the same kinds of answers in the same order as in r13. Every run stands still for about 5 s right after it; in r12 that never ended. One thread, the first new one after the wait, ran at about
  130 %. In r13 the same thread is the busiest too while loading (92 to 130 %), but finishes.
- **Our mod had hooked nothing in the engine**, in none of the three; only the dxgi proxy, its config and its log were active. r11 and r13 had the same.
- Host load, free memory and video memory were alike. The one difference in the logs: only r12's vkd3d merged an old write cache ("Read-only cache is out of date"), in 3.4 ms, after the wait. One case, so a weak lead.

**What would tell Proton from the sign-in**: thread samples and stacks at both points, no swapchain after 75 s and no present for 20 s after the sign-in. Frames in ntdll, Wine or the driver point one way, frames in Epic's SDK the other. `lab/slot`
now takes them by itself. After that: the same start without our mod, without the vkd3d cache, and on 11-12. The sign-in itself stays untouched.

## Step 3 procedure: two world renders

Rules of section 0. **Launch only when the coordinator says rayblaster is free.** RT, PT, FG off, DLSS on; GE-Proton11-19-hypxr-r2 with fsync on (`run0` picks that from the instance's Proton).

**The build is frozen**: 1d7734f in `build/release/1d7734f` (dxgi.dll sha256 `8ae5108e99bda7bd...`), stages 0 to c. `run0` launches that folder and no other unless `MOD=` says so; `build/alan-wake-2/mod` is whatever was built last.
Stages d and e are in later builds: a launch of their own, `MOD=$PWD/build/alan-wake-2/mod`, only after a to c are clean.

    lab/slot check; lab/slot up; lab/slot run0              # pair = 0
    # menus by `slot key`, looking at each shot: Load, the manual save (Continue leads into a video)
    lab/slot trace; lab/slot eye left 32.5                  # one render; reference picture
    lab/slot stage 0                                        # log: "both eyes in one frame: ready", "one render per frame: stage 0"
    lab/slot stage a; lab/slot stage b; lab/slot stage c    # each: 60 s, screenshot, call order; look before going on
    lab/slot pair room                                      # left | right, one eye at a time
    lab/slot stop

**It stops by itself** and then refuses every later step (`build/slot/ABORT` says why):

| Seen | What happens |
|---|---|
| Xid or NVRM line in the kernel journal | Game and container down at once; the lines with their times in `gpu-faults.log`. `stop` asks the journal again for the whole time since `up` |
| The person starts a game, or no answer about that three times | Down at once |
| No swapchain 75 s after the start (slowest good start 44 s), or nothing presented for about 20 s (longest good pause 7 s) | Thread samples, screenshot, every thread's stack, logs into `hang-TIME/`, at most 2 minutes, then down |
| Nothing brighter than 6 % on screen for 60 s | The same |

`lab/test` checks this with stand-ins for ssh and Quiver. It drove r14 to r16; none of the three limits was reached. In r16 it called a crashed game "clean" (fixed: no answer to `calls`, or a fault in the log, now stops the walk). The limits come from r1 to r13; `START`, `STALL`, `BLACK_S` and `HANG_S` change them.

`slot pair NAME` cuts off the edges, where the HUD and subtitles are. It can't know what the scene shows: stand still in an empty spot, and look at the file before it goes anywhere. `slot pair NAME packed` takes both eyes from one shot (stage e).

| Look for | Expect |
|---|---|
| Call order | `F[wh](W() W() H() E()) P(D)` |
| `pair=` line | pairs rising, history restarts not rising while standing still, stores skipped = pairs (stages b, c) |
| Log | three "pair N" blocks per launch, each ending in "both done". A block without it names the call that hung or crashed |
| Picture, a and b | Like the reference but for noise. Moving things must not smear in b |
| Picture, c | The shown eye like the one-render picture of that eye |

Then at stage c: `mode=right`, `mode=off`, `mode=left`, `pair=0`, `pair=1`, the pause menu, and **10 minutes with one area change**. Pass: no hang, no Xid, no "took over 2 s".
On a hang: which stage, the last log line, what `hang-TIME/` holds. No relaunch.

**Stages d and e (later build; since the first package `mode=sbs` does what `mode=left`, `pair=1` did).** d: `slot stage d`; shadows and light shafts must not flicker more than in one-eye mode. e: `slot opt output=hsbs`, `slot stage e`: log "both eyes in one picture: ready" and "the picture holds both eyes"; `picture=` line with
failed 0; left eye in the left half, HUD in both, the whole picture squeezed (not its left half cut off); then the pause menu and `mode=off`. `output=sbs` last, set before the start together with `mode=left`, `pair=1`, `stage=e`.

## Results: step 3, r14 to r16, 2026-12-29 05:58-06:34 [live]

GE-Proton11-19-hypxr-r2 with fsync, 1920x1080@60, DLSS on (render 1280x720), RT, PT, RR and FG off. LD_PRELOAD fdwatch still set, as in r11 and r13.
Three starts, no black screen like r12's: swapchain after 28, 44 and 38 s, pauses of 4 to 6 s at the start in r14 and r15. No Xid or NVRM line in the kernel journal of any run.

| Stage | Run, build | Two renders per update | Result |
|---|---|---|---|
| 0 | r14, 1d7734f | none | Hooks ready |
| a | r14 | about 3,900 pairs, 1 min | Clean. The picture is like the one-render reference |
| b | r14 | about 6,100 pairs, 1.7 min | Clean, stores skipped once per pair |
| c | r14 | about 38,200 pairs, 10.6 min | Clean, with the switches, the pause menu and an area change |
| d | r15, 7fa0a9d | about 5,900 pairs, 1.6 min | No fault. Flicker not settled, see below |
| e | r15 | - | Refused itself: MinHook can't hook "set viewport" (VEX prologue). One eye shown, game fine |
| e | r16, 31bbd7f | 0 | **Crashed as it switched on**, 06:33:55 |

- Call order from a on: `F[wh](W() W() H() E()) P(D)`. 60 updates/s, the display's limit, in every stage; not a measure of cost (no GPU lock, no uncapped run).
- History restarts: one per switch (mode, pair, stage), none while playing. Resets repeated: 0.
- **Area change** (r14, at c): on foot from the office through the hall, then two loads of other saves (a forest checkpoint, which begins with a video, and the Lake House). No second render during video and loading; pairs resumed by themselves.
- **Per eye** (c): left and right show the shift expected, more for near things, HUD at the same place in both. In the Lake House the red light differs between shots; it turns, and does so in one eye and with `pair=0` as well.
- **d, flicker**: eight shots a second apart, still camera, office. Mean difference between shots 0.51 to 1.12 (of 255) in one set at d against 0.59 to 1.28 with `pair=0`; another set at d, 4 s after the switch, 0.59 to 3.23. Shots a second apart
  can't show frame-to-frame flicker. Not judged.
- Not seen: a cutscene with depth of field, frame rate without the 60 Hz limit, `output=sbs`.

**The crash in r16.** `fault: 0xc0000005 on thread 812 at overlap+0x2da37, reading 0x70`, the renderer's thread, 11 ms after "both eyes in one picture: ready", in `picture_refusal`: our code, before any drawing. `context()` read the thread's block one
pointer too deep: `gs:58` is the list of blocks and its first entry the exe's block, which the game uses directly (0x2025567). We took that block's first word, zero, as the block, and read its ready flag at +0x70. No test ran that file.
Fixed in the build after r16, **not run in the game yet**; `test/engine_test.cpp` runs the real `picture_engine.cpp` under Wine and crashes with the old line put back.

## Results: e, flicker, fog, r17, 2026-12-29 07:16-07:41 [live]

Build 9f0c112, output hsbs, otherwise as r14. No fault in the log, no Xid or NVRM line. The laptop's link to rayblaster dropped again and again and its session was killed once (07:27), so the run stood still for minutes at a time, and from 07:35 a script on
rayblaster itself did the steps. The guard was gone from 07:27 to 07:30 and often had no answer after that.

- **Stage e works.** About 17,600 updates with both eyes in one picture (4.9 minutes), 2,445 with one picture twice (menu, video, loading), failed 0, 60 updates/s. Left eye in the left half, right in the right, squeezed and not cut off, HUD and pause menu in both.
  Switched ten times (`pair`, `mode`, `stage`), pause menu, about two minutes of walking and turning, one load of another save.
- **With `pair=0` at stage e the picture is the game's own**, not packed.
- **Flicker at d: none** beyond one-eye mode. 30 consecutive frames each, office, camera still, right half of the view (`lab/flicker`, change undone in the next frame, of 255):

| | step | back | worst |
|---|---|---|---|
| left, one render | 0.058 | 0.014 | 0.087 |
| left, c | 0.063 | 0.014 | 0.093 |
| left, d | 0.060 | 0.013 | 0.090 |
| right, one render | 0.082 | 0.014 | 0.082 |
| right, d | 0.061 | 0.014 | 0.093 |

  At e the halves gave 0.015 and 0.016. This says nothing about shadows in motion, and c shows no flicker here either, so the scene doesn't show what d was made for.
- **Bug: the eye rendered last lacks two effects.** In the Lake House save the wavering distortion of the picture and the glow around the lamp are in the half rendered first only: the right with `mode=left`, the left with `mode=right`. One-eye mode has both. So they
  follow the order, not the eye. **It was probably already so in r14 at c**: the shown eye lacked the distortion that `pair=0` had. "Like the one-render reference" above holds for the office only.
- **The shared fog volume isn't visibly off.** Mean level of the half rendered first against the other, same frames, away from the lamp: 0.97 to 1.07 in two places, 1.07 and 1.17 in one nearer the glow. At the lamp 1.24 and 1.55, which includes the missing glow. A dark corner at the right, inside the
  distortion, gave 1.4 to 1.5. Nearby fog while moving wasn't looked at.

Still open: `output=sbs`, depth of field in a cutscene, frame rate without the 60 Hz limit.

## Results: launch A, first try, r18, 2026-12-29 09:02-09:07 [live]: void

Build 7db69d1, GE-Proton11-19-hypxr-r2, hsbs. **3D never came on**: the mod mistook the HDR setting for FSR frame generation (STEP3.md, "Frame generation"). Nothing about stage f, the effects or the close-up limit was tested. Usable:

- The start: first frame after 3.9 s, all hooks installed, no fault, no crash, no Xid. The hooks do no harm with one render per update.
- The cutscene signal: "yes" in the in-engine scene in a car, "no" with the signal alive in play, walking, next to another person, and in the pause menu. No conversation was tried.
- Continue leads to an opening video, then that scene (about 158 s after the start): it has close-ups of faces, so it does for steps 8 to 11.
- The guard on rayblaster worked, and in a drill took the instance down by itself.
- HDR can't be switched in the game's menu on the lab's display.

## Results: launch A, r19 to r21, 2026-12-29 09:20-09:53 [live]

r19 and r20 (4d46dc0) were ended by our own scripts before the world was drawn and say nothing. **r21**: build d40ac89, GE-Proton11-19-hypxr-r2, **ntsync** (r13 to r17 ran on fsync, r18 to r21 on ntsync), hsbs, 13.5 minutes, no Xid. Ended by a crash at f.

**Depth** (`lab/depth`, shift between the halves in pixels of a half, 960 wide; Lake House, standing still, nearest and farthest 5 %):

| | wall, 32.5 mm | wall, 100 mm | lamp, 32.5 mm |
|---|---|---|---|
| e | -22, +8 | -70, +21 | -24, +10 |
| f, effects_once 0 | -23, +7 | -67, +23 | -24, +11 |
| f, effects_once 1 | -24, +7 | -72, +21 | -24, +10 |

So Aberrant's fault (the same view twice with effects_once) isn't here.

- **At f the distortion and the lamp's glow are in both halves**, with effects_once 0 and 1, and look like the one-eye pictures. At e they are in the right half only, as in r17.
- Flares: 5263 in both renders, queries drawn 5266 and 5260 times by the two eyes. A lamp that the hand hid from one eye kept its glow in both ("lights only one eye saw" 678).
- effects_once 1 leaves out about 22 commands per pair ("mixed" 0). Whether 0 plays effects too fast isn't decided: the game's own light flicker and shaking hide it in tapes of all modes.
- **Crash at f**, access violation at 0x23933a3, when the first checkpoint's opening video gave way to the scene in the engine. Cause and fix: STEP3.md, "Effects that only the first render draws", 1. The video itself, shown twice side by side, was fine.
- In hsbs the mouse pointer in the game's menus belongs to the full-width picture: an entry shown at 0.04 of the display's width takes a click at 0.085.
- Not reached: the close-up limit in a cutscene, depth of field, moving fog, a conversation.

## Results: launch D, `overlap-sync` r1, 2026-12-29 10:07-10:46 [live]

Build 303678b (0.1.4), the person's Proton build GE-Proton11-12-hypxr-aw2, **ntsync** (read from the game's open files at the start, middle and end), hsbs, 39 minutes, no freeze, no crash, no Xid. The same Proton build with fsync froze 4 of 4 runs.
One run. Not checked: which wait method a normal Quiver session on rayblaster uses. The host has `/dev/ntsync`, open to all.

- 3D off 10:10-10:21, in the opening and then walking and turning. Then stage e, about 24,500 pairs (7 minutes), and stage f, about 36,000 pairs (10 minutes), failed 0, 60 updates/s.
- **The crash of r21 didn't come back**: at f the first checkpoint's opening video gave way to the scene in the engine three times, and play went on.
- **Close-up limit in a cutscene** (that scene, f, 32.5 mm, `lab/depth`, nearest 5 % in pixels of a 960 px half; the two replays are up to 0.4 s apart):

  | scene time | 64 s | 65 s | 66 s | 67 s | 68 s | 69 s | 70 s, play |
  |---|---|---|---|---|---|---|---|
  | `max_crossed=0` | -36 | -48 | -47 | -95 | -66 | -41 | -16 |
  | `max_crossed=3` | -28 | -31 | -33 | -28 | -29 | -28 | -17 |

  3 % is 29 px.
- The game's cut flag (0x38a4962) is up on 30 of 60 updates a second for the 8 seconds of that scene, with 3D off too. The limiter took each for a new shot: the limit held, but the separation moved in 46 steps, each a restart of the picture's history. *Fix in 0.1.5, stand-in test only:* the flag counts only when it was down for 0.25 s before.
- Fog in the forest at f, camera still: change from frame to frame 0.133 in both halves, undone the frame after 0.023 in both (one eye alone: 0.155 and 0.153, 0.025 and 0.024). Camera moving: 2.76 and 2.75, 0.92 and 0.92. No flicker in one half only.
- `slot depths` can't tell at 100 mm in the forest: under a third of the tiles are found in the other half.
- The log says "no 3D: a function it needs wasn't recognised" once when 3D is first turned on in a running game, 16 ms before "3D is possible now". Harmless.
- The stretch at e ran without the close-up limit: `slot depths` had left `max_crossed` at 0. It goes back to the shipped values since 0.1.6.
- Not reached: a conversation, depth of field looked at up close, whether effects play too fast at effects_once 0.

## Results: launch E, `overlap-long` r1, 2026-12-29 13:41-14:15 [live]

Build 3812be8 (0.1.6) as shipped, `mode=sbs` the only change to the picture; GE-Proton11-12-hypxr-aw2; the person's own picture effects on (depth of field, motion blur, film grain, vignette, lens distortion), RT, PT, RR and FG off, DLSS, HDR on; 1080p60. 34 minutes, no freeze, no crash, no Xid.
With launch D that makes two clean runs of this Proton build on **ntsync** (`/dev/ntsync` open in the game at 13:41, 14:11 and 14:15; 1814 ntsync entries in wineserver's list, so the command in section E works).

- Stage f throughout: about 81,600 pairs (23 minutes), failed 0, median 60 updates/s. No picture stood still for 5 s after the start of the first world.
- **The scene that crashed r21 passed four times.** History restarts per pass: 0, 1, 1, 1 (0.1.4: 46), and the separation glides from 32.5 to about 9 mm and back. Near stays at -27 to -33 px.
- The repeated cut flag came in passes 2 to 4, after a load from the pause menu, and not in pass 1, straight after the start.
- **Depth of field**: at two moments of that scene's close-up the face is sharp to its edge and the background blurred, the same in both halves. No shifted cut-out as in Control.
- **Conversation** (sheriff's station, play camera, two people): depth right (-36, +3 px), prompts and goals in both halves. The limit does nothing there, as meant: in play it is 2.5 times looser. A prompt cut off at the right edge is so with 3D off too.
- Not seen: a conversation with the game's own close-up cameras; whether effects play too fast.
- The laptop's connection held. Fetching a picture through Quiver took up to 30 s at times (0.7 s on rayblaster itself), so only 2 pictures of pass 3.

## One black half at a fade: Overlap has the fault too, 2026-12-29 [static; not seen in the game]

CONTROL Resonant showed it: at the cut from its opening scene to play one half is black for up to a second while the other shows the room. Its cause (found in the game by the Aberrant work): fades are shapes queued once per update, and only one eye's render draws them.

**Here the outcome is the same, by another way.** Each update the game works out its fade colour (0x1f0a3b0) and, unless it is fully clear, queues a rectangle over the whole picture with "over the UI" as its time (0x1f0ab90). The HUD call (0x223aa00) draws the queue (0x2208f70) under and over the UI. The queue isn't used up: the end of the frame empties it, once, after both eyes.
But the HUD call runs once and draws on the shown eye's picture; up to 0.1.6 we repeated only the UI on the other one. So **in 0.1.6 every fade to or from black, and every other shape under or over the UI, is in the left half only**; the right shows the room. The black half is the correct one. Updates with one render (menus, videos, loading) are right.

- An earlier version of this section called it unlikely, because the UI's own fade reaches both halves. That missed this second fade.
- None of the 290 saved pictures with two halves shows it. They are at least 0.5 s apart, and no cut from the scene to play was caught.
- **Fix in 0.1.7**: the shapes are drawn on the other eye's picture as well, in the same order (under, UI, over). `test/engine_test.cpp` fails without it. Not run in the game; launch G checks it.
- `slot strips NAME SECONDS` records 8 lines of every presented frame for up to 30 s and `lab/halves` names each frame with one black half [offline tests only].
- The HUD call's other single step (0x21c1b90 on `RI+0x1c0`) draws nothing: it calls 0x21c18f0, the video streamer's "next pictures" that we already hook, for location 2, the HUD's videos. The pictures go to textures that both eyes use [static]. Launch G looks at a video in both halves all the same.

## Results: launch G, two parts cut short, 2026-12-29 15:50-15:55 and 16:09-16:15 [live]: the fade is still open

a366e72 (0.1.7), GE-Proton11-12-hypxr-aw2 on ntsync, hsbs, f. r1 was taken down on request; r2 by the guard, 1.2 s after the person started a game. No fault, no Xid. First runs of the strip recorder in the game: it works.

| Recorded (`lab/halves`) | Result |
|---|---|
| the first save's opening video, 8 s | the same picture in both halves, 480 of 480 frames |
| video to the scene, twice, 30 s each | two views from the cut on; never one half black or much darker |
| the whole scene and its cut to play, then 30 s of play (3,513 frames with two views) | the same. **The game shows no black at this cut**, so it can't test the fade's fix |

**The fix in 0.1.7 hasn't met a fade yet**, nor has the fault in 0.1.6 been seen. Next time straight to places that should have one [not known]: the start of play after a load (Load, the station save), being killed, a change of place in the station save. A test counts only if frames darken in both halves while there are two views.
Not reached: fight, conversation.

## Results: launch P, `overlap-perf` r1, 2026-12-29 18:25-18:44 [measured, under the GPU lock]

3812be8 (0.1.6, the installed build), GE-Proton11-12-hypxr-aw2 on ntsync, RTX 5090, 3840x2160, DLSS from 1920x1080, hsbs, SDR, RT, PT, RR and FG off, the person's picture effects, vertical sync off, no frame limit. First save's start of play in the forest, camera still. 5 rounds of 20 s, medians; noise 0.1 %.

| | fps | slowest 1 % | ms | ms p99 | card W |
|---|---|---|---|---|---|
| 2D (mod loaded, 3D off) | 110.5 | 96.1 | 9.05 | 10.08 | 481 |
| 3D, f | 57.7 | 52.8 | 17.33 | 18.48 | 515 |
| 3D, e | 58.9 | 53.9 | 16.98 | 18.07 | 522 |

- 3D costs 8.27 ms a frame, 52 % of the 2D rate; f costs 0.35 ms more than e. At this size and place 3D doesn't hold 60, the person's limit.
- One place only. Other places, HDR and 0.1.8 aren't measured; nothing in 0.1.7 and 0.1.8 is known to change the cost.
- 0 as `m_eTargetFrameRate` means no limit: confirmed, 2D ran at 110.
- 3D on, judged: near -30 px, far +20 px at 3840, two views. No Xid, no fault. Pictures before and after agree (0.016): the camera stood still.
- `perf run` stopped twice by itself: the bench waits for a config line that a first variant equal to the current state never writes, and a screenshot right after it gave no answer for 90 s. Both handled in the script; the numbers were read from the bench's own file.

Launch G, r3, 18:24:26-18:24:49: closed on request after 25 s, 3D never on. 47cd913 starts, says "mono", no fault. The fade, the fight and the conversation are still open.

## Results: launch G, `overlap-long` r4 and r5, 2026-12-30 10:26-11:12 [live]

47cd913 (0.1.8) as shipped, GE-Proton11-12-hypxr-aw2 on ntsync, 1080p60, DLSS from 720p, RT, PT, RR and FG off. No Xid or NVRM line (kernel lines from 08:17 to 11:12), no fault, no stall with 3D on.

r4: stopped by our own guard at the game's "no connection" box, which draws nothing until it is answered. Since Quiver r2828 [by the dates; the box itself is still 640x250] its picture is 1920x1080, so `menus` didn't know it. Both forms are known now, and before 3D the guard looks at the screen before it calls a stop a hang.

r5, 36 minutes, 88,196 pairs (25 minutes with 3D), failed 0. Ended when the person wanted the machine.

| | Result |
|---|---|
| **Fade from black after a load** (earliest save; the third chapter) | two views, both halves equally bright all the way up, about 1 s: 6.28/6.29, 10.54/10.51, 15.54/15.45, 25.10/24.98; 8.20/8.36, 20.05/20.32, 33.23/33.53. Not known: whether this fade is one 0.1.6 gets wrong. A run without the fix at the same place would say (7a98827: 0.1.6 with the recorder) |
| Recordings, 14 of 20 to 30 s: cuts, loads, exit to the menu, chapter starts, a scene | no half black or much darker while the other shows a picture. In the first one the uneven frames are the full-width video before the first pair |
| **Layout** | "mono" and full-width menus and video with 3D on, "hsbs" with the first pair; stays through pause menu, load lists, five loads, exit to the main menu; `mode=off` there: "mono", full width at once; on again: still "mono" until the next pair. No change in between |
| **A scene with its own cameras**, close-ups and blur (Night Springs, episode 1) | "cutscene yes"; near -13 to -22 px; separation glides from 32.5 to 2.45 mm at the closest; the person's edge sharp and the background blurred right up to it, the same in both halves |
| Conversation in the play camera, prompts, goals, menus | in both halves, prompt at the same height |
| Prerendered videos | the same picture in both halves |
| **Update rate** | median 60. **About 42 a second for two and a half minutes** at the start of chapter "Return 7" (10:56:47-10:59:20) and for some 20 s of the load before it. Not explained: it stayed at 37 for a moment without a world too, other work ran on the machine that morning, and 2D wasn't measured there |

Not reached: a fight, being hit, dying, a video on a screen in the world.
For the next time: the pause menu's Load list has Chapter Select (hold space; only in our copy). Drive with one script on rayblaster (`lab/walk`): calls through the laptop hung for up to 100 s, `slot stop` among them, which now takes the instance down first and over there.

## Results: the timing slot, `overlap-long` r7 to r9, 2026-12-30 15:42-16:10 [measured, under the GPU lock]

c96e049 (0.1.8 with the profiler), GE-Proton11-12-hypxr-aw2 on ntsync, 1920x1080 at 240 Hz, DLSS from 720p, no vertical sync, no limit, RT, PT, RR and FG off. Start of chapter "Return 7", nobody moved. Medians of 3 rounds of 20 s. rayblaster otherwise idle: every round "quiet", 0.6 to 0.8 of a core used by others, the user out, screens asleep, the video wallpaper paused (it already was). No Xid or NVRM line in three launches.

| | 2D fps | slowest 1 % | ms | 3D fps | slowest 1 % | ms | 3D of 2D |
|---|---|---|---|---|---|---|---|
| r7, as shipped (all 32 processors) | 75.7 | 63.5 | 13.2 | 42.4 | 35.8 | 23.6 | 56 % |
| r7, `perf cache`: all 32 | 75.8 | 63.5 | 13.2 | 42.3 | 36.7 | 23.7 | 56 % |
| r7, `perf cache`: affinity moved live to the 16 with the large cache | 96.3 | 85.2 | 10.4 | 54.1 | 48.7 | 18.5 | 56 % |
| r8, launched with `PROTON_CPU_TOPOLOGY=16:0,...,7,16,...,23` | **100.7** | 88.6 | 9.9 | **55.6** | 49.6 | 18.0 | 55 % |

- **82 and 47 (r6) are not confirmed**: 75.7 and 42.4, 8 to 10 % less, twice in the same launch. The ratio is the same. Why the level differs isn't known: another build (the profiler, idle here), and r6 didn't record where the busy thread ran.
- **The large cache brings +27 % in 2D and +28 % in 3D** live, +33 % and +31 % when the game is launched for it (another launch, so that extra part is less certain). Without it the busiest thread runs on the half with the small cache: at most 10 % of the samples on the large one. 3D still stays under 60 here.
- **The second eye** [profiler, 10 s each, all 32 processors, it slows the game by 7 to 9 %]: 25.3 ms an update, first eye 13.9, second 10.3, our own work and the rest about 1. 2D: 13.5 for the world. The renderer's thread doesn't wait (0.01 ms): it's all processor work, and the second eye costs 74 % of the first.
- It isn't one thing. The second eye's 10.3 ms are the same passes at 0.6 to 0.9 of the first eye's time: 9.8 in running the frame's passes (0x22cf3d0), of these 2.3 in 0x22cd530, 1.7 in the scene update (0x2233b20), 1.0 in 0x2257ee0, 1.1 in 0x22cdf00.
- **One candidate to save**: 0x22ff820, 1.5 ms in the second eye, copies the same descriptors into the same frame slot as in the first (STEP3.md) [static]. Skipping it would bring at most 6 % in 3D. Not tried.
- The other 30 or so workers use about 4 ms each an update in the kernel and wait 90 % of the samples.

**The fade (r9, 7a98827: 0.1.6 with the recorder, 1080p60)**: earliest save, fade from black into the world. **0.1.6 gets it wrong**: 35 frames with the left half black while the right shows the picture (mean 0.0 against 45.3), then 20 frames with the left darker (11.0 against 26.3). 0.1.8 showed the same fade alike in both halves in r5 (6.28/6.29 up to 25.10/24.98). So the fix of 0.1.7 is confirmed in the game at this fade.

## Results: the slow chapter start, `overlap-long` r6, 2026-12-30 12:08-12:20 [measured, under the GPU lock]

47cd913 (0.1.8), Proton and settings as in r5, but 1920x1080 at 240 Hz, no vertical sync, no frame limit, vkd3d's messages off. Start of chapter "Return 7", nobody moved. `quiver lab bench`, 2D, 3D, 3D with our trace on in turn, 3 rounds of 20 s. Quiver r2840 on rayblaster; `QUIVER_REPLAY_CAPTURE_SOCKET` was not in the game's environment, so no 3D replay was recorded. No Xid or NVRM line.

| Rounds without the film job | fps | slowest 1 % | ms (median) | ms p99 |
|---|---|---|---|---|
| 2D (rounds 1 to 3) | 82.5 to 82.8 | 67 to 68 | 12.0 to 12.1 | 14.2 to 14.5 |
| 3D, f (round 1) | 46.8 | 37.6 | 21.2 | 25.6 |
| 3D with the trace (round 1) | 46.8 | 39.8 | 21.3 | 24.5 |

- **3D is the cause of the missing 60**: about 9.3 ms more a frame, 57 % of the 2D rate. Only round 1 of 3D is free of the film job, but our log shows the same 46 to 48 updates a second without the bench for 70 s in one go and after two more switches between 2D (82 to 83) and 3D. The trace costs nothing measurable.
- **The processor is the limit, not the card** [measured, `perf threads`]: one thread of the game is at 97 % in 2D and in 3D, the card at 48 % and 55 to 60 %. That it is the thread that renders the world, which does it twice in 3D, is an inference. Some 30 workers take 22 to 31 % each, three quarters of it in the kernel, with about 1200 waits a second each.
- **The other 3D rounds are void** (`perf report` says so): 30.3 and 41.5 fps, with the trace 25.4 and 19.8. In exactly those stretches another session's video analysis ran on rayblaster (four, then five processes at idle priority; 12:13:50-12:14:34 and 12:15:23-12:15:57, 3 min 50 s of processor time each [system journal]). 3D fell to 25 and 16 to 21 updates a second, the card's power from 254 to about 130-170 W. No 2D round fell into them, so how much they cost 2D isn't known. The GPU lock doesn't keep the processor free.
- **All timings from 12:06 to 12:18 are provisional, 82 and 47 included.** Another session (Quiver's) worked on rayblaster; its own list against our rounds (window ends = the sample files' times, each 20 s long):

  | Round | 2D | 3D | 3D with the trace |
  |---|---|---|---|
  | 1 | 12:12:01-12:12:21, **single processes** (stills, one at a time, 12:10:50-12:13:00) | 12:12:27-12:12:47, **single processes** | 12:12:54-12:13:14, single processes for its first 6 s |
  | 2 | 12:13:21-12:13:41, nothing on the list | 12:13:47-12:14:07, **film job** (4 to 5 processes) from 12:13:50 | 12:14:14-12:14:34, **film job** |
  | 3 | 12:14:41-12:15:01, **single processes** (12:14:40-12:15:00) | 12:15:08-12:15:28, **film job** from 12:15:23, nothing before | 12:15:35-12:15:55, **film job** |

  So the round 1 called undisturbed above isn't. `perf threads` (12:16:11-12:16:50) had single stills (12:16:15-12:17:45). The 70 s of log (12:17:28-12:18:38) had them for the first 17 s; 46 to 48 updates a second before and after 12:17:45 alike. The two switches between 2D (82 to 83) and 3D (46 to 48) at 12:19:00-12:20:10 lie outside everything on the list, but come from our log, not from the bench. The baseline is to be measured again, three clean rounds each, before the cache test.
- **This morning**: the 28 to 49 a second in the load before (10:54:45-10:55:05) fall into such a job as well (10:54:24-10:55:14). The 42 in the chapter itself (10:56:47-10:59:20) don't fall into anything on its list; what separates them from today's 47 (vertical sync and the limit of 60, vkd3d's messages, the rest of the machine's load) isn't measured.

## Results: the user's setup, `overlap-long` r12 to r17, 2026-12-31 [live; frame rates measured under the GPU lock]

3840x2160@240 HDR, DLSS from 1280x720, path tracing 4 with Ray Reconstruction, half width, frame generation 4x, GE-Proton11-12-hypxr-aw2, the user's processor topology,
a copy of a current save. r12 was 3be81eb; faults found there and later were fixed on the way: r13 08acba2, r14 0be09d8, r15 b36b979, **r16 and r17 dde1aee**. Shifts in % of the width, + = in front of the screen.
No Xid, NVRM line, GPU fault or freeze in any run; `failed 0`; 15 to 17 GB on the card.

| What | Result | Run |
|---|---|---|
| Start, 3D by itself, 4 pictures a pair | yes | all |
| 21 minutes in play, 16 of them walking | guard saw nothing, separation 32.5 mm, no empty reading | r16 |
| Case board: wood, circle, clue at the lower edge, HUD | -0.15, -0.10 to -0.16 in each of 2400 pictures while zooming, +2.99, 0.00 | r13; wood -0.14 r16 |
| Map: map, circle, arrow | -0.13, -0.10, -0.11; zoom and pan 0.00 to -0.21, one picture -0.36 | r13 |
| Evidence: icons / objects, circle, COLLECT | +1.55 to +2.45 / +1.87 to +2.55, +1.75, +1.92 | r14; icons and circle the same r16 |
| Talk: words, key | +2.19, +2.15 | r16 |
| Held view | evidence zoomed in +3.06 to +3.46. With `max_crossed_held` at 1.5: separation 32.5 to 18.65 mm, lower part +2.41 to +1.34, icons with it; at 5 back to +2.42 | r14; r16 |
| Panel | text 0.00, the blur in it a different one in each eye (picture; the shift isn't measurable) | r14 |
| Pause | background +1.52, table +0.81, trees -0.83 as in the world, menu 0.00, brightness 532.3 / 532.6; submenus, after a load, new DLSS mode, frame generation off and on | r13, r14 |
| Aiming a pistol | stays "play" | r16 |
| Close-up scene | face +2.84 (would be 13.9), background 0.00 | r14 |
| 1800 pictures while turning | no half black or darker alone | r14 |

**Frame rate** (r17, no limit, no fault reports, standing at one place with a tutorial panel up; pairs a second): 2x 51.3 (40 s, 51.1 to 51.5; card at 93 %), 102.6 shown.
4x about 45 (25 s, 44.4 to 45.5), about 180 shown: **4x costs about 12 % of the base rate** there. The 4x row is weak: r17 was ended in it, by the guard, because the user started a game. Done properly on 2027-01-02, next section.

**Not reached**: the text over evidence (its counter stayed 0), a padlock or another object in the hand. **Seen, not ours** (inferred): with frame generation, text that stands on a place smears in some generated pictures while the camera sways.

## Results: 0.3.0 against 0.2.0, and where the GPU time goes, `overlap-long` r18 to r22, 2027-01-02 08:48-09:30 [measured, under the GPU lock]

The user's setup as in r12 to r17, but no frame limit and no fault reports. Same save, same spot, camera still, a tutorial panel up. Our trace on in every row (it holds the counts). Rounds of 20 s.
Rates are pairs a second. The card was the limit in every row (88 to 94 %). No Xid, no freeze, nobody played, no other program over 40 % of a core in the samples.

| Launch | Build | Rounds at 4x |
|---|---|---|
| r18 | 0.2.0 (541ac74) | 45.9 45.8 45.8 |
| r19 | 0.3.0 (9608258) | 45.7 45.7 45.6; `ui_panels=0`: 45.9 45.9 |
| r20 | 0.2.0 | 46.0 45.9 45.9 |
| r21 | 0.3.0 | 46.0 45.9 45.9 |

**0.3.0 is as fast as 0.2.0**: medians 45.8 and 45.9, the launches of one build differ as much. In r21 in the evidence view (icons and circle on, frame generation off), one round each: 60.5, `ui_markers` and `ui_circle` off 61.3, on again 60.5: 1.3 %, 0.2 ms, only while markers are up.

| 0.3.0, r21 | Base | Shown | ms a pair | Rounds |
|---|---|---|---|---|
| Frame generation off | 57.8 | 57.8 | 17.3 | 2 |
| 2x | 51.8 | 103.6 | 19.3 | 2 |
| 3x | 48.1 | 144.4 | 20.8 | 2 |
| 4x | 45.9 | 183.7 | 21.8 | 3 |
| Off, 2D | 84.4 | 84.4 | 11.8 | 2 |

**GPU time by list** [r22, vkd3d's queue profile, `lab/gpulists.py`, about 1200 updates each; the profile itself costs 2 %; frame generation off; not under the lock except the rate]. ms, medians. What a list holds is inferred from what changes with the settings.

| List, in the order of a render | 2D | First eye | Second eye | 3D more than 2D |
|---|---|---|---|---|
| Start of the second render; no such list in 2D; contents unknown | | | 0.61 | 0.6 |
| Short first list | 0.45 | 0.44 | 0.40 | 0.4 |
| Next list, hardly smaller with half the pixels: geometry, shadows (guess) | 1.55 | 1.43 | 1.22 | 1.1 |
| Rays and lighting | 4.40 | 3.12 | 3.01 | 1.7 |
| Ray Reconstruction with what follows; second eye with the putting together | 3.27 | 1.92 | 2.45 | 1.1 |
| End of the update, HUD | 0.70 | 0.73, once | | 0 |
| **Direct queue** | **10.9** | | | **15.9 in 3D, 5.0 more** |

The compute queue has 3 lists once per update, 2.05 ms in 2D and 3D alike, beside the others.

With half width both eyes together have the pixels of one 2D picture. So the **5.0 ms are work that doesn't depend on the number of pixels, done twice**; that is what sharing could save at most. If each list is a fixed part plus one in step with the pixels [assumed],
the fixed part of the rays list is about 1.7 ms a render, of Ray Reconstruction's about 0.6.

Path tracing Ultra to High: 15.9 to 14.8 ms in 3D (0.6 an eye), the pair 17.6 to 16.4 ms. Off, with the other rays left on: 13.6. Ray Reconstruction off, 2D: 10.9 to 9.8 (3D isn't possible without it).

**Candidates for sharing** [inferred, nothing tried]: the ReGIR light grid (rebuilt in each render, raytracing.md, `RI+0x358`) and other world-space light work in the rays list; shadow maps, if the 1.2 ms list draws them; the 0.6 ms between the renders. Acceleration structures are already moved once per update.
Rays per pixel, Ray Reconstruction and the G-buffer belong to one eye. Next step before building anything: timestamps per pass, since a list holds many.

## The next launches, planned 2026-12-29 [not run]

**The slot of 2026-12-30, 15:42 (done, results above):**

1. New build with the profiler, slow chapter start, 1080p at 240 Hz, no limit: `THIRD=none perf run 3` (three clean rounds of 2D and 3D, the baseline), `perf cache 3` (all 32 logical processors against the 16 with the large cache, live, in turn), `perf profile 10` (last: it slows the game a little).
2. If the large cache helps: a second launch with `env.PROTON_CPU_TOPOLOGY=16:0,1,2,3,4,5,6,7,16,17,18,19,20,21,22,23`, `THIRD=none perf run 3`. The game then makes its workers for 16 processors, which is what a user could set per game.
3. The fade with 7a98827, 1080p60, `VKD3D_CONFIG=fault`, `VKD3D_DEBUG=err`.

rayblaster's processor, read 2026-12-30: 7950X3D, 96 MB for logical processors 0-7 and 16-23, 32 MB for 8-15 and 24-31. The driver's mode is "frequency" (`amd_x3d_mode`), and the kernel ranks the cores without the large cache higher (216 against 201): a busy thread is put there first [inference; `perf` now records where it runs]. Nothing pins the game for the person's own starts: no such setting in Quiver's plan for the profile, none for this game in Proton's script.

**First check in the world, in every launch with 3D: `slot on3d`** (3D on, pairs rise, both eyes drawn, and the halves show two views; only once the world is drawn, and it never stops the game), then `slot depths`.
`effects_once` is off by default since 0.1.3: in Aberrant, where the filter comes from, both halves showed the same view with it, while every counter looked right.
`lab/judge replay DIR` asks the same questions of saved logs: of r13 to r20 the guard ends only r16 (crash), and only r15 at e (function not recognised) and r18 (HDR) count as "no 3D".

### E. The long run in the shipped configuration (done, results above)

Decided 2026-12-29: stage f is the default from 0.1.6. One launch, new instance `overlap-long`, GE-Proton11-12-hypxr-aw2 on ntsync, 30 minutes or more, only on the coordinator's word. Script: `lab/long`, rehearsed with stand-ins by `lab/long-test`; not yet run against the lab.

Settings: the build's own, with `mode=sbs` as the only change that touches the picture. The trace is on, which only logs. In the game: RT, PT, RR and FG off, DLSS as upscaler; its picture effects stay as the person has them, since `create` no longer turns them off (that is why depth of field wasn't seen in r13 to r21).
1080p60 in the lab.

1. `export RELEASE=COMMIT INSTANCE=overlap-long`; `lab/long start`. It stops by itself if the person plays, a file isn't the known one, `/dev/ntsync` isn't in the container (no launch then), or the running game hasn't `/dev/ntsync` open.
2. `lab/menus look`, the picture, `lab/menus do sN`, until the world is there.
3. `lab/long on`: 3D and depth checked, every setting in use printed, and a fault said if one isn't as shipped.
4. The scene that crashed r21, at least twice: `lab/long ask`, look at `ask.png`, `lab/long scene`. **Compare: 46 history restarts per pass in 0.1.4, 1 with the limit off. Expected now: a few**, one per real cut. The limit must still hold: `lab/depth` on the pictures, near no more than about 33 px (3 % is 29).
5. On foot from there to the first conversation: in it the depth, faces, and the edges of the depth-of-field blur around them in each half, `slot pair NAME packed`. If the way takes more than 5 minutes, another save, each looked at first. Not reached is a result too.
6. `lab/long walk MIN` until 30 minutes in the world are full; it ends with `slot sync ntsync`. `lab/long report`, then `slot stop`, then remove the instance.

In the person's own session (no container; quiver checked read-only that nothing turns ntsync off, not seen in a running session): `for p in $(pgrep -x wineserver); do ls -l /proc/$p/fd | grep -c ntsync; done`. More than 0 = ntsync. 0 = fsync or neither: the freeze of 4 of 4 runs could come back.

Common to all: a frozen build in `build/release/COMMIT`; before each launch `slot check` (nobody plays, build, Proton), then `INSTANCE=... RELEASE=COMMIT lab/slot up`, `run0`, `lab/menus`, one instance at a time, `slot stop` after. An Xid or NVRM line, a hang or a black screen stops the run by
the guard, and there is no second try without a word from the coordinator. Every picture is looked at before it is passed on, and shows no story content. Since the first package `stereo.mode = sbs` replaces `pair = 1`, and the default stage is f since 0.1.6. **Order: G, P, B** (A, D and E are done), each on the coordinator's word, with other games' launches in between.

### A. hsbs: effects, moving fog, a cutscene with blur and close-ups

Instance `overlap` as in r17 (GE-Proton11-19-hypxr-r2), output hsbs. About 15 minutes. In `create`, depth of field is set off: set `m_bDepthOfField` true in the clone's `renderer.ini` before `up`, and say so in the results.
**Start with `slot on3d`, then `slot opt max_crossed=0`** and leave that until step 8: the limit is new, on by default from stage c, and would change the separation in the comparisons.

| Step | Do | Pass |
|---|---|---|
| 1 | Lake House save (Load screen), turn to the lamp, still. `slot stage e`, `slot pair e packed` | The known fault: distortion and glow in the right half only |
| 2 | `slot stage f`, `slot pair f packed` | Both in both halves. Log without "stay in one eye" |
| 3 | `mode=left`, `mode=right`, a shot each | Each half of step 2 looks like its one-eye picture, effects included |
| 4 | `effects=` line in the log, a minute apart | repeated rises with the pairs, "not as expected" 0, again about equal to flares, queries drawn by the first and second eye about equal, together one per query and update |
| 5 | `effects_once=0` for 20 s, then 1; `slot tape` of each | With 1 the distortion moves as fast as in `mode=left`; with 0 it may be faster |
| 6 | Turn so that the lamp leaves one eye's edge first, then hide it behind something, from one eye first | No flicker, no flare that stays. Hidden from one eye: the flare is in both halves, and "lights only one eye saw" rises |
| 6b | A screen in the world with a video, if one is near: `slot tape` at f and in `mode=left` | Same speed; "video steps held back" rises |
| 7 | Moving fog: walk and turn slowly at the forest checkpoint, `slot tape fog 30`, `lab/flicker` on both halves, against `mode=left` | Halves equal within r17's range (0.97 to 1.07), no trail in one half only |
| 8 | A conversation with the blur on (first one the save offers) | The sharp cut-out fits the person in both halves. In Control it was shifted, differently per eye |
| 9 | Still in 8, `max_crossed=0`: note the closest face and its shift between the halves in % of the width | The amount without the limit; compare with "it asks for" in the next step |
| 10 | `slot opt max_crossed=3`, trace on, the same shots or the same scene again. `closeup=` line in the log | readings rise, missed 0 (else its reason: the size, the format or the state is not what we read), near about the face's distance in metres, **cutscene yes**, a few updates old |
| 11 | The close-up itself, a pair | The face's shift is at most about 3 %, both eyes still differ. No jump in depth but at a cut; after a cut no trail or shimmer that lasts |
| 12 | Back in play: walk past things, aim, stand close to a wall | cutscene no within a second. The separation stays 32.5 mm, but for the wall: slowly down after half a second, back after 5 s |
| 13 | With frame generation off in the settings: `flags` line | fg 0, and no "frame generation" line (that hook is for sbs only) |

Decides: whether conversations count as cutscenes. If 10 says "cutscene no" in one, note whether the "signal" is alive or silent; the limit then works at play's pace and 7.5 %.
If the limit misbehaves, `max_crossed=0` takes it out while the game runs; if the game crashes at the first pair, retry nothing: the depth reading (`rows`) at Present and the camera hook are the new code at stage e.

If step 2 crashes: back to e is the shipped default, so nothing else waits for it.

### B. sbs

The same instance. The setting must be there at the start: copy the release folder and edit the copy's `overlap.ini` (`mode = sbs`, `stage = e`, `output = sbs`; f if A passed), then `MOD=COPY slot run0`. 5 minutes.

- Log: the back buffer made at twice the width; no "hsbs in this run"; `picture=sbs (wide)`, failed 0. The swapchain in the `flags` and trace lines is 3840x1080.
- Menu and loading: the same picture in both halves, each full width. World: left eye left, right eye right, HUD in both, nothing cut off, nothing squeezed.
- **Frame generation**: the clone's settings have it off, so the first launch says nothing about it. Then switch it on in the game's display settings while running: one log line "kept off", `flags` stays fg 0, the picture stays right. Stop, launch again with it on in the settings: the same from the first frame. Switch it back off at the end.
- `mode=off`: still two halves, both the game's camera. Pause menu, one load of another save.
- A swapchain that fails (vkd3d or gamescope error, black screen): stop; the finding is that this Proton doesn't take it.

### P. Frame times at the person's size (done with 3812be8, results above)

Script `lab/perf`, rehearsed with stand-ins (`lab/perf-test`), not yet run in the lab. Its own launch and instance (`overlap-perf`), 47cd913 (0.1.8, meant to replace the installed build), about 20 minutes, **under the GPU lock**, which slows other instances.

1. `RELEASE=47cd913 lab/perf prep`, `lab/perf start`. Display 3840x2160 at 240 Hz, output 3840x2160, DLSS from 1920x1080, hsbs, the person's picture effects, RT, PT, RR and FG off, vertical sync off, no frame limit (theirs: vertical sync on, 60).
2. `lab/menus look` and `do sN` (they shrink the picture to their references), Lake House save, camera still.
3. `lab/perf run`: 3D judged once, trace off, then 2D, 3D at f and 3D at e in turn, 5 rounds of 20 s. It says DON'T USE at a frame limit, over 3 % between rounds, 2D drifting, or 3D that costs nothing.
4. If there is time, the same in the forest: more geometry, no lamp effects.

The value 0 for "Uncapped" is [inference]: the settings list has the names Uncapped, 15, 30, 40, 60, 120, 60_Menu (table at 0x379fa70) and 60 as its default (0x12c4a54) [static]. If 2D sits at 60, the value is wrong: set it in the game's menu.

**HDR.** The person's file has `m_eHdrQuality` 1 and `m_bPreferScRGBHdr` false. By their names [inference]: HDR wanted, and when it is on as HDR10 (10 bits a channel, PQ curve) and not scRGB (16-bit float). Not the same as HDR being on: the display must offer it.
On 2026-12-29 rayblaster's 3D display (Odyssey G90XF) ran with the `dp3` colour preset at 8 bits, not `hdr`, while the ultrawide had `hdr` [read from hyprctl]. So their game on the 3D display is probably SDR now, as in our lab, where the display has no HDR.
The swapchain is R10G10B10A2 either way (r1 of launch E), so the format doesn't tell; `quiver lab hdr` does, and `perf start` prints it. `perf prep hdr` repeats the run with an HDR10 display: a second launch, worth it only if they turn HDR on there.
HDR pictures through our composition haven't been looked at in an HDR display.

### G. A black half at cuts, a fight, a close-up conversation

Slot 2026-12-30, about 11:40, on the coordinator's go: 60 minutes, 13:30 at the latest. One launch, 1080p, instance `overlap-long`, 47cd913 (0.1.8). 60 pictures a second at most throughout (display 60, vertical sync, the game's limit 60).

Carried over from Aberrant's runs (`mods/resonant/LAB.md`), in `lab/slot up`, `stop` and the guard since; tested with stand-ins only:
- `slot clear` first: nobody plays, no other instance up, card not locked, 12 GB free on it and 8 GB of memory, no fault on record or in the last hour, no lab run in the last 2 minutes.
- All kernel lines saved at start and end. An Xid leaves `CARD-FAULT` on rayblaster; no start after that.
- The video wallpaper paused through its socket. `lab/wallpaper.py` (Aberrant's) gives it back at `stop`, from the guard, or from its keeper 4 minutes after the time limit.
- Into the world with Continue, a look before each key. The pause menu's Load only for the places Continue can't reach, each once.

**Rules for runs on rayblaster since 2026-12-30, 15:25** (from the user), built into `lab/slot`:
- A start needs an unused desktop: `quiver playing` names nothing and no stream, and every screen is asleep (`hyprctl monitors -j`, `dpmsStatus` false on all). No answer counts as in use. `clear`, `up`, `run0`, `perf` and `long` ask before each start.
- The guard asks the same through the run and takes the instance down when a game, a stream or a screen comes on. Three missing answers in a row are a warning.
- The video wallpaper may be paused while the user is out, and is given back as it was found. `slot wallpaper` only reads whether it plays, and `perf` keeps that next to its numbers.
- The user's own game and Proton settings are never changed.

Order:
1. `long start`, menus, 3D on at the main menu: picture full width and "mono" until the first scene, then "hsbs" (5 min).
2. A real fade: record from the end of a load into play (pause menu, Load, the station save), then its change of place. One line to the coordinator (10 min).
3. Fight with being hit and dying: another fade (15 min). 4. Conversation with its own cameras (15 min). 5. Mode off and on once: "mono", full width, "hsbs" (1 min; any time).

**0.1.8 may be installed if**: no Xid, fault or stall with 3D on for at least 20 minutes; no frame with one half black in any recording; picture, log and layout agree at every change; HUD and menus in both halves. A fade that darkens one half only is a fail. Fight and conversation aren't conditions, 0.1.6 has the same code there, but a new fault in them is a fail. No fade met: say so; the fix is then checked by stand-in only.

Dropped first if time is short: 2D for comparison, the video in the world, the conversation, then the fight. Not the fade nor the layout.

| Part | Do | Pass |
|---|---|---|
| Cut from a video to the scene, and from the scene to play | first save ("Invitation"): `long ask`, `long scene`, and with it `slot strips cut1 30` from about 55 s on; twice at f, once at e | `lab/halves` ok. A black that both halves have is the game's |
| The same in 2D | `mode=off`, `slot strips cut2d 30` | Shows where the game itself goes black. Without a black there, the cut can't show the fault |
| **Videos** | the first save's opening video (`slot strips video 10`, a picture), and a screen in the world if one is near | the same picture in both halves; in the world the screen's picture at the same moment in both |
| Loading and back into play | `slot strips load 30` over a load from the pause menu | ok |
| **A fight** | Night Springs save (Load, one of the thumbnails; look at each picture first), else Lake House. Walk on until something attacks, at most 10 minutes per save | the flashlight's flash, hits and muzzle flash in both halves; aiming: the dot and the enemy at a depth one can fuse; the limiter's line while an enemy is close; no fault |
| Being hit and dying | let it happen, `slot strips death 30` | red edges, fade and reload in both halves |
| **A conversation with its own cameras** | first save: on foot from the scene to the first people, at most 10 minutes; else the start of Night Springs | "cutscene yes", near at most about 33 px, faces whole and blur cut out right in both halves (`slot pair NAME packed`) |

Whether these saves reach a fight or such a conversation isn't known: none of our launches met either. The station save's conversation runs in the play camera (launch E). Not reached is a result, too. No picture with story content leaves `build/slot`.

### D. ntsync (done, results above)

Question: does the person's own Proton build, whose fsync froze 4 of 4 runs with our mod, run clean when Wine uses ntsync? Quiver r2774 on rayblaster may give the container `/dev/ntsync`; the old instance and Quiver had none.

1. **New instance**: `INSTANCE=overlap-sync lab/slot create saves-ok` (the saves' use in our clone is approved; Proton is GE-Proton11-12-hypxr-aw2 by default). The person's own Proton setting isn't touched. Remove the instance afterwards.
2. Before any launch: `quiver --machine rayblaster lab exec overlap-sync -- ls -l /dev/ntsync` after `up`. Not there: stop here, **no launch**; the answer is "not yet".
3. `INSTANCE=overlap-sync NOFSYNC= SYNC=ntsync RELEASE=COMMIT lab/slot run0`: `PROTON_NO_FSYNC` empty, no `LD_PRELOAD`.
4. **The guard against a freeze**, three layers: `SYNC=ntsync` reads the game's open files after the first frame and stops the game at once unless `/dev/ntsync` is among them, which is before the point where the fsync runs froze (after the menus); the freeze watch takes stacks and ends the run when
   nothing is presented for 20 s; the slot guard stops on an Xid, a black screen for 60 s, or the person starting a game.
5. If it is ntsync: `lab/menus`, into the live world, 10 minutes with 3D off, then 5 with `mode=sbs`. Check `slot sync` once more at the end. Clean = past the freeze point and no "wrong close"; one clean run of a fault that hit 4 of 4 is good evidence, two are better: ask for the second.
6. A freeze with ntsync: stacks, stop, no second try. The finding then is that the descriptor bug isn't the only cause.

## Frame generation in 3D: the plan for its slot

Not run. A slot of its own, after the timings, on the coordinator's word. No rays, 1920x1080, half side by side, at most 60 rendered pictures a second. `lab/fg-test` rehearses the script with stand-ins, once as it should go and with seven faults.

```sh
export RELEASE=...            # a build of wip/overlap-fg in build/release
F=mods/alan-wake-2/lab/fg
$F prep                       # our clone: the game's own setting at 2x. No launch
$F start                      # guard, launch; 3D and the option on from the start: flat logos, then 3D by itself?
                              # menus by hand, a look before each key; stand where a quarter turn crosses something lit
$F state                      # does Streamline say it takes two viewports? If the first pair is refused, that is the answer: stop
$F run                        # control, 2x, 3D off and on, pause menu, then 3x and 4x; stops at the first bad one
$F hold load 15; $F hold walk 15; $F hold cutscene 15
mods/alan-wake-2/lab/slot stop; $F after
```

| Step | Done when |
|---|---|
| control | nothing generated; the picture checks fit the place |
| on 1 | status 0 for both viewports, 2 pictures for each pair; still: each half its own eye in every picture; turning: both halves move from picture to picture, alike |
| twod | flat: the game's own frame generation; both eyes afterwards |
| menu | nothing generated, both halves; both eyes afterwards |
| on 2, on 3 | as for 2x, with 3 and 4 |
| by eye | HUD text single and sharp in generated pictures (that is what the picture without HUD is for), subtitles, no seam in the middle |

Every presented picture is read before the real swapchain, generated ones too (`frames N NAME 8`), and judged by `lab/pictures_fg.py`, Aberrant's. Not covered: speed and pacing (GPU lock, no limit), 3840x2160, HDR, rays.
