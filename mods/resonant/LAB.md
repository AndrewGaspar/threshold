# Aberrant: live runs

**Status: run once, A, B and C passed** (rayblaster, instance `aberrant`, one launch of about four minutes, 1920x1080@60,
GE-Proton11-12-hypxr-aw2, build 27132321, no network but Quiver's). No Xid, no `NVRM` line, no stall report, no legal
prompt. The world was reached with a copy of the person's saves in the instance's own prefix (the originals were only read).
Results come first, the procedure below is the one that was followed. Step 3 is the last section: **all its
stages passed** on the fourth launch.

## Results

*Measured* = read from the log, the lab verbs or computed from the screenshots' pixels. *By eye* = someone looked at the
screenshots. No speed was measured: the update rates below were not taken under the GPU lock.

| Step | Result | How |
|---|---|---|
| A | known build; `engine: nothing is on: no hooks installed`; the game uses `CreateSwapChain` (not `ForHwnd`): 1920x1080, format 24, 2 buffers, flip-discard, flags 0x842; no factory or swapchain of another class; first frame about 12 s after launch | measured |
| B | `a:F[wh](E()) P(D)` in 10951 of 10952 updates, all on one thread, trace switched on in the world. The pause menu, for a few seconds, keeps the world flag | measured |
| B | `view.check=ok`, left-handed, ordinary depth (near 0.2, infinite far: m22 1.00004, m32 -0.2); m00 1.455, later 1.256 and 1.061 (the game changes its field of view) | measured |
| B | render 1280x720, output 1920x1080; DLSS, Reflex, PCL, DLSS-G and RR *available*, RR not in use, Streamline viewport 1; one camera cut in the whole run | measured |
| C | 16214 views moved, none left alone; the shift between the eyes grows with separation as it should, and by the predicted amount (below) | measured |
| C | near things shift one way and far things the other, the HUD doesn't move, no missing objects, no detached shadows, `off` afterwards looks like `off` before | by eye |

**Pixel shift and world scale.** From left to right eye, `shift = 960 * m00 * 2 * separation * (1/4 - 1/depth)`. Solving the
300 mm pair (m00 1.45501) for depth and predicting the 32.5 mm pair from it, patches matched by correlation:

| Feature | shift at 300 mm | depth it implies | predicted at 32.5 mm | measured at 32.5 mm |
|---|---|---|---|---|
| lamp in the far corner | 124.8 px | 9.9 | 13.5 px | 13.5 px |
| picture frame beside it | 124.8 px | 9.9 | 13.5 px | 13.5 px |
| large picture on the wall | 88.8 px | 6.9 | 9.6 px | 9.6 px |
| armchair | 83.8 px | 6.7 | 9.1 px | 8.4 px |

That proves the geometry, not the unit. The unit follows from sizes (`pixels * depth / (960 * m00)`): the lampshade is 0.32
units wide, its table 0.68 high, the armchair's back 0.86 high, the emblem on the player's jacket (depth 3.8) 0.28 wide.
**One unit is one metre**, as in Control: an inference from what such things usually measure, good to perhaps 20 %, not a
reading from the engine.

**Getting into the world:** photosensitivity warning, `Return`; note about the save icon, `Return`; title, `Return`; main
menu with Continue selected, `Return`; about 30 s of loading.

**Not covered:** the order at the title, main menu, loading, videos and cutscenes; the trace or an eye mode from launch on;
ray tracing, path tracing, RR and frame generation; ten minutes of play. Walking blind for 2 s moved the view about 24 m down
into a black frame and back to the start, most likely a fall and respawn, and probably the one cut.

Steps: A, the inert proxy. B, the trace. C, one eye's camera. Each needs the one before it. About 30 minutes.
Nothing here measures speed.

## Rules

- **Abort at the first** Xid, device loss, hang (no Present for 5 s outside loading) or crash. Don't relaunch
  to "see if it happens again". Collect the logs (below), `lab down`, report. An Xid can wedge the machine
  the person is using.
- One Control or Resonant instance in the world at a time. Check `lab host` first; if the person is playing, stop.
- **Legal prompts are the person's.** If a licence, privacy, age or online-service agreement appears: press
  nothing, take a screenshot, `lab kill`, and ask the person to accept it in their own game. Then re-gold the instance.
- Never touch `control-resonant` (another session's instance), the real install, prefix or saves.
- Look at a screenshot before every key press in a menu.

## Set up

```sh
cd ~/code/threshold-wt/aberrant
export QUIVER_SOURCE=agent:aberrant
scripts/build resonant && mods/resonant/test/run        # must print PASSED for main, no FAIL anywhere
L="quiver --machine rayblaster lab"
$L host                                                 # free VRAM, nobody playing
$L list                                                 # is there already an `aberrant`? whose?
$L create steam:3669870 --name aberrant --display 1920x1080@60 --exe CONTROLResonant.exe \
  --proton GE-Proton11-12-hypxr-aw2
$L edit aberrant mod_dir=$PWD/build/resonant/mod log_file=run:aberrant.log \
  'reload_pattern=config (loaded|reloaded)' dll.dxgi=n,b \
  env.PROTON_ENABLE_NVAPI=1 env.DXVK_ENABLE_NVAPI=1
$L up aberrant
```

That Proton is the one the other instance uses. It carries a fix for GPU hangs (Xid 13 and 109) seen in Alan
Wake II, which would otherwise look like our fault. `create` takes the person's Steam licence through Quiver's
barrier; Steam must be running there. Don't sign in to anything.

Before every launch, note the time; after every step, look for Xids:

```sh
T0=$(ssh rayblaster date +%H:%M:%S)
ssh rayblaster "journalctl -k --since $T0 --no-pager | grep -iE 'xid|nvrm'"      # must print nothing
```

If the kernel log isn't readable without a password, say so in the report. Don't work around it.

## A. The inert proxy (everything off)

```sh
$L launch aberrant --wait frame
$L shot aberrant --settle 2
$L logs aberrant                    # prints the run folder: aberrant.log, game.log
```

Expected in `aberrant.log`:

```
aberrant <version> (built ...), game image ... size 0x65c3000
real dxgi: <not 0>
game build: timestamp 0x6b0f5932, image size 0x65c3000, checksum 0x619a6e2: known (Steam build 27132321)
engine: nothing is on: no hooks installed
CreateSwapChainForHwnd(...) = 0x0        (or CreateSwapChain)
swapchain ...: 1920x1080 ...
first present
```

| If | Then |
|---|---|
| no `aberrant.log` | the proxy didn't load: look at the DLL override; fallback names are in feasibility.md section 7 |
| `UNKNOWN` build | the game was updated: stop, the addresses need redoing |
| no `swapchain` line, but the game draws | Streamline opened the system dxgi before anyone used our exports. Not a blocker for B or C (the letter D will be missing) |
| `is of another class ... not hooked` | expected if Streamline's wrapper reaches us; note it, go on |
| the game doesn't start | `$L launch aberrant --no-mod --wait frame`. If that works, it is the proxy: stop and report |

## B. The trace

Getting into the world: wait for the title (`$L wait aberrant frame --stable`), take a screenshot, and press
`Return` or `Escape` only on a screen you recognise as splash, title or menu. Choose Continue if there is a save. If there
is none, stop at the main menu: B still gives an answer for menus, and the person decides whether a new game may
be started or a save copied in as a fixture. The keys are listed under Results.

In the game's display options choose: DLSS Super Resolution or TAA; ray tracing, path tracing, Ray
Reconstruction and frame generation off; no motion blur. Then:

```sh
$L set aberrant 'install:aberrant.ini:[trace]enabled=1' --wait
sleep 3; $L call aberrant calls; $L call aberrant view; $L call aberrant stereo; $L status aberrant
```

Expected in the log (values will differ):

```
hooked renderFrame @...12a20      hooked end of render @...12070      hooked present @...173e0
engine: 3D available; trace complete
trace: thread a = <id> "<name>"
trace: new order, update N: a:F[wh](E()) P(D)
trace: rendering-world
trace:   view.check=ok
```

F = renderFrame `[world, HUD]`, E = its end, P = the game's Present, D = the native swapchain's Present.

| Look at | It decides |
|---|---|
| the order in the world | `F[wh](E()) P(...)` on one thread: step 3's design stands. Two F per update: the engine already renders twice; find out why first. E outside F, or another thread: the capture has to move |
| F and `[..]` in menu, pause, video, loading | when 3D must fall back to one call. `rendering-no-world` should be the menu's lab state |
| D under P, or on another thread, or several | where Streamline presents. With frame generation off, expect one D per P |
| `view.check` | anything but `ok`: the view's layout is wrong. **Don't do C** |
| `view.axes`, `view.projection`, `view.pos` | handedness, depth direction; walk about 5 m: `view.pos` should change by about 5 if units are metres |
| `cuts` in `last_second` | 0 while walking, 1 at a camera cut or teleport: the flag's meaning |
| `engine.streamline`, `engine.size` | the settings really are what you chose |

Take the same reading at: title, main menu, world, pause menu, a video or loading screen if one comes by. Stop and
report if the game stutters or stalls at the moment the hooks go in.

## C. One eye's camera

Stand still in a room with something 1 to 2 m away and a wall far behind it.

```sh
$L shot aberrant $PWD/build/c-off.png --settle 3
$L set aberrant 'install:aberrant.ini:[stereo]mode=left'  --wait; $L shot aberrant $PWD/build/c-left.png  --settle 3
$L set aberrant 'install:aberrant.ini:[stereo]mode=right' --wait; $L shot aberrant $PWD/build/c-right.png --settle 3
$L call aberrant stereo                    # "moved" rises, "left_alone" stays 0
$L set aberrant 'install:aberrant.ini:[stereo]separation=100' --wait; $L shot aberrant $PWD/build/c-right-wide.png --settle 3
$L set aberrant 'install:aberrant.ini:[stereo]mode=off' 'install:aberrant.ini:[stereo]separation=32.5' --wait
$L shot aberrant $PWD/build/c-off2.png --settle 3
```

| Look at | It decides |
|---|---|
| left against right | near things sit further **right** in the left eye's image, far things further **left**, and things about 4 m away don't move. Reversed: the sign or handedness is wrong |
| how far things move | `shift in pixels = 1920/2 * m00 * 0.065 * (1/4 - 1/distance)` between the eyes at 32.5 mm (m00 from `view`). About right: units are metres |
| off against off2 | the same picture: nothing sticks |
| the image edges at 100 mm | missing objects or shadows: culling or shadows still use the game's camera |
| shadows, reflections, lights | attached to things, not swimming: they follow the moved view |
| a slow turn of the camera in `left` | as clean as `off`: the previous camera matches the moved one |
| world markers in the HUD | whether they follow the eye |
| ten minutes of ordinary play in `left` | stability of the camera change alone |

## Afterwards

```sh
$L set aberrant 'install:aberrant.ini:[stereo]mode=off' 'install:aberrant.ini:[trace]enabled=0' --wait
$L logs aberrant; $L kill aberrant; $L down aberrant
```

Report the order strings per screen, the thread names, `view`, what the screenshots show and any Xid. Correct
this file and `feasibility.md`. **Go for step 3 if** the order is as expected on one thread, `view.check` is ok, C's
geometry is right and there was no Xid.

# Step 4: the ten-minute session

**Status: main session run; `new` failed once (no depth), its second try had depth but was cut short, the third passed, and the fourth launch and `hdr` ran. The black left eye is found and fixed, and `perf` ran (both below). Left: `full`.** Wait for the GO. The rules at the top hold.
`lab/session` drives it, on step3's commands; files go to `build/lab/session`. `pictures.py selftest` checks the two
picture tests on made-up pictures.

## The fourth launch and `hdr`: the plan (run, results below)

20 minutes at most, half side-by-side, 1920x1080, a frozen package (`MOD=`). Wait for the GO. Every step was rehearsed with `lab/rehearse`, against
stand-ins for `quiver` and `ssh`; none has met the game. `P=mods/resonant/lab/session`; a look at a picture before each menu key.

| Minute | Part | Commands | Decides |
|---|---|---|---|
| before | the person's picture settings | instance down: `$P settings` | the lab has theirs, but for RT, PT, RR, frame generation, HDR, vertical sync and size. Found so far: only `m_eHighQualityPost` differed without need (0, theirs 1) |
| 0 | start, into the corridor (Continue) | `$P make; $P watch 20; $P launch`, keys, `$P ready` | **depth** with `effects_once = 0`. None: `$P down` |
| 3 | the new rule | `$P once` | depth with `effects_once = 1`, and the verdict on each command (`verdicts.txt`). Without depth it goes back to 0 by itself, and the next row falls away. The same if nothing is held |
| 4 | effect speed | an effect that lasts (ability 3), then `$P speeds` | parts that run faster with 0 than with 1. CAN'T TELL is an answer: nothing slow enough was in the picture |
| 7 | a light one eye sees | `Continue` again if the place is left; `$P one-eye 150` | the lamp passes behind the character; four pictures: the flare in both halves |
| 9 | camera lock | `$P lock` | the game has **no aiming**: two published lists of its default keys and the engine's names have a camera lock (middle button) and none for aiming. Without an enemy near it may do nothing |
| 10 | the 0.75 s stop, in 2D | to the menu, `$P record 110 off`, New Game | `late pictures` in the scene, about 65 s in. There: the game's own. Not there: once more with `sbs`, if five minutes are left |
| 14 to 20 | the end | `$P fetch rec`, `$P down` | no Xid or `NVRM` line |

**Proton and ntsync.** From here on the instance runs `GE-Proton11-19-hypxr-r2`, the build Steam has set for the person's game (read
2026-12-29), without `PROTON_NO_FSYNC`: that build uses ntsync by default, as a normal session on rayblaster would. `make` stops if the
container has no `/dev/ntsync`, and the launch ends if the running game has it not open, or has fsync's files open (`sync_ok`). Earlier runs
were on GE-Proton11-12-hypxr-aw2 with fsync off.

**When the connection drops** (it does, for minutes): guard, game and `watch.py` are on rayblaster and go on; the guard takes the instance down by
itself. `session` waits up to 7 minutes and asks again; a key, a camera move or a launch is not sent twice (exit code 75: look first). No answer to
"does the person play" counts as yes. Rehearsed with `DROP=1 lab/rehearse`.

**Right after it: `hdr`**, a launch of its own at 3840x2160 half side-by-side (the size the person's 3D display takes), under gamescope:

1. `$P down`, then `$P hdr`: needs 16 GB of free graphics memory; gives the lab the person's settings at that size with HDR on.
2. Into the world, a look before each key, then `$P hdr-check hdr`: each half holds the whole picture, there are two views, everything is
   drawn the HDR way (`drawn`), what gamescope says about HDR (`lab hdr`), graphics memory in use. Look at `hdr.png`.
3. If it fails: `$P hdr sdr` and `$P hdr-check sdr`, the same without HDR. Wrong there too: the size. Right there: HDR.
4. `$P restore`.

Not `+hyprland` for this one: Quiver's `design/LAB.md` records a hung GPU (Xid 109) with this game on rayblaster's Hyprland desktop,
winewayland and HDR. So the lab can't show how that combination behaves with the mod. Rehearsed with `HDR=1 lab/rehearse`.

The recording must start before New Game is confirmed. 3D has to have been on once in the launch, or the mod counts no pictures.

## Results of `new`, fourth launch, and `hdr` (2026-12-29, 14:16 to 14:33, two launches, build f5a13d5)

GE-Proton11-19-hypxr-r2, `/dev/ntsync` open in the game's process both times, gamescope, the person's picture settings but for what
`settings` changes. No Xid, no `NVRM` line, no fault, no stall report. Another session read 43 GB from the disks from about 14:25 to 14:33.

| Part | Result | |
|---|---|---|
| depth, `effects_once = 0` | 92 % of 135 tiles shifted, both halves right | measured |
| depth, `effects_once = 1` | kept (89 % of 141 tiles) | measured |
| what the new rule holds | **2 of 68 commands**; the other 66 are kept. Harmless and close to useless: stays off | log |
| effect speed | **can't tell**: 9 moving tiles, no usable fit away from the edge of the range. Nothing in the corridor moves steadily enough; ability 3's glow is too faint | measured |
| a light one eye sees | `one-eye` stopped at 27 px: 2 lights per pair in one eye's queries only. Four pictures: lamp, its glow and the bright doorway look the same in both halves (means within 4 %). No fault seen | measured, by eye |
| camera lock | middle button: nothing changes without an enemy | by eye |
| the ~0.75 s stop at a cut | **not seen again**: the opening scene once in 2D and once in 3D, no picture later than 300 ms in either. The 3D run fell into the disk reads. Why it happened in the first try stays open | log |
| **a black left eye** | at the cut from the opening scene to play, **the left half is fully black (0 everywhere) while the right one already shows the room**: caught in both 3D runs; the next picture, about 1 s later, is right in both. In 2D the game was fully black at about that moment (one picture). So probably the left eye shows what the game shows, and the right one misses the black. `undrawn` is 0 and there was no pause in the presents | measured; the reading is inferred |
| `hdr` at 3840x2160 | swapchain A2B10G10R10, HDR10 PQ, gamescope sees HDR. All 966 draws the HDR way; each half is the whole picture (0.98 alike), as bright as in 2D (40 and 40 of 255, tone-mapped), 89 % of 137 tiles shifted; peak 1097 nits, 0.1 % above 203. No repeat in SDR needed | measured |
| graphics memory | 12.4 GB in use on the whole card at 3840x2160 with 3D on (3.9 GB before the first launch) | measured |

**The black left eye:** found and fixed since, see the results of the black-eye slot below.

Not shown by this: HDR under Hyprland and Wayland, where the game has hung the card (README), long play, frame rates.

## Before 0.2.1 goes out: the package's exact files, and what Quiver is told (passed)

**Passed 2026-12-29, 17:42 to 17:46, run r2** (build bfc2632, DLL 3703d634ec45): the files in the game's folder were the package's; both halves the whole
picture (0.99 alike, brightness 21 and 21 against 21 in 2D), all 908 draws the HDR way; layout `mono`, `hsbs`, `mono` when refused with the whole flat picture
(0.96 alike), `hsbs`, `mono`; Exit to Menu fine; no stall, no `Xid` or `NVRM` line. The instance has to be up first (`quiver lab up`): `exact-launch` doesn't do it.
The plan was:

At most 8 minutes, 3D without rays, nothing new switched on, on `aberrant-fresh` (3840x2160, HDR). Rehearsed with `EXACT=1 lab/rehearse`.
`INSTANCE=aberrant-fresh MINUTES=8 OUT=build/lab/021 MOD=…; P=mods/resonant/lab/session`; a look before each menu key.
1. `$P pre; $P exact-launch`: nobody plays; the files in the game's folder are the package's; 3D on as the options page would.
2. Into the save; `$P hdr-check hdr`: both halves whole, two views, drawn the HDR way.
3. `$P layout`: what our mod gave Quiver, read from the run's `sdk.json`: `mono` with 3D off, `hsbs` on, `mono` and the whole flat picture when it is
   refused (frame generation switched on for a moment), `hsbs`, `mono`. Then 3D is on again.
4. Exit to Menu, a picture; `$P down`, the kernel log.
Wrong at 2 or 3: it doesn't go out. Only the lab's Quiver hears the mod here; the person's desktop passing the window tag on is Quiver's part.

## Half width per eye: the first look (waits for a go)

3D without rays, no frame generation; about 12 minutes, on `aberrant-fresh` (3840x2160, HDR). `half` was rehearsed with `EXACT=1 lab/rehearse`.
`$P pre`, `quiver lab up`, `$P exact-launch` with a build that has `src/half.cpp`; into the save, a look before each key.

| Step | Look at | Wrong means |
|---|---|---|
| `$P half world` | the same picture in all three; HUD whole, in place, readable; `missed` 0; each half still its own eye | HUD cut off: the paint; gone or black: the squeeze |
| `$P half menu`, with the pause menu open | the menu whole, its marker where the mouse is | |
| `$P half cutscene`, in a conversation | bars as high as at full width, lens blur of the same shape | bars too large: the three reads |
| bright lamps, near things out of focus | bloom and blur not stretched sideways | a pixel-sized blur: note which |
| load a checkpoint; 3D off and on | no stall; one hitch per switch, how long (`late_ms`) | |
| graphics memory before and after | back to where it was | the old size isn't freed |

Speed comes later, with `$P perf`, under the GPU lock.

## What rays cost one eye (2026-12-29, run r15)

`lab/rays.py`, 3D off, results in [raytracing.md](raytracing.md) section 6. One launch, every setting changed live and accepted, no card fault. The guard
ended it at 16:56:53, when the person started a game: the instance was down 5 s after that start. Missing: the third
round of 4x (Performance and Quality), and the whole third group (reflections only, all ray tracing without path tracing, path tracing 1 and 2, no ray tracing at Quality). `quiver lab
bench` writes no `bench.json` when it is cut short; the frame counts are in `aberrant.log` ("rendered", "presented").

## Twenty minutes of play with path tracing, before 0.3.0 goes to the person: the plan (waits for the coordinator's word)

For 0.3.1 the same, once more, with the HUD options and stage e to f and back among `options`.

The exact package, 3840x2160 HDR, path tracing 3 with Ray Reconstruction, DLSS Performance, half width per eye, no frame generation: what the person will play. Two launches, 45 minutes in
all. `P=mods/resonant/lab/longrun`, `MOD=` the frozen mod folder for every command. `LONG=1 lab/rehearse` runs it against stand-ins, with a fault, a missing guard, 3D that will not go off, the end time and a made-up Xid.

**What runs on rayblaster by itself:** the guard with its end time (started before the game, after the upload), the launch, a monitor (every 3 s; at a fault it turns 3D and rays off
and leaves `BAD`; without a guard it takes the instance down), and the parts. A lost connection stops nothing but menus: those need a look at a picture and a key from here.

| Minute | What | Commands |
|---|---|---|
| before | upload, checked there; no game | `$P put` |
| 0 | start as the person does: the package's own file (3D off), path tracing on in the game. A `cmp` of what the game runs with the package | `END='45 minutes' $P launch` |
| 2 | into the save, a look before each key | `$P shot a`, `$P key Return` … |
| 3 | without the option: flat, whole, and the message; then both options and 3D on, a minute of standing; eight stills for the grain question | `$P do first stills`, `$P follow` |
| 5 | walking and turning; attacks, dodges, abilities | `$P do walk:240 turn:60 fight:60` |
| 11 | a level load, to the place nearest to a fight or the open (an older entry of Load Game; look what there is) | `$P part load`, keys, `$P do open:180 fight:120` |
| 17 | a new game: its opening has a scene of some minutes, with talk and close-ups, then play. Stop at any legal prompt | `$P part load`, keys, `$P do scene:300 walk:60` |
| 24 | what a player changes with 3D on: the mod's options; path tracing off and on, DLSS sizes | `$P do options switch` |
| 26 | the place with the fewest pairs a second so far (`samples.jsonl`): frame rates under the GPU lock | `$P do heavy costs` (costs: the HUD at its depths, and stage f) |
| 30 | end of the first launch; are there 20 minutes of path tracing? else `do walk` until there are | `$P down`, `$P fetch one` |
| 33 | **everything on from the first picture**, as it is the next day, and film grain off; the same save | `END='12 minutes' $P launch on`, keys, `$P do stand:60 stills walk:60` |
| 40 | the end | `$P down`, `$P fetch two`; `pictures.py noise` on the stills of both |

**It passes if**, in both launches: no `Xid` or `NVRM` line; 3D never stops or is refused; `second_alone` 0 and one scene build per pair; no picture more than a second late outside loads and
changes of settings; memory under 29000 MiB and not growing from start to end of the first launch by more than a level explains; 20 minutes of path tracing in the first one; and the pictures,
looked at: both halves whole, faces and hair the same in both, no trails in one eye only. The report prints the numbers and which parts are missing. A part without its content (no enemy, no open place in these
saves) counts as **not covered**, whatever the table says.

**Film grain:** if the noise fixed to the screen (`noise`: "AT SCREEN DEPTH") is gone in launch two, it was the grain: a matter of taste. If it stays, it is ours to explain.

**Any fault:** `$P flat` or `$P down`, logs, tell the coordinator; no second launch after an Xid.

### Putting 0.3.0 into the person's profile (only with their word)

| Where | What | Can the profile preset it? |
|---|---|---|
| mod options | `stereo.ray_tracing` on, `stereo.half_width` on | yes. `stereo.mode` stays as they have it |
| game, display settings | resolution 3840x2160 (theirs is 5120x1440 now, another display), DLSS Performance (theirs is Quality), **frame generation off (theirs is on)** | yes: the profile has its own copy of the game's settings folder, `renderer.ini` there (`m_iOutputResolution*`, `m_iRenderResolution*`, `m_eDLSSFGMode` 0). Untested by the lab in a real profile; the same four values are what the lab writes |
| the same | path tracing 3, Ray Reconstruction, HDR | already so |
| Quiver | *Play on*: the 3D display | theirs |

`lab/preset.py` does that on the machine with the profile, once 0.3.0 is in it: `show PROFILE` (writes nothing), `apply PROFILE`, `undo PROFILE`; `--3d-on` sets `stereo.mode` too. It changes only those values,
in the profile's own `renderer.ini`, keeps a backup, refuses while the game runs or the profile shares the game's settings, and undo leaves alone what the player changed since. Tried by `lab/preset-test` on
made-up and lab files with a stand-in for `quiver`; **setting the options through the real Quiver hasn't been tried**.

## Path tracing in both eyes: one launch (waits for a word of its own)

The goal: path tracing with Ray Reconstruction in both eyes, half width per eye, DLSS Performance. **Rays in both eyes hung the card in Control**; the person knows
that a hang can freeze the desktop, need a reboot and cost unsaved work, and has allowed these tests (2026-12-29). Each launch still waits for the coordinator's
word. (Since 0.3.0 the switch is the option `stereo.ray_tracing`, for all three kinds of rays; the script follows.) Prepared: one scene build per update and histories per eye (`rays.cpp`, raytracing.md sections 2 and 3), half width (`half.cpp`). **Run once: next section.**

`P=mods/resonant/lab/rays3d MOD=(a build with src/half.cpp)`; 3840x2160 HDR, no frame generation, everything after the launch changed live (one eye: every such
change went through in r15). `RAYS3D=1 lab/rehearse` runs all of it against stand-ins.

| Step | What | How long |
|---|---|---|
| `$P clear` | nobody plays, no lab instance up, no lock and no big program on the card, 22 GB free, no kernel line in the last hour, no card fault on record | |
| `$P launch` | does `clear` itself, then the game with 3D off; into the world, a look before each key | 2 min |
| `$P half` | half width, no rays; look at HUD, bars, menus (table above). If it fails: noted, and everything below runs at full width | 4 min |
| `$P refl`, load a level, `$P loaded refl` | gate: reflections only. One scene build for both eyes; loads bring compactions and frees in bursts, where Control crashed | 3 min |
| `$P all`, load, `$P loaded all` | gate: all ray tracing with Ray Reconstruction (so without NRD, which 3D refuses), the second Ray Reconstruction viewport | 3 min |
| `$P pt`, load, `$P loaded pt` | path tracing 3 with Ray Reconstruction. At full width `$P pt U` first if memory or time is short | 3 min |
| `$P hold 10` | stays on; meanwhile walk, turn, a fight if there is one, two level loads or more, pause menu | 10 min |
| `$P look` | standing still: does one eye calm down later after a turn (a wrong history)? does the noise stick to the screen? Then the pictures by eye | 2 min |
| `$P perf` | pairs per second at Ultra Performance, Performance, Quality under the GPU lock, against the estimate (raytracing.md section 6); memory | 5 min |
| `$P down` | log, kernel lines | |

- **Order.** A step starts only if all before it ran clean in this launch (`clean`). Settings change with 3D off; it goes on only when the game says that it took them.
- **Checked in each step:** pairs go on, none refused or stopped, the scene built once per pair and left out once (`skipped` equals `done`, `second_alone` 0), no history restart,
  memory under 29000 MiB, no kernel line, two views. Otherwise 3D and rays go off and the step fails.
- **A gate's fault that path tracing doesn't share** isn't fixed first: tell the coordinator; `$P skip STEP WHY` only with their word.
- **A card fault** (`Xid`, `NVRM`): the guard on rayblaster kills everything in our container within milliseconds of the line, saves the kernel's lines and the mod's log in
  `fault/`, takes the instance down and leaves `CARD-FAULT`, which stops every later `$P launch`. No second launch, tell the coordinator at once. **Never** a reboot, a driver
  reload or anything in the person's session by us. It can't undo a hang that is already there.
- **`lab/guard-test`** tried the guard on rayblaster without a game (2026-12-29 17:58): a made-up line that only it could read, real containers. Ours was gone after 16 ms with the laptop
  disconnected; two other containers, one of them with nearly the same name, a process outside, and what ran before were untouched; the logs were saved. Not shown by it: that a card in
  real trouble lets go of a killed game.

**The slot of 2026-12-29** (everything down by 19:55): after `loaded pt` do `look` and `perf` first, then `hold` for the time that is left. `launch` with
`MINUTES=$(( ($(date -d 19:53 +%s) - $(date +%s)) / 60 ))`, so that the guard ends it in time by itself.

To end it at once: `$P flat` (3D and rays off), or `$P down`.

## Path tracing in both eyes: the first run (r16, 2026-12-29, 19:12 to 19:51): clean

`mod-df30ae5` (dxgi.dll 5bbc03df5dd5), 3840x2160 HDR, half width per eye, DLSS Performance. **0 Xid or `NVRM` lines, 3D never stopped, no update without a pair, `second_alone` 0.** [M]

| Step | Result |
|---|---|
| half width, no rays | 114 pairs a second, 79 at full width; HUD whole in both halves |
| reflections, 30 s; the same place loaded again; 30 s | 88 pairs a second at most; clean |
| all ray tracing with Ray Reconstruction, 30 s; **another place loaded**; 30 s | 63, there 50; clean |
| path tracing with Ray Reconstruction, 60 s; another place loaded; 30 s | 69 and 67; clean |
| `look` | after a turn both eyes calm down alike (2.19 and 2.20 s); flicker 0.367 % and 0.365 %; no ghost seen in either eye |
| `perf` | 84.5 / 65.5 / 49.7 pairs a second at Ultra Performance / Performance / Quality (raytracing.md section 6) |
| `hold 2` with some walking and turning | clean; memory 14.1 to 14.5 GB, 81 degrees |

- Path tracing was on in both eyes for 16 minutes in all, mostly standing still. **Not covered:** ten minutes of play, a fight, a cutscene, an open place, full width with rays, frame generation.
- **"AT SCREEN DEPTH"** from `noise` isn't path tracing: three pictures of the same place without rays have the same kind of noise fixed to the screen, and more of it (0.59 % against 0.23 % of fine
  change, a part of it alike in both eyes). Film grain is on in these settings and would do that; not tried with it off.
- The connection was lost for minutes at a time; the guard on rayblaster didn't need it. The upload of the build alone took three minutes: arm the guard's end after it (`session watch`).

## What rays cost one eye: the plan (one launch, about 25 minutes, waits for the GO)

Step 1 of raytracing.md. **3D is off throughout**: ray tracing for two eyes hung the card in Control and needs a word of its own. Rehearsed with
`RAYS=1 lab/rehearse`; the live switch (`src/live.cpp`) has only met the stand-in program.

1. `$P rays-launch`: 3840x2160 with HDR, the person's settings with path tracing and Ray Reconstruction, frame generation off. The guard is on
   for 40 minutes and ends the run at the first Xid or `NVRM` line, or when the person starts a game.
2. Into the world (the corridor of `perf`), camera still, `$P rays 3`. It runs on rayblaster by itself, about 20 minutes: once through 23 variants to
   compile shaders, take a picture and ask the game what is on (`state.txt`), then `bench` under the GPU lock, 3 rounds of 5 s settling and 8 s measuring.
3. `$P rays-fetch`: the table. Look at the pictures: is it path traced where it says so? Then `$P down`, `$P restore`.

| Variants | |
|---|---|
| `none` Q, P | no ray tracing |
| `refl`, `all`, `pt`, each at Q, B, P, U | DLSS Quality 2560x1440, Balanced 2227x1253, Performance 1920x1080, Ultra Performance 1280x720. `refl`: reflections only. `all`: every ray traced effect at its highest, no path tracing or Ray Reconstruction. `pt`: the person's path tracing (highest) with Ray Reconstruction |
| `pt1`, `pt2` at P | the lower path tracing settings |
| `pt` with 2x, 3x, 4x at P and 4x at Q | what frame generation adds per rendered frame |
| `pt` at Q, P, U, `half` | output 1920x2160: the size one half of the display really has. Whether the game accepts it is part of the test |

One quiet place; fights and open levels will differ. The 4x variants may reach the display's 240 pictures a second.

## The package's exact files, on a new instance (2026-12-29, 15:45:06 to 15:49:38): passed, but no picture of a fade

`mod-dbebe92` (dxgi.dll 92e3e67f738e, aberrant.ini 06f28444f8d6, compared in the game's folder), 3D turned on by a config change. No Xid, no
`NVRM` line, no fault, no stall report; no legal prompt.

| Part | Result | |
|---|---|---|
| start on an empty prefix and shader cache | first frame after 14.3 s; Continue twice, in the world within about 25 s, then 5 s | measured |
| in the world, 3840x2160 half side-by-side | 461 pairs in 7 s, none single; each half is the whole picture (0.95 alike), brightness 21 and 21 against 22 in 2D; 98 % of 93 tiles shifted | measured |
| HDR | swapchain A2B10G10R10 in HDR10 PQ, seen as HDR by gamescope; all 922 draws the HDR way; peak 847 nits | measured |
| Exit to Menu, twice | the halves equally bright in all 15 pictures, about one a second; **none falls into the black part**, so the fade itself is only shown by the run before, with the probe | measured |
| whole launch | 13438 pairs, `undrawn` 0, 3D didn't stop; longest calls 69 and 18 ms | log |

`shapes_again` equals the pairs: there is always some shape queued, so that count says that the fix works in every pair, not that there was a
fade. Screenshots from several loops at once all get the same picture; `burst` now uses one loop.

## The plan of that start (run)

The package's exact files (`mod-dbebe92`), nothing added, in an instance made for it: `aberrant-fresh`, empty prefix and shader cache, the
person's picture settings at 3840x2160 with HDR, a copy of their saves; the game has never run there. The guard ends it after 7 minutes.
`INSTANCE=aberrant-fresh OUT=build/lab/fresh MOD=…; P=mods/resonant/lab/session`; a look before each menu key.
1. `$P pre; $P exact-launch`: compares the files in the game's folder with those of the package, then turns 3D on as the options page would.
2. Into the save, with `$P burst load 8` just before the last key; `$P hdr-check hdr` in the world; `$P burst-fetch load`.
3. `$P burst exit 5`, Exit to Menu, `$P burst-fetch exit`; a picture of the menu; `$P down`.
A fade is black for 40 to 90 ms, so pictures may miss it.

## Results of the black-eye slot and `perf` (2026-12-29, 15:02 to 15:24, three launches)

GE-Proton11-19-hypxr-r2 with ntsync, gamescope. No Xid, no `NVRM` line, no fault, no stall report. Every presented picture was read back
in the first two launches (1920x1080 half side-by-side), none missed.

**Cause.** The game's fades to and from black are a full-screen shape, queued once per update in the shape engine. The first eye's render
drew it and its end emptied the queue, so the right eye was drawn without the fade: **the left eye was right, the right one wrong**.
feasibility.md, section 13. The fix keeps the update's shapes for the second render.

| | before (build ad3b872) | after (the fix) | |
|---|---|---|---|
| opening scene to play | left half black alone for 486 ms (57 pictures), then darker for 239 ms | both black for 485 ms (58 pictures), then up alike | measured |
| Exit to Menu | left black alone for 89 ms, then darker for 229 ms | both black for 40 ms, no difference between the halves | measured |
| Load Game | not compared | both black for 58 ms, then up alike | measured |
| with `ui_paint=1` | still black in the left half only: not the UI paint | | measured |

The two columns are two launches with two builds; `shapes=0` against `shapes=1` in one launch wasn't tried. In the second launch the
shapes were kept in all 26129 pairs, `undrawn` 0. In the first, the first New Game showed no fade in either eye, the second did. Not
tried: the fade of a fall and respawn, and fades in conversations.

**`perf`**, third launch, same build as the second, under the GPU lock: 3840x2160 half side-by-side, HDR, DLSS Quality (2560x1440), the
person's settings but for RT, PT, RR and frame generation, vertical sync off; one corridor, camera still, 5 rounds of 20 s each way.

| | 2D | 3D |
|---|---|---|
| frames per second | 113.5 | 57.4 (-49 %) |
| frame time, mean / p99 | 8.81 / 9.50 ms | 17.43 / 18.71 ms (mean +98 %) |
| 1 % low | 103.2 | 52.3 |

The card was at about 574 W and 82 to 83 °C in both, probably its power limit. Load average 3.6 before and 4.0 after; a video wallpaper
(8 % of a core, 710 MB of graphics memory) and an eye tracker ran throughout. One quiet place: fights and open levels may cost more or less.

## The black-eye slot: the plan (run, results above)
The probe (`src/probe.h`, `lab/debug.ini`, not in the package) needs `probe = 1` at launch, which `cut-launch` does. It reads nine rows of
every presented picture back and logs each time a half is black or darker, with its length. From each cut, start or end of a
cinematic, or black half on it logs for 60 pairs what only one of the two renders has: shader constants (by name; those that sound like a
fade in any case), shaders, UI views, and words of the exe's data and the renderer object that the first render left changed for the second.
What always differs is taken from a pair in 64 before, and listed once. It has since worked in the game.
1. `cut-launch`. Look at each picture before a key. Load the save first: `cut load 25` just before (a fade from black, cheap).
2. New Game; if the scene shows a way to skip it, use that from the second try on. `cut base 125` right after starting it.
3. What only one render has at the black pictures tells which switch to try: `cut NAME 125 ui_paint=1`, `world_videos`, `hud_videos`, `stores`,
   `fx_batch` (particles into textures, now once per update), `own_*=0`, and `hud=1`, `hud=2`: with the HUD in one render only, black that
   goes with it is the HUD's. Without a hint: all of the first five at once, then halve. `[stereo]swap_eyes=1` tells the order from the eye.
   The reverse reading (over for the second render, though right in the first) shows as a word in the data or a constant that differs.
4. `perf-launch`, into the world, still, `perf`: 2D against 3D, 3840x2160 with HDR, the person's settings but for RT, PT, RR and frame
   generation; rayblaster's load before, during and after is kept beside it. Then `restore`.

## The evening's parts (a and b run, results below; `hall` has been 0.3.2 with that save since)

`P=mods/resonant/lab/night`: one command a part, for the three tables below, the hallway's (branch `wip/aberrant-hallway`) and the person's other reports. Each part is a list of settings with
pictures of the same place and the mod's counters for each; it runs on rayblaster, comes back to `build/lab/night/PART-TIME`, and says what is wrong by the numbers. The pictures decide the rest;
`offsets.py X0 Y0 X1 Y1 PICTURE` measures how far apart the eyes have a thing. `NIGHT=1 lab/rehearse` runs all of it against stand-ins: passed 2026-12-30, never run against the game.

As in the long run: guard with its end time first, monitor, 3D and rays off at a fault. An Xid or `NVRM` line takes the game down on rayblaster and leaves `CARD-FAULT`; `start` refuses after that. So does
it while anybody plays, an instance is up or the card is in use. Every `start` waits for the coordinator's word. The way into the world and to the place is by hand, a look before each key.

**After the hang of 2026-12-30 (raytracing.md, section 10): how `night` and `longrun` start since.** Precautions, not a diagnosis; rehearsal still to run, never run against the game.

- 60 pictures a second at most, in the menus and in play, and that limit stands next to every result: `debug.max_fps` in the mod, live, put to 0 only while something is timed. 0.3.0 hasn't got it: there vkd3d's limit
  (`VKD3D_FRAME_RATE=60`) holds for the whole launch, and nothing can be timed. The first menu's rate is measured; if it is over the limit, the instance goes down.
- `rays3d clear` waits until no lab run on rayblaster, whoever's, has written a file for 2 minutes.
- Few menus: `start` puts the wanted save where "Continue" looks (lab copy only), so the way in is `Return` four times, with no Load Game screen. Back to a place: the pause menu once, not a tour.
- `key` takes a picture 1 s after each key (`menu-TIME-KEY.png`), so that the screen at a fault is known.
- **The wallpaper** (mpvpaper on rayblaster) is paused while a game of ours runs, and then as it was. `lab/wallpaper.py` runs there beside the guard: it notes mpv's `pause`, sets it, reads it back (else no
  launch) and sets it again if mpvpaper turns it off by itself, which `-p` does when it can be seen again; then "playing" is what is given back. Given back by the end of the launch script when a launch fails, by `down`,
  by the guard after every take-down (fault, end time, the person's game), and by its own keeper 4 minutes after the guard's end if all else is gone. None of that needs the laptop. The process is never stopped.
  Times and states: `~/.cache/aberrant-guard/wallpaper.log`, copied to the output folder, and into `fault/` at a fault. Tried against a real mpv, not yet against that mpvpaper.
- `lab/rays3d fault-seen WHY` renames `CARD-FAULT` with the date, only once the person has decided that it goes on. The next fault locks again.
- All kernel lines go into a file of ours at the start and the end (`kernel-TIME-start.log`, `-end.log`): rayblaster's journal goes back a few hours. A report says "no Xid since TIME", with the time of the first line there.

Most valuable first: another hang ends the evening. Five launches, at least 2 minutes apart.

| | Command | What | Minutes: part, with the way there and the fetching |
|---|---|---|---|
| before | `$P put` | three builds and the saves, checked there; no game | (3, outside the slot) |
| a | `$P start new` | 0.3.1, **the package's own files**, 3840x2160 HDR, path tracing, full width, 3D on | 5 |
| | `$P basics` | a waypoint in view: the HUD at its depth and flat, each way of showing what is hidden, 2D, half width. By hand: the prompt with words, still and turning; its ring | 2.1, 5 |
| | `$P sinkhole` | in the room: half width on, off, on. `$P sinkhole-more` only if the second picture is still there | 1.5, 4 |
| | `$P look`, up to four times | jump point, enemy, prompt or sign, dialog panel, marker behind a wall: only what is within reach | 0.2, 1 each |
| | `lab/longrun do stand:60 stills walk:60` | the long run's second launch, which is this one: everything on from the first picture, film grain off | 4 |
| b | `$P start hall` | 0.3.1 with `stereo.feedback`, at 0 but where said. Another build: it says nothing about the package | 5 |
| | `$P hallway walk` | 2D; 0, 1, 2; eyes swapped, no separation, half width, no path tracing, no rays | 3.5, 5 |
| | `$P hallway-costs` | frame time at 0, 1, 2, GPU lock | 2.6, 3 |
| | `$P specks Y H` | first an angle that specks; Y H: the strip of the picture with the jacket; then hands off. `specks.py` on the strips | 9.4, 14 |
| | `$P forms off KEY`, `$P forms sbs KEY` | the page open and looked at, KEY opens the item with the number | 0.5, 2 each |
| | `$P gap` | stage e, f, e, f, 2D | 2.3, 5 |
| | `$P curtain` | 3D and 2D, path tracing on and off, no rays | 1.6, 4 |
| c | `lab/fg launch`, `run`, `down` | frame generation, its own plan below; `run` itself about 10 (an estimate from its waits and recordings, never timed), the guard ends it after 35 | about 25 |
| d | `lab/longrun` | only the first launch of the section on twenty minutes of play | 33 |
| e | `$P start old`, `$P sinkhole` | 0.3.0, half width on: the fault has to show here, or the room proves nothing | 5, 4 |

About 25, 45, 35, 35 and 11 minutes with the `down` of each, and 8 between them: 2 hours 40. `$P costs` isn't in it: measured on 2026-12-30. `$P down` after each launch; `$P restore` at the end puts the instance's own
saves back and removes ours from rayblaster.
Not known: whether these saves come near the Gap, the curtain, an enemy or a jump point; a part without its content is left out and said so. Not in it: "Forms" without the mod, which is only needed if the number is sliced
with `forms off` too.

## 0.3.2: one short launch (done 2026-12-30, results below the table)

`$P start hall` (`P=mods/resonant/lab/night`): 0.3.2 with the save in the hallway, 3840x2160 HDR, path tracing, DLSS Performance, full width, 60 pictures a second at most, the package's own `aberrant.ini`. The other room, with the prompt, comes in the launch
after it: `$P save new`, then `EXTRA='debug.culling=1 debug.renderer= debug.ui_dump=0' lab/longrun launch`, rows 3, 5 and 6 there once
3D is on. `MOD=` takes a build by its name: the combined one with frame generation if that has passed, else 0.3.2 alone. Those three lines, in the lab's copy only, are all that file has beside the package's own and the limit. A look before each key.

| | What | Right | Wrong means |
|---|---|---|---|
| 1 | log: no line `culling: not on this build`; in `stereo`: `culling.hooked` 1, 1, 1 and `meshes` rising by two a pair, `strange` 0 | so | the fix isn't on: the rest of 2 says nothing |
| 2 | `$P specks Y H` at an angle that specks with `debug.culling` 0 (find that first; no specks there, no test): 30 pictures each at 0, 1, 3, 2, and 10 more at 0 and 1. `lab/culling.py specks DIR X0 Y0 X1 Y1`, and by eye | `game` specks in the left half, both times; `corrected` and `none` clean in both | only `none` clean: the test has a second fault, 3 is a way out that costs time; none clean: the cause is another |
| 3 | the same in the other room, `as-game` and `corrected` only | as 2 | |
| 4 | `$P gaps` where much stands behind much: whole pictures at 3 (nothing is taken away), 1, 2, 0, 3 again, still and turning. `lab/culling.py DIR`, then its `MARKED-*.png` and the turning ones by eye: things, shadows, smoke, ground beside near objects | `corrected` and `particles` no more than `none-again`, in both eyes; no flicker | whole things gone or flickering: a value that does that doesn't go to anybody |
| 5 | `$P look` at a prompt with an icon; `offsets.py` on words and icon | the same offset, whole in both halves; in the dump five draws of kind 18, `looked at`, `1 instances of 4` | `NOT looked at`, or other instances: our reading of the second vertex buffer is wrong; then the icon is where it was, on the screen |
| 6 | the gauge at the top right and the sign at the lower right | on the screen, as in 0.3.1 | outlines are taken for a marker's |
| 7 | `$P hallway-motion`: turning and walking with pictures all the time, `feedback` 2, then 0 | copies at one depth in every picture, no strip at the side, no doubled edge | |
| 8 | `$P look`: a marker behind a wall or an enemy, if one is near | in front of what hides it | |

**Results** (r22, 04:12:28 to 04:26:08, build 3026cf2, the hallway save; 60 pictures a second at most; no Xid, no NVRM line; over 32,000 pairs):

1. `culling.hooked` 1, 1, 1, `strange` 0; `meshes` 4 a pair here, not 2. No `not on this build`.
2. At a dark doorway with the figure's back to the camera, `lab/culling.py specks DIR 863 130 930 330` (counts what is much darker than in the other eye of the same picture; the first way of counting, against other pictures, failed because the figure sways):

   | `debug.culling` | pictures | with specks, left eye | right eye |
   |---|---|---|---|
   | 0 | 30, later 10 | 16, 7 (by eye in nearly all: the count leaves out faint ones) | 0, 0 |
   | 1 | 30, later 10 | 0, 0 | 0, 0 |
   | 3 | 30 | 0 | 0 |
   | 2 | 30 | 0 | 0 |

   The same by eye, picture by picture. So the cause is the one in feasibility.md, section 19.
3. Not in this launch; done in the long run, below.
4. Two places, blocks differing from 3 in per mille, left / right. Hallway: 3 again 0.31 / 0.00, value 1 0.06 / 0.00, value 2 0.00 / 0.00, value 0 0.12 / 0.12. Doorway: 0.25 / 0.19, 0.00 / 0.00, 0.00 / 0.00, 0.06 / 0.06.
   Blocks that come and go: value 1 is within the two runs of 3 in the hallway (9.2 / 11.5 against 8.0 to 13.5) and at the doorway (1.42 against 0.06 to 2.35); value 2 a little above them in the hallway (14.8 / 15.9), where pieces float about all the time.
   Marked blocks lie on what moves. While turning, five pictures a value at each place, by eye: nothing missing.
5. Not in this launch (no prompt with words here); done in the long run, below. 6. As in 0.3.1.
7. Turning and walking, 15 pictures each. With 2 the copies go steadily deeper in the three walking pictures measured, first lamp then its copies: -17.6, -30.3, -35.3, -36.7; copies only: -26.5, -33.2, -34.3; -29.5, -33.1, -36.6 (the smallest one alike by 0.63 to 0.82 only).
   With 0: -6.3, +2.6, -1.5, +0.7. By eye no strip at the side and no doubled edge. Stills, not a film.
8. A prompt over the player's jacket, over 2 m away: its key at +0.7 to +1.4 where the jacket has 0 (just in front of it); the dot of the same thing at -14.8 like the thing itself, and at -0.3 to -1.3 in the four pictures in which the arm covered it, then back.
   Not a wall or an enemy, but the same rule.

Not in it: travel doors, trails and the Hiss with `feedback` 1 and 2, unless one is at hand; the price of `culling` 1 (nothing measurable expected) and 3.

## Coverage of 0.4.1 in the game (30 December, 09:32:52 to 10:03, one launch of `lab/longrun`)

Instance `aberrant` on rayblaster, the frozen package (dxgi.dll c32ef8425762), 3840x2160 HDR (virtual display), path tracing with ray reconstruction, DLSS Performance, at most 60 pairs a second, two saves. Live: pictures looked at (about one a second, stills, not every shown picture), `offsets.py` (texels of 3840, negative is behind the screen), `ui_dump`, the mod's log. No Xid or NVRM line. Full width and no generated pictures where nothing else is said.

| What | Result |
| --- | --- |
| Health bars | Of the player's own called-in allies, **no enemy's**: no save was near enough to one. Bar -18 to -20, ally under it -20.0 to -20.2, the far wall -32; the dump says marker, 9.77 m. Two at once, in dynamic with the camera turning: -18 to -20 on -20.2 to -20.6, and -16 to -18 on -16.8 to -18.3, so each at its own depth. |
| Bar of an ally partly behind a ledge, `front` | -12.5 with the ledge at -13.4 and the ally at -18.7, the same in four pictures while it moves: the depth of what covers it, as meant. |
| Marker behind the player's figure | `front` solid at the figure's depth (+10.3); `fade` faint at its own; `fade_front` faint at the figure's (+10.5). |
| Marker behind a wall | One of the "eye" markers: the game takes it away itself once a wall covers it. The modes with a wall in front: not seen. |
| Jump point | The ring stands at its ledge: -32.2 to -34.5, the ledge's edge -33.7 to -35.9, whole in both eyes. Out of reach, so not the state in reach and no jump. |
| The Gap, half width off and on, `feedback` 2 and 0, still and turning | Whole and the same in both eyes in all four. With 2 faint echoes of the bright windows in the haze, with 0 none. Dark strips in the red haze are shadows of the box's posts, not a split of the picture. |
| Hiss flames on the red box in the Gap | **Open:** where they flicker they differ in shape and strength between the eyes, stronger in the right one in all six still pictures. Whether `feedback` 2 and 0 differ here can't be said from three pictures each (first noted as "alike"). Cause: feasibility.md, section 20; plan below. |
| Dodge in the Gap at half width, `feedback` 2 and 0 | Whole, no difference seen. Not a dodge in a fight. |
| Panel over the scene (a tutorial box, not the dialog panel) | Even over its whole width at full width, at half width and in dynamic: no split in the middle. |
| Cutscene into and out of the Gap; the way in also in dynamic at half width | Whole in both eyes. |
| Dynamic at half width | 38 to 41 pairs, 226 to 245 pictures a second (not a timing run: no GPU lock), no tag errors. The first switch to it while the game ran: one pause of 1.2 s. |
| Graphics memory | 14 to 17 GB in the world; 23.9 GB for a few seconds when another save was loaded from the title. |

Not covered: enemies' health bars and a fight, a jump, a travel door, the dialog panel itself.

Keys, from the game's own list: dodge Shift, reach (jump points) R; the Gap is G **held** for about two seconds.

## One fluid for both eyes: the plan (one start, at most 20 minutes; the first try was cut off, waits for a new "go")

**First try (r35, 2027-01-02, 10:58 to 11:00:28): nothing of it ran.** Both screens woke at 11:00 while the character stood in the Gap, before `flames-once`; the guard took the game down as it should. `hiss_once` was 0 all the time. No Xid, no stall. The new build starts
and runs in 3D with it off. The one picture of the way into the Gap shows the fault plainly: a red flame and several streaks that only the right eye has.

feasibility.md, section 20. Build `mod-once` with `stereo.hiss_once`, 0 at the start; 3840x2160 HDR, path tracing with Ray Reconstruction, full width, no frame generation, 60 pairs a second at most, `VKD3D_CONFIG=fault`. Only behaviour: nothing is timed. The save and the way are those of r29.
Before: `lab/night put once saves`. After `down`: `lab/night restore`.

| | | min |
|---|---|---|
| `lab/night start once` | Continue, a look before each key | 4 |
| into the Gap | G held for two seconds; walk to the red box until its lit panels fill a sixth of the picture; then nobody touches anything | 3 |
| `lab/night flames-once` | 15 pictures each with 0, 1, 0, 1 from the same spot; 8 with the eyes swapped and 8 at half width, both with 1; then a slow turn there and back and a step to each side, a picture a second, with 1 and with 0 | 6 |
| a look at the pictures | 3D whole, flames in both halves? If there is time: nearer to the box, `lab/night flames-once` again | 0 or 5 |
| out of the Gap, `lab/night travel`, then `lab/night travel ID` | last of all, and only if 5 minutes are left: the warp's fast travel (nav.md), not tried yet. `hiss_once` 1 before it: a level load with it on. The first id that leads somewhere else; a picture a second meanwhile | 0 or 3 |
| `lab/night down` | | 1 |

The build is wip/aberrant-hiss with wip/aberrant-nav, branch `wip/aberrant-hiss-run`; the warp does nothing outside the lab.

`lab/flames.py BOX two=.. one=.. two2=.. one2=..`, the box over the flames above the panels as in r29; `one-swapped` in a call of its own, `one-half` too.

| Outcome | Means |
|---|---|
| `one` and `one2` alike over 0.9 at the box's place, `two` near 0.45 as in r29 | it works. On by default only after the user has seen it |
| `one` alike, but at the screen's place (`screen` above `alike`) | the move has no or the wrong depth |
| `one` between 0.6 and 0.9 | moved, but something differs: edges, or the seeds' share. Compare the pictures by eye |
| no flames in one half | the move came at the wrong moment: `pair.flames` and the log |
| `left_out` 0, or `needed` large | right, but it saves nothing: the log says how many |
| flames lag behind or jump in the turn with 1, not with 0 | the carried depth isn't where the picture is |
| `pair.flames.why` not empty with 1 | it refused; nothing was tested |
| anything odd elsewhere in the picture after the flames | the command list's state wasn't put back whole: 0 at once, no further look |

## The frame inspector: the plan (one start, at most 20 minutes; rehearsed with stand-ins, never run with the game; after the run above, waits for its own "go")

What it is: Quiver's debug build of vkd3d-proton, which lists every step of a few frames (Quiver's design/FRAME-INSPECT.md, "Two listings of a game with a mod, on another machine"). The question: does
`hiss_once` really leave out the second fluid's simulation? Expected: its shaders run twice as often with 0 as with 1, and our four steps (clear, scatter, settle, paint) run once a frame with 1, never with 0.

Checked without a game (2027-01-02, laptop): the frozen `dxgi.dll` and the inspector work in one process, 3 of 3 listings right, on the RTX 5070 with the images bound to shaders and on the integrated GPU without them (Quiver's `frame_inspect_proxy`). No Xid.

Needed first: a Quiver on rayblaster that has `quiver lab frame` (r2988 there doesn't; `start inspect` refuses without it). Then `lab/night put inspect saves`: the scripts, the two DLLs (sums checked) and the save. Build, save, resolution and settings are those of `flames-once`.

| | | min |
|---|---|---|
| `lab/night start inspect` | `inspect=frame` and the two DLLs; refuses below 10400 MiB free (a recording takes up to 512 MB); comes down again if the inspector isn't in the game's folder. Then Continue, a look before each key | 4 |
| into the Gap | as above, to the red box; then nobody touches anything | 3 |
| `lab/night inspect` | `hiss_once` 0, 1, 0: 6 s to settle, one picture, 4 frames listed each time; pairs must go on after each | 3 to 5 |
| `lab/night down` | also sets `inspect=off` | 1 |
| `lab/night listings` | the game is down by then: copies the listings here and compares them (`tools/frame-diff` of Quiver) | (0) |

11 to 13 minutes of the slot; the guard ends it at 20.

**One launch with `inspect=off` must come before the next timing run on `aberrant`.** The DLLs leave the game's folder only at a launch, not at `down`. Every `longrun launch` without `INSPECT=1` sets it off and comes down again if the inspector is still there.
If the guard took the game down, run `lab/night down` all the same: it is what sets `inspect=off`.

The guard meanwhile: `lab/night inspect` writes until when a frame is recorded (`RECORDING`, two minutes at most). Until then a present that stands still is forgiven if it goes on within 20 s of the mod's report (which comes after 5 s); otherwise
it is a hang as ever. An Xid, an awake screen, a stream or a game of the person's end the run as always. Offline: `STALL=1 lab/rehearse`.

Listings hold the game's shader hashes and resource names: they go to `~/.cache/threshold/scratch/aberrant/listings`, never into the repository. `lab/listings.py` prints numbers only; only those and our conclusions come into notes.

| Outcome | Means |
|---|---|
| some shaders 2 : 1, ours 0 : 1, the third listing like the first | as meant: the numbers say how many steps a frame are saved |
| nothing 2 : 1, ours once | moved, but the second simulation still runs: wrong commands left out |
| nothing 2 : 1, ours never | it refused: `pair.flames.why` in listings.jsonl |
| ours more than once | several pools or several calls a frame: look at the order of the steps |
| the third listing unlike the first | the picture moved on by itself, or switching back leaves something: compare `two-two2.txt` |
| incomplete, or "too few presents" | nothing about the flames; the inspector's limits with this game |

## The Hiss' flames, and a fight: the plan (run on 30 December, r29 to r32; results below)

Quiver on rayblaster is r2840 since 30 December, 12:07: it can record 3D replays from inside a game (`QUIVER_REPLAY_CAPTURE_SOCKET`). Each launch says whether the game has that variable (`replay recording in the game: no`).

These starts (since r29) are the first with `VKD3D_CONFIG=fault` and `VKD3D_DEBUG=err` (Proton's own default is `none`, so vkd3d would say nothing): at a lost device vkd3d logs the driver's report with addresses and resources, if the driver gives one. `down` keeps `vkd3d-TIME.log`, the guard
puts it with its evidence. Not in the starts that time something: its cost isn't known. If the game starts differently with it, take it out (`VKCONFIG` in `lab/night`) and say so.

What for: feasibility.md, section 20. The build is `mod-314068d` (0.4.2: `debug.hiss_mask`, off by default, and the menu title's fix), 3840x2160 HDR, path tracing, full width, frame generation off, a still camera. Before the start: `lab/night put hiss boss office saves` (dxgi.dll 9d00aefb825d; `plain` needs no build, its save comes along); after `down`, `lab/night restore`. The scripts passed `NIGHT=1 lab/rehearse` at 13:43. All stand-in cases pass with the build.

| | | min |
|---|---|---|
| `lab/night start hiss` | Continue, a look before each key | 3 |
| into the Gap | G held for two seconds; walk to the red box until its lit panels fill a sixth of the picture; then nobody touches anything | 2 |
| `lab/night flames 11` | the eight settings below, 15 pictures each. 11: the metres of the box when its offset is -26 and that of far things -40: 4 / (1 - offset / far) | 4 |
| the box from far away | step back as far as it goes; `lab/night flames N` again with its offset there, only if the first one showed a gain | 0 or 4 |
| the rock in the Gap | the large dark one with chalk drawings: in front of it F is in the middle, behind the figure, and white dots mark other places on it. `lab/night page`: F and dots at their depths. F, a look, `lab/night page` on "Combat Ability Selection" and on what else the rock offers. **Only looking: nothing chosen, nothing reset.** Out again, `lab/night page`: F and dots as before | 5 |
| `lab/night down` | | 1 |
| *two minutes or more with nothing running* | the pictures of the box looked at meanwhile | 2 |
| `lab/night start plain` | the game without our mod, the same settings, limited to 60 by vkd3d; its save starts at the same spot as `boss`'s [S: both name the same one, and the player's file is the same]. In the world **nothing pressed**: `lab/night shot` twice, `down`. Then the way to the view of the user's picture, if it isn't in sight, and two more | 6 |
| *two minutes or more with nothing running* | | 2 |
| `lab/night start boss` | only if the first launch had no fault. The save before a boss, the 0.4.2 build | 3 |
| `lab/night same` | before anything is pressed: 3D, our mod in 2D, 3D: beside the pictures without the mod | 1 |
| the way in | up to the picture, F; `lab/night watch 40` over whatever plays, nothing pressed | 2 |
| `lab/night fight 40` | dodges and hits, a picture with each. **One try, five minutes at most**; if the character dies, that is the end of it | 3 |
| `lab/night down` | | 1 |
| *two minutes or more with nothing running* | | 2 |
| `lab/night start office` | only if no ordinary enemy's bar was seen in the fight, and no fault so far. The save at the field office in the open world; whether enemies are near isn't known | 3 |
| an enemy's bar | look for one, five minutes at most; `lab/night page` while its bar is in sight; `down` | 6 |

`lab/flames.py BOX game=.. moved=.. game2=.. moved2=.. shared=..` over the flames above the panels; `no-sep` with `no-sep-shared`, and `swapped`, each in a call of its own (their still parts are elsewhere).

| Outcome | Means |
|---|---|
| `no-sep` alike over 0.9 | nothing advances once per view; all of the difference comes from the two eyes' places |
| `no-sep` clearly lower | something does, or ray noise is enough to part them. `no-sep-shared`, just before it, tells the two apart: near 1 there means that the input is the same and the two fluids, which start `no-sep` as copies of one, part by themselves |
| `moved` and `moved2` above `game` and `game2` | the pattern is it: on by default at a distance worth choosing, after a look by the user |
| no gain, `no-sep` over 0.9 | the fluids part by the parallax alone: only one fluid for both eyes helps |
| right half stronger in `game`, left in `swapped` | it goes with the eye's place; still the right: with the second render, so it is ours, and `no-sep` shows it too |
| the state has `hiss_draws` 0 with the option on | the graph's commands aren't as read: nothing was tested. `hiss_made` 0: the texture wasn't taken, the log says why |

**The light at the hallway.** The user saw a pale haze and a bright, sharply outlined upper half of the figure, with 3D off as well. Haze and outline in the pictures without the mod: the game's own. Only with the mod, in `same`'s 2D pictures too: ours, and not from the second eye.
Only in 3D: from the second render. The haze may move: compare its place and the outline, not texels.

**The title.** Right: 0 between the halves by `offsets.py` for the title and for every run of a line; in the log no `part` or `marker` on those pages, with `ui: place` lines within 0.05 of the title, else the page showed nothing. No switch brings 0.4.1's rule back; the user's own picture and dump are the "before".
F and the dots at the rock's or the figure's depth, not 0, before and after the menu.

**The fight.** Three things to see: 3D holds in a real fight; a cutscene on the way is whole in both halves, no seam, nothing uncomfortably near; the boss's bar, which is part of the HUD at the top of the screen (the user, 30 December), is whole and at the same place
in both halves, offset 0 by `offsets.py`. It says nothing about bars over ordinary enemies unless some turn up.

**Bars over ordinary enemies:** the user sees them right with 0.4.1 ("they read well now"), so no save is needed for that. 0.4.2's rule must keep them: if any turn up in the fight, `lab/night page` while one is in sight, each piece `marker` or `part`. The saves tried before (30 December) end in climbs and drops, with the only enemies flying beyond reach. What a save should be from: standing on firm
ground in the open or in a large room, two or more enemies on foot in sight or a few steps ahead that haven't noticed yet, no jump or climb in between, a pillar or car to stand behind, health full, no cutscene or conversation about to begin; saved by hand if the game lets one,
else by leaving to the title right after the "saving" sign there.

## Results: flames, menu title, bars, fight (r29 to r32, 2026-12-30, 13:46 to 14:27)

rayblaster, `mod-314068d` (0.4.2 as of fbb5499), 3840x2160 HDR, path tracing, full width. No Xid, NVRM line or freeze. At least two minutes with nothing running between launches. Replay recording in the game: no, each time. With `VKD3D_CONFIG=fault` (since r29) the game
starts and runs as before; its cost isn't measured. r30 is the game without the mod.

| | | |
|---|---|---|
| **the menu's title** | right: "Inferno" and the torn-out word under it at 0.00, the pointer on the same tile as in the user's picture, where they are at +45.5 and +45.6 of 3840; the same place (0.6394, 0.4650, 2.17 m) lies behind it, all 262 pieces `flat`. A second ability screen: 184 pieces `flat`, all text at 0 | [M] |
| F and the white dots on the rock | own depths, -10.1 to -27.4 of 3840, before and after the menu within 0.3 | [M] |
| **bars over ordinary enemies** | **wrong with this build.** A bar at 45 m on the screen in five pictures of six; in the dumps (620 paints) 483 of 686 bars without a depth. Not fit to install. Cause and the new rule: feasibility.md, section 17. Left open by the new rule: bars beyond about 20 m while the game says it isn't playing (scenes, conversations) stay on the screen | [M] |
| the Hiss' flames | moving the pattern gains nothing; the per-eye copies of the fluid part by themselves. Numbers and what follows: feasibility.md, section 20 | [M] |
| the light at the hallway | the grey veil and the bright, outlined figure are in the game without the mod. **Open:** round patches with rainbow edges on the walls, in both pictures with the mod and faintly in the user's with 3D off, in neither of the two without it; The user's picture of 29 December (0.3.0) from where the save starts has streaks of the same kind, in a ring around the middle of the picture and across the figure's jacket: so on the screen, like reflections of the two bright windows in a lens [guess]. Today's pictures from that very spot have none, with the mod (one) or without (two): they come and go. To decide: 30 s of pictures from the same spot, without and with | [M], by eye |
| the way into the boss fight, and the fight | 40 pictures over scene and fight, the character standing still until dead: whole in both halves, no seam, also with debris close by; the boss's bar on the screen (offsets below 0.4 of 3840) | [M], 30 looked at, small |
| dodging and hitting | nothing: the character was dead before `fight` began | |

Slips. (1) `lab/night flat --help` isn't help: it turned 3D and rays off and stopped the monitor in r29; put back within a minute, pairs and rays ran again before the part that counts. (2) `lab/night fight 40` went on for three minutes after the character had died and sent its keys and clicks
into the death menu with nobody looking; as far as the pictures show it only moved the highlight. `fight` does five rounds at most now, then somebody looks. (3) `put` copies the frozen folder's missing write permission along, and `start` fails before the game: `chmod -R u+w` on rayblaster.

## 0.4.2 before it goes out: the evening of 2026-12-30 (run: passed)

Package `package-0.4.2` from 7dc9568, dxgi.dll 3dd04feda316, on both machines; full stand-in suite on that DLL passed (804), scripts rehearsed with `NIGHT=1`.

One start of the frozen package, `lab/night start evening`: 3840x2160 HDR, path tracing with Ray Reconstruction, full width, the game's own frame generation (dynamic) on from the start, the save in the open world. At most 60 pairs a second, `VKD3D_CONFIG=fault`.
Nothing is timed. New limits (the user, 30 December): only while the desktop isn't in use, that is nothing playing, no stream, screens asleep. `rays3d clear` refuses a start otherwise, and the guard ends the run when a screen wakes or a stream starts (seen twice running, about 4 s apart).

| Step | What | Right |
|---|---|---|
| 1 | after the load `page`, then the log | generation runs, both eyes whole, nothing refused |
| 2 | walk to ordinary enemies, `page` with some near and some beyond 20 m; `ui_dump` while the camera and they move | every bar `marker` or `part` at a depth, no bar on the screen; menu and HUD text 0 |
| 3 | `fight 5`, then a look, as often as the character lives | bars stay with their enemies; no freeze or fault (the thread fix) |
| 4 | the ability screens, looked at only | all text 0; F and the dots at the rock's depth before and after |
| 5 | `halves`: half width off, on, off, with generation on | both eyes whole, no second copy, 3D never stops |
| 6 | about ten minutes of play in all | no Xid, no stall, no stop, no message in vkd3d.log |

Then, if time is left, `start plain` with `series 20`, and `start light` with `series 20`, for the round patches with rainbow edges at the hallway: the same spot, nothing pressed, about 30 s each. In both: the game's. Only with the mod: ours.

**Run: r33, 17:00:42 to 17:12:59, passed. [M]** One start; ten minutes in the world with path tracing, Ray Reconstruction and dynamic generation in both eyes. No Xid, NVRM line, stall, stop or late picture after the load; vkd3d.log empty; no replay recording. Down by us, the wallpaper still paused as found.

| | |
|---|---|
| pairs | 31.9 a second on average, menus and loads after deaths included; graphics memory 17.5 to 19.7 GB, desktop included; one restart of the effect graphs, before the world |
| bars over ordinary enemies | in 1217 paints 321 bar shapes: 309 `marker` (120 nearer than 20 m, 189 beyond), 3 `part`, 9 `flat`. The 9 are single pictures in fast camera turns, 7 of them within 0.25 s as the character dies: the bar and its place are then more than 0.012 apart. In pictures bar and enemy agree: -28.60 against -28.49, -27.34 against -27.73 of 3840 |
| ability screen | title and text +0.00, header +0.01; every piece `flat`, with the place that moved the title in 0.4.1 behind it again |
| half width off, on, off | whole in all 22 pictures, turning too; on again among enemies for a minute, whole |
| fighting | two deaths, four rounds of hits, dodges and abilities; bars, effects and an explosion close by whole in both halves |

Not looked at: the depth of F and the dots at the rock (as before in r31), bars in cutscenes. Slip: after the first of two scripted rounds the character was dead, and the second round's keys and clicks went into the death menu; only the highlight moved.

## The last launches of 2026-12-30: long run, start with frame generation on, half width at the case

rayblaster, 3840x2160 HDR, path tracing with Ray Reconstruction, DLSS Performance, 60 pairs a second at most, the save of the sinkhole room. No Xid, no NVRM line in any of them. Pictures looked at one by one.

**The long run** (r23, 05:03:55 to 05:30:17, `step3-fgpt-9d8393b`, full width): 25.8 minutes of path tracing in both eyes, no fault. [M]
- Without generated pictures about 53 pairs a second, with dynamic 32 to 33 and 193 to 200 shown, steady for 12 minutes. The one long pause is the switch to dynamic, 1.2 s. Memory 13.5 to 14.5 GB, with dynamic 15.6 GB, level.
- Rows 3, 5 and 6 above. **Row 3:** a second place that specks, 30 pictures a value and 10 more at 1: none in either eye at 1, 2 and 3; specks at 0, in the left eye only. **Row 5:** key and icon -10.36 and -10.37 texels; dump: kind 18, `looked at`, `1 instances of 4`.
  In one picture, 1 s after walking, the key was at -0.08 and the icon at -10.70: a part left on the screen after the camera stops. 3c5e88a is the fix, checked by its stand-in case only (0.4.1), not in the game. **Row 6:** on the screen.

**Start with frame generation already on** (r25, 05:39:11 to 05:42:49, the same build, `FG=1`: the game's own setting at dynamic in the lab's copy). [M]
- The logo screens are flat, with the log line that generation is on. 25 s after the start, 16.5 s after the first picture, 3D follows by itself, before the first screen that wants a key. A pause of 1.2 s and some of 0.3 to 0.8 s while the start loads.
- Title 60 pairs, 241 shown. In the world 38 to 39 and 232 to 234. Half width on 60 (the limit) and 241, off again 39 and 234. Nothing refused, both eyes whole.
- Three minutes in the world, nearly all in one spot. Not tried: choosing it in the game's menu while in 3D, and whether the game keeps the choice.

**The second, wider copy of the scene at half width: seen with 0.3.0, gone with 9d8393b** (r26, 05:47:31 to 05:53:05, build 8dc7e0a; r27, 05:55:23 to 06:02:01). By eye, the same save, the same steps and camera.

| Where | 0.3.0 | 9d8393b |
|---|---|---|
| where the save starts, turning; half width on, off, on | whole, 30 pictures: **this spot shows nothing**, so the earlier passes here were no proof | whole |
| at the case, its key in reach; on, off, on | **on: the copy over both eyes, twice as wide** (a wall over the doorway, outlines of rug and figure at the right). Off: gone. On: back | whole, whole, whole |
| carrying the case, before the lit window, as in the report; on, off, on | not tried | whole, whole, whole |
| the same with dynamic: standing, turning, walking, half width off and on | not tried | whole, 9 pictures; 58 pairs, 232 shown |

r27 first ran without `stereo.frame_gen=1`, which the lab's file of this build doesn't have, so the first switch to dynamic was refused as meant and the monitor turned 3D off (its `BAD` is that). Set live, it worked. The package of 0.4.0 has the line.
What is proven is this one effect. Other effect graphs (the Hiss, the Gap at half width) go by the same sizes but weren't compared.

## Half width: the effect graphs (done 2026-12-30: results just above)

What failed in play: in one room a second, wider copy of the scene lay over the picture, with half width only. The cause is in raytracing.md, "Effect graphs". To see it, stand at the case with its key in reach; where the save starts there is nothing to see.
The room is known and copies of the person's saves reach it, one from just before and one from just after (kept outside the repo; lab copies only). Order: the room with 0.3.0 first, so that the
fault is known to show there; then 0.3.1; then the Gap, for the fog in stage e against f. The fault may show in the Gap too. `quiver lab shot <instance> --hdr` for each picture.

| step | right | wrong means |
|---|---|---|
| build 8dc7e0a (0.3.0), half width on | the wide copy is there | the place doesn't show it: the rest proves nothing |
| the same, `stereo.half_width` 0, 1 live | gone, back | not a matter of width |
| the 0.3.1 build, half width on | no copy; both halves alike apart from depth; trace: `effect graphs 1920 wide` | another graph input: next row |
| live, one at a time: `stereo.effects_once` 0/1, `stereo.stage` e/f, the game's transparent and SSR quality one step down | no change | the switch that changes it names the pass |
| half width 1, 0, 1 with the effect in view | the effect stops and starts again once, as at a change of resolution | stays gone: the restart |

## Markers and the reticle (waits for a go)

New in 0.3.1, never run in the game. Same launch as the effect graphs, 3840x2160 with HDR, half width on, path tracing as the person has it. Pictures: `quiver lab shot <instance> --hdr`, both halves.
An element's depth is read off the two halves: `x left - x right` in widths of a half = `m00 * 0.0325 * (1/z - 1/4)`, less when the close-up limit is at work; compare it with the solid thing it marks, by the same measure.

| step | right | wrong means |
|---|---|---|
| world, HUD as it is | trace `pair.markers`: `stopped` empty, `calls` and `paints` rising, `projected` above 0 when a marker shows; log: "markers and reticle at their depth available" | `stopped` names it: samples, or a call without a target |
| `debug.ui_dump = 2` with a waypoint in view | the waypoint is a `marker` with a `place` at the same x, y and a likely distance; its number and icon are `part` with the same place; quest log, player status, abilities `flat` | `flat` for the waypoint: compare its origin with the places. No draws listed: the vertex isn't the one we know |
| jump points (the reach ability), several in view, the choice moved from one to another | each at its ledge in both eyes, each once; the new one right in the first picture (`burst.py`) | depth slides in: matched to the old target |
| interaction prompt, "investigation" sign, conversation marker | at the thing; or `flat` for one that turns out to be fixed on the page: note which | |
| enemy with bar and level | bar, number and icon alike, and at the enemy; two enemies in line keep their own | |
| reticle at a near wall, a far wall, the sky, past an edge; with the player's body close to the middle | the same x offset as the surface; far away for the sky; never on the player's back | on the back: raise `stereo.ui_nearest` |
| a marker behind a wall, `stereo.ui_hidden` front, fade, fade_front; `ui_fade` 30, 100 | in front of the wall; faint at its own depth; both. The neighbours keep their brightness | |
| dialog panel | the right half shows the right eye's scene, no seam, no copy from the other eye | the backdrop's exchange |
| `stereo.ui_markers` and `ui_reticle` 0, 1; `mode` off, sbs; menu, map and "Forms" | back on the screen at once; 2D as without the mod; menus alike in both halves, reticle rule silent (`playing 0` in the dump) | |
| frame time, standing still, 30 s each way (GPU lock): both on, both off | the price of the page painted whole and twice: say it in the README if it is over 0.5 ms | |

Then, for the person's other reports:

- **Sliced number in "Forms"**: open an item with "+N" with the mod in 2D, then without the mod, then in 3D (there the page is painted whole). Sliced without the mod: the game's own.
- **Fog in the Gap**: stage e, then f, still and turning slowly; the glow's offset against the solid thing beside it. f becomes the default only if it is nearer to the solid thing's.
- **Black specks on a jacket**, in play with 0.3.0 at full width, path tracing and Ray Reconstruction, stage e: small, flickering, at the edges of saturated print, seen in the left eye only; none in 2D, none with the eyes swapped (few
  pictures), none after turning 30 degrees. Last on the list. First find an angle that specks; then leave camera and character alone, 60 pictures an arm, `lab/specks.py` on the same box. `swap_eyes` gives the first render the
  right camera and leaves it in the left half, so half and camera come apart:

  | arm | specks where | says |
  |---|---|---|
  | `mode` sbs | left half | the fault is there |
  | `mode` left (2D, the game's one render from the left eye's camera), then off, right | in `left` only | the game's own, from exactly there |
  | sbs, `swap_eyes` 1 | left half: the first render; right half: the left camera | |
  | sbs, `separation` 0 | left half only: the first render, whatever it sees; both or none: the place | |
  | sbs, `stage` d, f; then Ray Reconstruction off; path tracing off (`debug.renderer`) | gone with one of them | which pass |
- **Light on the curtain**: 2D and 3D, path tracing on and off. Ours only if 2D with path tracing doesn't have it.

## The infinite hallway: the plan (run in launch b), results below)

`stereo.feedback`, feasibility.md section 18: branch `wip/aberrant-hallway`, right on the stand-in (case `hallway`), never run in the game.
In a lab instance only, with a copy of the private save `user-1229-hallway`; no pictures into the repo.

One launch, 3840x2160 with HDR, half width off, path tracing as the person has it, stage e. Stand still, looking along the hallway; `quiver lab shot <instance> --hdr`
for the raw halves. In each picture take the offset (left eye's x less the right eye's, in pixels of the whole width) of the same thing in the room and in copies 1, 2 and 3: the lamp, the
opening's frame, the dark thing on the left. Also which side that dark thing is on: always the left, or the copies are flipped after all.

| | expected: room, copy 1, 2, 3 | found |
|---|---|---|
| 3D off | one picture; note the copies' sizes (0.5 each) | |
| `feedback` 0 | -41, +20, -10, +5 | |
| 1 | -41, -20, -10, -5 | |
| 2 | -41, -40, -40, -40; nothing nearer than the opening | |
| 2, `swap_eyes` 1 | the same with the other sign | |
| 2, separation 0 | 0 everywhere; the halves are equal but for noise | |
| 2, path tracing off, then ray tracing off | as with it | |
| 2, half width on | the same share of the width | |
| 2, turning slowly, then walking up to the opening | no jumping between the eyes, no doubled edges, no strip at the side; ripple and trailing as in 3D off | |
| 0, 1, 2 one after the other | changes at once, nothing left over; textures 0 again at 0 (`stereo`: `feedback`) | |

- Log: `feedback: texture N (W x H ..) is one per eye now`. W tells whether the game keeps the picture before or after DLSS. In `stereo`: `hallway` 1, `failed` 0, `shifts` rising by two per update.
- `hallway` 0 with `textures` above 0: another shader draws this room, and mode 1 may still be right. Both 0: the commands aren't what the notes say; back to 0 and keep the log.
- Every texture it lists is one to look at: something that belongs to the world and not to the eye only costs memory, but its look in both eyes must agree.
- Cost: frame time at 0, 1 and 2 on the same spot, under the GPU lock; memory from the log's MB.
- Then the same switch at a travel door, at a dodge's trail and on the Hiss' red glow (0 against 1).

What only the person can say: whether 2 reads as a hallway without end, and whether 1 or 2 is nicer. For that the switch goes into the options page once 2 has passed here.

## Results: markers and half width (2026-12-30, 00:39:34 to 00:59:04, one launch, build 547ba17047eb = 0.3.1 of cf1a6d4)

3840x2160 with HDR, path tracing and Ray Reconstruction, DLSS Performance, stage e. No limit on the frame rate. No crash or `NVRM` line. The next launch (0.3.0) ended with a hung card in the menu: raytracing.md, section 10.

| Part | Result | How |
|---|---|---|
| waypoint | **at its object**: -24.7 texels of 3840 between the eyes, the object -23.8; 0 with the setting off | measured |
| interaction prompt | key and ring at the object. **Fault:** the ring cut off at one side by about 6 texels | measured |
| prompt with words | words at their depth. **Fault:** the icon beside them stayed on the screen; **fault:** slivers of the last letter behind the words while the camera turns, mostly in the right eye | by eye |
| reticle | -25.8, the wall -25.5, at 11.5 m; comes forward over near things | measured |
| `ui_hidden` fade, fade_front | shown without a fault, but nothing was hidden at the time | |
| the room of the wide second picture, half width on and off twice, at two places | whole each time, pause menus too. 0.3.0 wasn't seen failing there, so this is no proof | by eye |
| cost, GPU lock, 3 rounds of 12 s | stage e 19.60 ms (51.0 pairs a second), with the HUD flat 19.19: **0.4 ms**. Stage f 50.97 a second: no difference | measured |
| not covered | health bars, jump points, a marker behind a wall, dialog panel, the Gap, the curtain, "Forms", specks on the jacket, the hallway | |

The three faults had fixes with stand-in cases (feasibility.md, section 17); in the next launch two of them held and the icon's didn't, below.

## Results: launches a) and b) (2026-12-30, 02:10:20 to 02:32:14 and 02:34 to 03:01:42)

a) is 0.3.1 (e735509), b) the hallway build (b61d925). 3840x2160 with HDR, path tracing and Ray Reconstruction, DLSS Performance, stage e, full width, limited to 60 pictures a second except where a cost is given. No new `Xid` or `NVRM`
line, no stop, no hang. Pictures looked at one by one; numbers from `offsets.py`.

| Part | Result | How |
|---|---|---|
| the ring of a prompt | whole in both eyes, at the object's depth | by eye, measured |
| the icon beside a prompt's words | **fault, still:** on the screen, its words at 5.2 m. It is path geometry (command 0x12), not the page's own shader (feasibility.md, section 17) | measured, dump |
| slivers behind the words while turning | none in 20 pictures | by eye |
| reticle | -12.4 at 5.9 m, -34.2 at 36.2 m, as the formula has it; whole in both eyes | measured |
| the sinkhole room, half width off, on, off, at two places | whole, 30 pictures each. 0.3.0 wasn't seen failing there, so this is no proof | by eye |
| **the infinite hallway**, `feedback` 0, 1, 2 | ceiling lamp of copies 1, 2, 3 in texels of 3840: 0: +19.5, -9.6, +4.2; 1: -18, -8.5, -4.2; **2: -35 to -38, -37, -39: every copy as deep as the opening.** Expected +20, -10, +5; -20, -10, -5; -40, -40, -40 | measured; the few with a likeness under 0.8 are weak |
| the same: eyes swapped, separation 0, half width, no path tracing | +43, +38; 0.0 everywhere; -37 for copy 1; copies seen, numbers unusable (a moving thing in front) | measured |
| the same: turning by steps, walking to the opening | the copies stay at one depth, both eyes alike; slight ripples in the frames' upper edges, in both eyes. Not seen in motion | by eye, 4 pictures |
| its cost, GPU lock, 3 rounds of 12 s | 24.95, 25.00, 25.20 ms at 0, 1, 2: **0.25 ms**; 18 textures, 197 MB, 102 at half width | measured |
| the Gap, stage e and f twice, 2D | whole, e and f alike, dots at their depth | by eye |
| "Forms", the same item (+3) as in the report | **not reproduced:** the number whole in 7 pictures in 3D and 12 in 2D, the first 1.4 s after the key; what comes before that wasn't seen | by eye |
| not covered | waypoint with the fade modes, health bars, jump points, a marker behind a wall, dialog panel, the curtain, the hallway with no rays at all | |

**Black specks on the jacket: ours, and narrowed down.** Seen in two rooms, 0.3.1 and the hallway build. Black are pieces of the figure and the letters, which are geometry of their own on the cloth.

| Setting | Specks |
|---|---|
| 3D, stage c, d, e, f, path tracing on or off | in the left half |
| 2D from ten camera angles, 3 pictures each; `mode` right; separation 0 | none |
| `mode` left (one render, the left camera) | yes |
| `convergence` 1000, separation 32.5 and 65 (the camera moved, the projection not shifted) | none |
| `convergence` 8, or separation 16 | none |
| `convergence` 2, or separation 65 | many more |
| `swap_eyes`, same angle | none in either half |
| from the other side of the character: as it is | none in either half |
| from the other side, `swap_eyes` | in the left half again |

So: only the render that comes first, only by the sideways shift of the projection, on the side it shifts to, from about 32.5 mm / 4 m on. Not histories (stage c), not rays, not the game's own.
Suspected, not shown: something is culled for the view before we shift it. Begin forgets the culled views once per update and we do so again before the second eye only (`pair.cpp`, `kCullReset`); if the game culls the main view between begin and
the first render, that eye draws with the unshifted view's list. To try: `kCullReset` before the first eye too. If that isn't it, the meshlets' occlusion test (`main_camera_occlusion`) is next.

**The lab's own faults:** `specks` had an arm with Ray Reconstruction off, which the mod refuses in 3D by design, so the part ended early in a). `2-no-rays` tripped the monitor: with all rays off neither eye builds a scene (`count` stood still, equal to `done`),
but the second eye's harmless first step counts as `second_alone`. Both arms are out; the monitor now goes by new ones only. It was changed during b), without a rehearsal; the guard wasn't touched.
Menus: Photo Mode closes, and the Gap opens, only by a key held for 1.5 s and 4 s. The pause menu remembers its last entry.

## Results of `new`, third try (2026-12-29, 09:54:31 to 10:00:08, half side-by-side, 1920x1080, build 0fbdd9c)

A saved game, back to the menu, a new game, and its whole opening scene into play: 37489 pairs, `missed`, `undrawn` and `effects lost` 0.
No crash, Xid or `NVRM` line. The pictures and the limiter's log (several lines a second) are not in the repository.

| Part | Result | How |
|---|---|---|
| depth | **real**, in play and in the scene: 91 % of the tiles shifted in the corridor | measured |
| limit, the picture | **works.** A face at 0.5 m: 3 % of the width at most with it on, 10 to 13 % with it off. An extreme close-up at 0.3 m: about 4 % and still settling, against more than 17 % (the end of the search range) | measured, 4 pictures each way; 1.2 s apart, so two of the four pairs show different moments |
| limit over time | of 581 readings in the scene, away from the switching, 18 were above 3.2 %. After a cut to a close-up the peak was 11 %, down to 3.3 % within 0.35 s | log |
| in play | 32.5 mm throughout. Abilities 1, 2 and 3 fired without a change of depth; Q, 4 and E did nothing visible | log, pictures |
| the wall | **the view, not a fault:** with the limit on the texture is nearly alike in both halves, with it off the left half is much smoother. `swap_eyes` was not tried | by eye |
| near depth in metres | **about right.** The character, whole in the picture: 3.5 m from the shift (at 32.5 and at 100), 3.3 to 3.6 m from its height if that is 1.8 m; `near_m` 3.79, for 5 % of the picture | measured, height assumed |
| the light one eye sees | open: counted 16 times, not in a picture | |
| aiming | the game has none; the camera lock (middle button) wasn't tried | |
| effect speed, conversations, videos | open | |

In the scene the pair count stood still for about 0.75 s at one cut. Whether the game does that in 2D wasn't checked.

## Results of `new`, second try (2026-12-29, 09:26:55 to 09:30:49, half side-by-side, 1920x1080, build 0fbdd9c)

**Depth is back** (`effects_once = 0`): 88 % of the tiles in the bridge corridor are shifted, -6 to +9 px. Then the guard ended the run, because an
ACMirage.exe was on the GPU. It wasn't the person: another agent's test. No Xid or `NVRM` line. The opening scene, aiming and the one-eye light weren't reached.

Near depth against the picture, facing a wall: from the shift between the halves (65 mm between the eyes, convergence 4 m) the character is at
2.8 to 2.9 m, at 32.5 and at 100 alike; the mod read 3.16 to 3.36 m. It gives the distance that 5 % of the picture is nearer than, so somewhat more is expected.
Scale and separation agree with each other; metres against something of known size: still open. `near_m` reads 0 while `max_crossed` is 0.

## Results of `new`, first try (2026-12-29, 09:07 to 09:20, one launch, half side-by-side, 1920x1080, build 37b3baf)

**Failed: no depth in 3D.** Both halves showed the first eye's picture (mean difference 0.3 to 0.6 of 255, no shift in any tile, also at 200 mm
between the eyes). The build of the main session had depth. Cause, measured: `effects_once = 1`. With it at 0, in the same launch and place, the halves differ
by 4.1 to 4.5 and are shifted. 32 commands per pair were left out all the time, in every scene; by inference the game's picture passes
through them. It went unseen during the run because every counter was right; `check` now measures the shift in its picture.
`effects_once` is 0 by default since. No crash, hang, Xid or `NVRM` line.

**Faulty commits on `wip/aberrant`:** d76a608, where `effects_once` came in, up to and including 6002545 (so also 37b3baf, 6b4b52a and f12a330). Built from any of
them, 3D has no depth unless `effects_once = 0` is set. Fixed in 0fbdd9c. `main` never had it (it holds dccc9ff). Skip them in a bisect.

| Part | Result | How |
|---|---|---|
| lens flares | **both halves, equally bright** (within 3 %, four pictures on the bridge with real depth). A light only one eye sees: counted 362 times, not seen in a picture | measured |
| cutscene signal | came with the opening scene (all three flags) and went when play began | measured |
| near depth | read ten times a second, 2 pairs old, none missed; 0.29 m at an extreme close-up, 3.8 to 4 m for the character in play. Metres: plausible, **not confirmed** | measured |
| limit, the numbers | in the scene the separation went down to 2.0 mm and back to 32.5; in play unchanged while attacking, and down only when a face stayed at 0.4 m | measured |
| limit, the picture | **not tested**: there was no depth to limit | |
| the wall | **not tested**, same reason | |
| effect speed | not answered. A burning glow and sparks looked alike in all three modes; `mixed` counted 10942 commands in the opening | by eye |
| conversations, aiming, videos | not covered | |

## Results of the main session (2026-12-29, 06:50 to 07:15, one launch, half side-by-side, 1920x1080, DLSS Quality, main v16 merged)

No crash, stop, `effects_lost`, Xid or `NVRM` line. 3D was switched on seconds after the world appeared and stayed on for about 23
minutes, but for the speed and flare tests.

| Part | Result | How |
|---|---|---|
| 3D on | 678 pairs in 5 s, 0 single updates | measured |
| floor highlight (`glint`) | VIEW: -0.032 with normal eyes, +0.032 swapped, 0 with both at one place. Not a fault | measured |
| turning and walking, e and f | no trailing light or fog in either half; f no better than e | by eye, stills |
| effect speed (`rate`) | **not answered**: the prop it was pointed at changes shape at random. Needs a slow, steady effect (fire, steam) | |
| pause menu, map, loadout | both halves | by eye |
| abilities (no enemy near) | debris, summoned helper, fire: both halves | by eye |
| cutscene (opening of a new game) | both halves, subtitles included; the blurred background follows the outline of the head in each half. 54 single updates and one restart on the way in | measured; by eye |
| loading another level | the loading video in both halves, then pairs again | measured; by eye |
| 1280x720 windowed and back | both halves right, also the pause menu's frozen background (Control's was doubled) | measured; by eye |

**Faults**

1. **Lens flares only in the left half**, in d, e and f. With the eyes swapped they stay in the left half, so the first call gets them and
   the second doesn't: an effect of the order. Control had the same (fixed on main: 332899a, ef0cfe5). **Fixed in the code, not run in the
   game yet** (feasibility.md section 14): the second eye starts from the first one's state, and both use the result of the eye
   that sees more of the light.
2. **Extreme close-ups can't be looked at**: in one shot of the opening the face is shifted by about half a picture between the
   eyes. **Control's limit is now in Aberrant too (`max_crossed`), not run in the game yet.**

In one cutscene picture a wall right beside the camera is smooth in the left half and shows its texture in the right one: most likely the
view itself, not a fault (feasibility.md section 14).

Not covered: a real fight, a scene in the middle of the game, effect speed.

**Before.** `scripts/build resonant && mods/resonant/test/run`, then `P=mods/resonant/lab/session; $P pre; $P make; $P watch 25; $P saves`.
`watch` starts `lab/guard` on rayblaster itself, so a lost connection doesn't matter. It takes the instance down on an Xid or `NVRM` line, a stall, the game
gone, the person's own game, or after the minutes given. Without it no later step runs; `down` ends it.

**Saves.** Use the copy of the person's saves (`$P saves`) first: they allowed copies in the lab, the originals are only read, and what is in
them stays out of notes and chat. Pick the save that is closest to a fight or a scene.
Only if none is, consider a downloaded one, as an **untrusted file**:

- a new empty folder per download, listed before it is unpacked; keep only files with the names and rough sizes of
  the game's own saves; no programs, scripts, links, or "trainers"
- a separate instance (`INSTANCE=aberrant-saves $P make`), never beside the person's copy, never into the person's folders,
  `net=quiver-only`, deleted afterwards. A crash there on load says nothing about the mod until it also happens with `--no-mod`
- not into the repo, not onto other sites; a save tied to another account that the game refuses is left at that

**The session (one launch, about ten minutes in the world).** Look at a screenshot before each key press in a menu.

| Minute | Part | Commands | Passes if |
|---|---|---|---|
| 0 | 3D as a player has it | `launch`, keys into the world, `ready` | pairs, no refusal |
| 1 | the floor highlight | stand by a shiny floor, still: `glint` (about 1 minute), again with its crop if the tile isn't the highlight | VIEW, or no difference. ORDER: note whether stage f removes it |
| 2.5 | in motion | `walk-look`: turning and walking, in e and in f | by eye: no light or fog that trails or sits differently in one half; f no worse than e |
| 3 | effect speed | a looping effect fills the crop: `rate WxH+X+Y` (about 1.5 minutes) | d left and e both near 1. e near 2: an effect still takes two steps: look at `steps_mixed` in `check`. CAN'T TELL: another effect |
| 4 | pause menus | `mark pause`, open and leave each page and the map, `check pause` | HUD and menus in both halves; no stop |
| 5 | combat | `mark combat`, a fight of a minute or two, two or three `shot`s, `check combat` | effects in both halves, effect lists as expected, no ghosts in one eye |
| 7 | cutscene | `mark cutscene`, let one play, a `shot` at a close-up and one with a blurred background, `check cutscene` | faces and the edge of the background blur fit in both halves (Control's cutout was shifted), close-ups can be looked at |
| 8 | level load | `mark load`, load a checkpoint or travel, `check load` | single updates while loading, then pairs again |
| 9 | resolution | `mark resolution`, change the resolution or DLSS quality in the menu, back, `check resolution` | restarts of the histories, then pairs; both halves right |
| 10 | off | `off`, `down` | the ordinary picture, no log line about a stall or a fault |

If the save has no scene or fight near, that row is **not covered**, and the report says so.

**Runs of their own**, each a relaunch, only if the session passed:

- `full`: 3840 wide with `output = sbs`, in a nested Hyprland, so it also shows the window tag (`check full` prints it).
  Switch frame generation on once in the game's menu: 3D stops and the log says why. Off again: 3D comes back.
- `hdr`: 3840x2160 with HDR, see "Next launch".
- `perf-launch`, then `perf`: off, 3D (e), 3D (f), five rounds of 20 s each, **under the GPU lock**, from one spot, vertical sync and frame
  limits off. About eight minutes. Quote the numbers with the lock, the resolution, the DLSS mode and the card.
- `restore` puts the instance back.

**`new`, before all of these: what was written after the main session** (all of it has only met the stand-in program). One launch in half side-by-side,
10 to 12 minutes, with a frozen package: `MOD=<copy of build/resonant/mod>` for every `session` command; note its commit and hash. `mark` and `check` around each; `check` prints
the counters named here. If a picture is wrong, set `max_crossed = 0` to see whether it is the limit.

| Part | Do | Passes if |
|---|---|---|
| lens flares | the bridge of the 27 h 37 min save, looking at the bright opening; `swap_eyes` 0 and 1 | the flare in both halves, equally bright, no flicker; `taken over` counts up, `queries drawn` in both eyes |
| a light one eye sees | step sideways until an edge hides the light from one eye, then the other | the flare in both halves until neither eye sees the light; `in one eye only` counts up |
| near depth in metres | camera close to a flat wall that fills the picture, `closeup 5`; `max_crossed = 0` and separations 32.5 and 100, a `shot` each. The shift between the halves gives the distance (formula under C, m00 from `view`) | readings, none missed; `near m` within about 10 % of that distance |
| close-up limit, cutscene | the opening of a new game: `closeup 120`, shots at close-ups, the worst one also with `max_crossed = 0` | `cutscene` comes with the scene and goes with it; close-ups can be looked at; no jump except at a cut |
| the same in a conversation | any conversation | `cutscene`; if `play`, the signal misses conversations: note `signal` |
| the same in play | `closeup 60` while aiming and letting go several times, walking, standing by walls | aiming leaves `separation mm` at the setting; no pulsing |
| a video | one that plays in the world or while loading, 3D on and off | same speed, same picture in both halves; `video steps skipped` counts up |
| effect speed | `rate` on a slow, steady effect; with `effects_once = 0` | e near 1. Near 2: effects run at double speed, and leaving their steps out needs a rule that spares the picture |
| the wall | the same shot with `max_crossed` 3 and 0, and with `swap_eyes = 1` | the smooth side changes halves with the eyes: it is the view. It stays: an effect of the order |

**Afterwards:** `down` prints any kernel lines. Write down what each `check` said, what wasn't covered, and what was judged by eye.

# Control: before these commits reach main

`main` merges cleanly (`git merge-tree`, 2026-12-29). Four commits on this branch change Control's DLL:

| Commit | Changes in Control |
|---|---|
| 1d10ade | id, name and version come from the manifest (`product.h`): log and ini names, the Quiver surface, the version shown |
| ed0778e | only the first class of DXGI factory and swapchain is hooked, a second one is logged and left alone |
| 6261de4 | stall report: plain line first, module list made earlier, on a thread of its own |
| 1e090cb | stall report: finds the presenting thread's stack; the fault log in the same commit isn't switched on by Control |

`src/stereo_common` and `mods/` aren't in Control's build. `src/core/hyprland` is unchanged.

**The check is a script**, `tools/lab/core-check`, for the laptop's `control` instance at 1920x1080. About fifteen minutes, two launches:

```sh
tools/lab/core-check prepare       # no game: builds main and main + this branch into build/core-check/{before,after}
DRY=1 tools/lab/core-check run     # prints the lab commands
tools/lab/core-check run --menu    # the check; without --menu the resolution and full screen part is skipped
```

It refuses to start if the instance is up or the person is playing. It takes the instance down and fails by itself on a lasting stall, the game
gone, a lost device, an NVIDIA kernel line, a game the person starts, a command that hangs, or 25 minutes in all; also when it is done or
interrupted. `result.txt` in `build/core-check/out` has one line per point:

1. Log and ini names, the manifest's version, Quiver connected, options arriving live.
2. The swapchain and `first present`, and **no** `is of another class` line. One there means Control creates
   a second kind of swapchain and ed0778e must not go in as it is.
3. `stall 7000` in the world: the report names the presenting thread, and "presenting again" follows. A level load stops the presents for more
   than 5 s in most of main's runs too (`control` r8 to r47: up to 35 s), so up to two more reports are fine if each has its end.
4. Frame generation at 2x, the highest multiplier, off, and 2x again, under the GPU lock, against the build before: 7 % lower fails.
   One run each, so a small difference proves nothing.
5. 3D in half side-by-side with frame generation and without, and after a jump to another level. With `--menu` someone changes the resolution and goes
   full screen and back in the game's menu, looking at a screenshot before each key, then `core-check menu-done`.
6. The options lint.

By eye, afterwards: the screenshots (two whole pictures), and that the save has ray tracing on, which the script can't tell.

## Result (2026-12-29, laptop, 1920x1080, ray tracing on, main 566059f against 566059f + this branch): all six points pass

The script itself printed FAIL for points 1, 2 and 5. Those were its own bugs (an early closed pipe, CRLF line ends), fixed since; the
verdict on those three comes from reading the run's log, and the fixed script hasn't been run again as a whole.

**Main 020d4a1 (Threshold v16) against dccc9ff: covered by v16 against v17.** v17 (dxgi.dll a178fb8f, `wip/v17`) contains
dccc9ff. Measured 2026-12-29 with `tools/lab/fps-ab` on the laptop, alternating launches, each under the GPU lock, 1920x1080, ray
tracing on, lobby; game updates/s, two launches of each build:

| | v16 | v17 |
|---|---|---|
| 2D, frame generation off / 2x | 80.2, 77.5 / 66.1, 64.7 | 78.5, 79.0 / 65.4, 65.4 |
| 3D, frame generation off / 2x | 40.1, 38.9 / 36.2, 35.3 | 39.4, 39.6 / 35.7, 35.7 |
| `[fg] enabled = 0`: 2D / 3D | 80.0, 78.8 / 40.4, 39.6 | 78.8, 79.8 / 39.4, 39.9 |

The same build differs by up to 3 % between launches; the builds' means differ by less than 1 %. The earlier check (r76, r77) may have
run beside a compile and doesn't count.

Frame rates, rendered / shown, one run each under the GPU lock:

| Frame generation | main | merged |
|---|---|---|
| 2x | 66.8 / 133.6 | 66.4 / 132.8 |
| 6x | 49.4 / 296.5 | 49.2 / 295.0 |
| off | 80.8 | 80.3 |
| 2x again | 66.7 / 133.5 | 66.3 / 132.7 |

Resolution 1680x1050 windowed, full screen, and back to borderless: every `ResizeBuffers` returned 0 and the presents went on.

**To be repeated before the merge into main:** main 020d4a1 (merged into this branch afterwards) changed `src/core/lab.cpp`, a shared file
(a new lab verb, `option`), and much of Control's stereo and DLSS code. Of the shared files, only that one changed.

Two faults in 3D that **main has as well** (seen in both builds):

- The lens flare of the lamp in the quarry is only in the left eye.
- After a change of resolution from the pause menu, the menu's frozen background shows both eyes in each half (four pictures), until the
  game is resumed (resuming was tried in the merged build only).

# Step 3: both eyes in one update

**Status: all stages passed** (2026-12-29, half side-by-side, 1920x1080, DLSS, no ray tracing or frame generation), about
3.5 minutes of walking in one building. Not covered: cutscenes, videos, combat, loading another level, a change of
resolution, `output = sbs`, HDR, speed. Same rules as above; wait for the GO.

## Second run (2026-12-29, 02:20 to 02:39, two launches, `PROTON_NO_FSYNC=1`)

| | Result | How |
|---|---|---|
| launch 1, stage a | 1646 pairs, no fault: section 13's constants fix holds | measured |
| launch 1, 3D off after stage a | **hang** at the first update with a HUD, in the UI's paint, waiting for a fence. Cause: feasibility.md section 13 | measured, cause static |
| launch 2, 0 and a | order `F F P` in stage a; 3D off and on five times, no stall | measured |
| b | halves differ by 0.005 (0 to 1), one picture each, HUD included | measured |
| c | halves differ by 0.034; far things further left in the left half, near ones further right; nothing missing in one half | measured; by eye |
| d | two transform stores skipped per pair; no ghosting or one-sided shimmer in stills taken while turning, sharper than c | measured; by eye |
| e | the effects lists were as expected in every pair; off and on five times; nothing doubled seen in stills | measured; by eye |
| walking and turning in e, about 3.5 min | three rooms, a fall with fade and respawn, the pause menu in both halves. In the last 76 s: 10314 pairs, 0 single updates, 0 restarts | measured; by eye |
| graphics driver | no Xid, no `NVRM` line, no `wine client error` in either launch | measured |

Three checks of `step3` were wrong. Two are fixed: it took the order of calls from totals since launch, it compared a part
of the picture with a moving prop in it (d was called bad; 14 stills each with 3D off and in d show the prop shattering in
both). One is not: it expects a config reload even when nothing changed (set `mode = off` first).

## First run (2026-12-29, 01:39 to 01:45, two launches)

| | Result | How |
|---|---|---|
| stall report | a Present held for 7 s is reported and its end too; without the stack lines (fixed, seen working in the second run) | measured |
| launch 1, stage a | access violation about 0.4 s after the hooks went in | measured |
| launch 2, stage 0 (hooks only) | 1618 updates, one call each, no fault | measured |
| launch 2, stage a | access violation within 7 ms, at `CONTROLResonant.exe+0x323ded4`, reading address 0 | measured |
| graphics driver | no Xid, no `NVRM` line, no `wine client error` | measured |
| later stages | not reached | |

Cause and the other things of the same kind: feasibility.md section 13. In launch 2 three menu keys were pressed without a
look at each screen in between, against the rule above; only the known screens appeared.

## Procedure

About 20 minutes. Nothing here measures speed. Ray tracing, path tracing, RR and frame generation must be off (the mod
refuses the pair otherwise and says so in the log).

```sh
scripts/build resonant && mods/resonant/test/run | grep -E 'FAIL|PASSED'     # no FAIL
P=mods/resonant/lab/step3
$P pre; $P make; $P watch; $P saves          # watch: lab/guard, on rayblaster, takes the instance down on a fault
$P launch; $P stall                          # at the first warning screen: is a stuck Present reported?
$P shot m1; $P key Return; ...               # look at each picture before each key (list under Results)
$P walk                                      # in the world, standing still, HUD showing: stages 0, a to e
$P down
```

`walk` stops at the first stage whose numbers are wrong, sets `mode = off` and leaves the game up for a look. After a stop,
don't try later stages.

| Stage | Checked by the script | Look at | If it's bad |
|---|---|---|---|
| 0: hooks only | updates count up, no pairs, picture close to the start | anything but the ordinary game | a hook, not the second call |
| a: draw twice, show one | order `F[wh](E()) F[wh](E()) P(D)`, pairs count up, one frame fence held per pair, output not touched, picture close to the start | flicker, missing objects | a second `renderFrame` doesn't survive or something is used up by the first: find out what before anything else |
| b: a picture in each half | two draws and one skipped clear per pair, halves equal within 0.02, each half the whole picture | sharpness of the squeezed picture; one half black or cropped | cropped or shifted: the drawing shader uses pixel positions (`drawn` in the output says which of the three paths). Halves differ: something changes between the calls (noise, exposure, particles) |
| c: each eye's camera | halves differ, each still the scene | near things further right in the left half; objects or shadows missing in one half only (second half: culling results of the first eye) | |
| d: each eye's history | two transform stores skipped per pair, no restarts after the first | the pictures taken while turning: ghosting, smearing, shimmer in one half only; DLSS sharpness back to that of `off` | one half ghosts: a history not in feasibility.md section 4 |
| e: queued effects in both (the default) | the effect lists were as expected | screen and prop effects made with the engine's effect graphs: in both halves, equal; in d they should be in the left half only (or in none, if the scene has none) | wrong or doubled in e, fine in d: ship d and take the lists apart |

On a fault the log has `fault:` lines (address, registers, stack) and `step3` says whether the process is gone or hung.

The HUD is in both halves at every stage, painted by the first call.

What comes next is step 4, above.

## Path tracing in 3D with frame generation: run on 2026-12-30

**Run 04:28 to 05:00 on rayblaster: works for both eyes at 2x, 3x, 4x and in dynamic mode, at full and at half width.** Build `step3-fgpt-9d8393b` (0.3.2 at 3026cf2 with this branch), path tracing and Ray Reconstruction as the person has them,
3840x2160 HDR, DLSS Performance, display at 240 Hz. No Xid, no `NVRM` line, no stall, nothing refused. All of it measured by the mod and in its rows of every presented picture, unless it says by eye. One place, one scene.

| no limit, under the GPU lock, camera still | full width per eye: pairs, pictures a second | half width per eye |
|---|---|---|
| nothing generated | 40.6, 40.6 | 65.2, 65.2 |
| 2x | 36.1, 72.0 | 54.3, 108.6 |
| dynamic | 30.4, 182.3 (6x all the time) | 45.0, 225.1 (5x) |

- **Dynamic at 240 Hz** aims at 230 (Streamline's number) and takes the most it has at full width, 6x, without getting there. With the limit of 60 and turning: 6x at 30 pairs, half width 5x at 45. Pairs fall by a quarter to a third against nothing generated:
  the delay between hand and picture grows with that, and wasn't measured. 4x, with the limit: 33 pairs and 134 pictures at full width, 47 and 187 at half.
- **Every picture right**, still and turning, at each factor and both widths: own eye in each half, one scene build per pair, none by the second eye. Half width off and on three times at 2x, 3D off and on three times in dynamic mode, 30 s standing, the pause menu
  (opened at 2x, changed to dynamic in it): all fine afterwards.
- **Graphics memory** (whole card, desktop included): at most 15.6 GB at full width in dynamic mode, 14.3 at half; 14.17 after each of the three rounds of switching.
- **Small bright things while turning**, as for `lab/fg`, summed over the turns (missing left and right; in one eye only, %). Few turns at 4x and dynamic, so those are rough:

  | | nothing generated | 2x | 3x | 4x | dynamic |
  |---|---|---|---|---|---|
  | full width | 4.3, 4.4; 3.3 | 6.1, 6.7; 5.0 | | 9.2, 8.1; 7.4 | 9.2, 10.4; 6.1 |
  | half width | 2.4, 2.4; 2.5 | 4.3, 4.8; 3.0 | 6.7, 6.5; 8.9 | 4.0, 4.0; 8.1 | 8.8, 5.5; 14.1 |

- **The infinite hallway** (`feedback=2`, full width; `lab/hall_fg.py`, px of the whole width, up to a second of steps forward until the lights go out of view): generated pictures have each copy as deep as rendered ones.

  | walking | copy 1, left and right light | copy 2 | copy 3, right | the offset trembles by |
  |---|---|---|---|---|
  | nothing generated | -38.1, -39.3 | -41.0, -42.0 | -45.0 | 0.3 to 0.7 |
  | 2x, rendered / generated | -35.9 / -35.9, -37.2 / -37.2 | not certain, -40.0 / -40.0 | covered | 0.3 |
  | 4x | -37.1 / -37.1, -36.6 / -36.5 | -43.8 / -43.8, -42.0 / -42.0 | -42.6 / -42.8 | 0.2 to 0.3; copy 3 1.1 |
  | dynamic (6x) | -34.0 / -34.0, -37.3 / -37.2 | covered | covered | 0.3 |

  The rows differ because each began some steps from the last. Not measured: copies 2 and 3 in dynamic mode and copy 3 at 2x, in motion (character or weapon in front). In the still picture of generated ones alone (2x) `lab/offsets.py` has copies 1 and 2 at
  -38.0 and -40.6. A second visit gave next to nothing: the copies' lights are off from there. Standing recordings after the first walk trembled more in some lights (up to 4 px at 2x) while the camera was still settling, rendered and generated alike.
- **The marker** in the hallway stays at -32 to -34 px in every place of the cycle. When the weapon floats in front of it, it comes to the front for that long, as it is meant to.
- **By eye** (screenshots, both halves): whole, HUD and menu text single, no ghosts of one eye in the other.
- **Not covered**: a fight, a cutscene, a load, fast motion with rays, frame pacing and delay, a real 3D screen.
- `feedback` said `failed 6` ("no texture in between") after the switches of `half_width`: an update left out right after a change of size; the notes of 0.3.2 have it.
- Three false alarms of `lab/pictures_fg.py` ended `run` early, 3D went off each time as it should, and the rest went step by step: at this size and in the dark the motionless HUD outweighed the scene; the turn was over before the recording at 40 pairs a second;
  the weapon close to the camera outweighed some pictures; and 3 px of play was too little for halves 1920 wide. Corrected there and in `lab/fg` (selftests pass, all earlier recordings pass; the rehearsals have not been repeated since).

The plan it followed:

(0.3.0 as it was released, `step3-fgpt-8dc7e0a`, goes with the scripts of 996d575.) Three things together: rays for both eyes, half width, frame generation per eye. Only after each has passed on its own: the first two have (r16,
above), and `lab/fg run` (next section) has too, on 2026-12-30. Before 0.3.0: build `step3-fgpt-23e324c` with the scripts of c39b4c6 (its switch was `rays3d`). Nobody plays, no other lab instance is up, no other session uses the card: `launch` asks `rays3d clear` and refuses otherwise.
It ends at 29000 MiB in use. `lab/fg-pt` does it, on an instance of its own (`aberrant-fg-pt`) with the same guard (`lab/guard`): the first `Xid` or
`NVRM` line kills the game. Same conditions as the first launch with rays: agreed to, and nobody at the machine. After a bad step the script turns 3D off as well.

```sh
PT=1 mods/resonant/lab/rehearse-fg         # stand-ins for quiver, ssh and the game: PASSED 2026-12-30, with the precautions below and the hallway
export MOD=~/.cache/threshold/step3-fgpt-9d8393b   # 0.3.2 (3026cf2) with this branch's frame generation (dxgi.dll 5c07074ae489), read-only; the same folder is on rayblaster.
                                                   # step3-fgpt-76d123c (0.3.1, dxgi.dll 88b302605581) is what `lab/fg` ran with; it has no `[debug] rows`: hall_fg.py finds nothing there
mods/resonant/lab/fg-pt pre                # reads only; `launch` wants 22 GB of graphics memory free
mods/resonant/lab/fg-pt launch             # 3840x2160 HDR, path traced, 3D off; the save in front of the hallway (SAVE); into the world with Continue (`key Return` only), a look before each key
mods/resonant/lab/fg-pt view               # once, there: from the hallway straight ahead to the lit room left of it; look at the picture
mods/resonant/lab/fg-pt run                # about 23 minutes (an estimate). UPTO=full: only full width, with the hallway
mods/resonant/lab/fg-pt hold walk 120      # then hold load 60, hold cutscene 60
mods/resonant/lab/fg-pt perf               # in `run` already, at each width; camera still; takes the GPU lock; the only part without the limit of 60
FG=1 THEN=6 mods/resonant/lab/fg-pt menu   # last: the pause menu, once
mods/resonant/lab/fg-pt down
```

| Step | Question | Done when |
|---|---|---|
| flat | is it path traced, with Ray Reconstruction, at DLSS Performance? | the game says so |
| full | both eyes, full width: as the person has it | one scene build per pair, none by the second eye |
| control, on 1, on 3, dynamic | nothing generated, 2x, 4x, dynamic | both viewports, as many pictures per pair as asked for, every one ok; memory |
| small | how many small bright things are lost while turning | a rate beside that of rendered pictures: a number to read, no verdict |
| perf | speed without the limit of 60: none, 2x, dynamic, under the GPU lock; what dynamic chooses for 240 Hz | numbers |
| hallway | the infinite hallway at full width with `stereo.feedback = 2`: nothing generated, 2x, 4x, dynamic, standing and some steps forward | copies 1 to 3 as deep in generated pictures as in rendered ones, in both eyes, and trembling no more: numbers to read (`lab/hall_fg.py`), and pictures |
| half, then control, on 1, on 3, dynamic, perf | the same at half width | the same |
| on 2, switch, twod and a minute in dynamic mode | 3x; the size changes while pictures are generated; 3D off and on | six times without a fault; memory doesn't grow from round to round |
| menu, last and by itself | the pause menu | as for `lab/fg` |

**The place** is the person's save of 2026-12-29 23:14 (`user-1229-hallway`): the camera looks straight into the infinite hallway, the lit room for the turns is 250 mouse px to the left. It suited `lab/fg`'s checks on 2026-12-30.
`launch` puts a copy into the instance as `night start` does and compares the sums. For the hallway the mod reads its nine rows between 368 and 376 thousandths of the height (`[debug] rows`, lab only), through the lights beside the openings.
Tried on a screenshot of 0.3.1 with `feedback=2` (2026-12-30, 3840x2160): `hall_fg.py` finds copy 1's lights at -41.5 and -41.6 px of the whole width, copy 2's at -40.2 and -42.9, copy 3's right one at -46.0; the left one is behind
the character there. With `feedback` 0 and 1 the copies weren't found at those places in screenshots, so only `feedback=2` is measured. In a recording it tells the rendered pictures from the generated ones by their sharpness.

**Not faults of frame generation**: the build has 0.3.2, whose markers and reticle at their depth, dialog backdrops and effect graphs at half width have not run in the
game either. A wrong picture is first compared with `renderer=fg0`, then with `half_width = 0`, `ui_markers = 0` and `ui_reticle = 0` (all live), before anything is
said about frame generation. A live switch of `half_width` restarts the effect graphs once. A marker that jumps or doubles only with pictures being generated is ours.

3840x2160 HDR from the start, as the person plays (`SIZE=1920x1080 HDR=` for less). Without generated pictures half width gave 65.5 pairs a second (r16,
measured); with 2x about 55 pairs, 110 pictures (an estimate: one eye's 2.8 ms for 2x at full output, for two halves). By eye: is the HUD clean in generated pictures (it should be now, as wide as its half), noise, ghosts in one eye.
If turning is "too fast to follow", `PAN_STEP=2`. In dynamic mode, aimed at 240: about 5x, 47 pairs, 235 pictures (an estimate from the same costs); `perf` measures
each factor. Fewer pairs means more delay between hand and picture: worth the person's own comparison with 2x.

## Frame generation in 3D: the first run

**Run on 2026-12-30, 03:13 to 03:27, on rayblaster: works for both eyes at 2x to 6x and in dynamic mode.** Build `step3-fgpt-76d123c`, no rays, 1920x1080 SDR, half side-by-side, DLSS at 1280x720, at most 60 pairs
a second. No Xid, no `NVRM` line, no stall. Everything below is measured with the mod's rows of each presented picture unless it says by eye.

| | Pairs, pictures a second | Pictures for a pair | Still | Turning |
|---|---|---|---|---|
| nothing generated | 60, 60 | 1 | ok | ok |
| 2x; generated ones alone | 59, 119; 56, 56 | 2; 1 | ok; ok | ok; ok |
| 3x | 60, 180 | 3 | ok | ok |
| 4x | 61, 243 | 4 | ok | ok |
| 5x, 6x | 61, 303; 60, 363 | 5; 6 | ok | ok |
| dynamic, aimed at the display (Streamline's aim: 230) | 61, 243 | 4 | ok | ok |
| dynamic, aimed at 119, 182, 241 | 60 | 2, 3, 4 | numbers only | numbers only |
| dynamic, aim changing every 30 pairs | 60, 175 | 2 and 4 in turns, 4 changes in 2 s | ok | ok |

- Streamline takes two viewports and reports status 0 for both; its count is the same for both. Its generated pictures do pass the mod's reading (generated alone: 1 for each pair, all read).
- **Depth**: turning, the right half's view sits as far from the left's with generated pictures as without: 7 px at the first place (2x, 3x, 4x, dynamic), 8 at the second (5x, 6x). Never the other way round: no eyes swapped.
- **Every picture in 3D had both halves**: over 30,000 in one unbroken stretch. The only uneven ones were with 3D switched off (then the halves are one picture's) and both black while loading.
- **3D off and on**, three times, at 2x and in dynamic mode: the game's own frame generation in between, both eyes afterwards.
- **Pause menu**, once, last: nothing generated in halves at 2x or in dynamic mode; both eyes afterwards, in dynamic mode.
- **By eye** (pictures of generated frames alone, turning and walking): whole in both eyes, HUD text sharp and single, the one marker in view single and at its place in both. While turning, generated pictures are softer than rendered ones
  in small bright things far away: two wall lights a few pixels wide were missing in one generated at 2x, and at 4x, turning fast, one eye had one and the other two. Counted afterwards in the recordings (`lab/small_fg.py`:
  bright spots of at most 6 of a half's 960 pixels, on nine rows, that the rendered pictures before and after both have):

  | | nothing generated | 2x | 3x | 4x | 5x | 6x | dynamic (4x) |
  |---|---|---|---|---|---|---|---|
  | missing in a picture, left and right, % | 7.0, 7.0 | 6.0, 9.0 | 8.5, 11.6 | 10.4, 11.3 | 7.8, 10.9 | 8.9, 11.0 | 11.3, 11.6 |
  | in one eye only, % | 4.5 | 5.9 | 6.3 | 7.7 | 5.8 | 5.2 | 10.3 |

  Without generated pictures the same is asked of every rendered picture between its neighbours. So the loss through generating is a few in a hundred, a little more in the right eye. 30 to 100 steps each, one place, no rays.
- Key labels that fade over a bright wall do so without generated pictures as well.
- The first switch from none to 2x held the picture for 1.1 s, once. Later switches didn't.
- **Not covered**: rays of any kind, HDR, 3840x2160, half width, a real rate below or above 60 pairs, frame pacing and delay, a cutscene, a fight, a load with generated pictures, the reticle, more than one marker, moving effects, a real 3D screen.
- Two faults of the check, not of the picture, corrected in `lab/pictures_fg.py`: in a dark place the HUD, which sits at 0, outweighs the scene. And stand where a turn of 600 px of the mouse (a quarter) crosses something lit;
  the first try turned through a dark corner. After walking, `control` has to be repeated: the pictures are compared with its recording.

The plan it followed. `lab/fg` does it (its head lists the steps), on the instance `aberrant-fg` with a guard of its own; `lab/rehearse-fg` runs it against stand-ins,
once as it should go and once with each fault. Ray tracing, path tracing and Ray Reconstruction off, 1920x1080, SDR, half side-by-side.

```sh
mods/resonant/lab/rehearse-fg          # PASSED 2026-12-30, with the precautions
export MOD=~/.cache/threshold/step3-fgpt-76d123c   # dxgi.dll 88b302605581, what it ran with. Older builds haven't got the limit: `launch` takes the game down again
mods/resonant/lab/fg pre               # nobody plays; `launch` wants 22 GB of graphics memory free, as `rays3d clear` does
mods/resonant/lab/fg launch            # then into the world with Continue (`key Return` only), a look before each key
mods/resonant/lab/fg run               # stand still where nothing moves near
mods/resonant/lab/fg hold load 60      # while loading a checkpoint; hold walk 60; hold cutscene 60
mods/resonant/lab/fg down              # after every end, a bad one too: it puts the wallpaper back
```

**Precautions since the hang of 2026-12-30** (raytracing.md, section 10; the same as for `night` and `longrun`, above; not a diagnosis). They hold for `lab/fg-pt` too.

- At most 60 pairs a second (`debug.max_fps`, `CAP`), from the first menu on; only `perf` lifts it, under the GPU lock. The game's pictures are limited, not the generated ones: 2x presents 120 a second,
  4x 240. The menu's rate is measured after the start, the pairs' at every check; over 1.5 times the limit ends the launch or the step. So every rate from `run` is a rate at the limit, not a speed.
- `launch` asks `rays3d clear`: nothing else up, no Xid in the last hour, no lab run on rayblaster for 2 minutes. It keeps the kernel's lines at the start and at the end (`kernel-TIME-….log`).
- The video wallpaper is paused before the game starts and put back by `down`, by a launch that fails, by the guard, or by its keeper on rayblaster 9 minutes after the guard's end time (`wallpaper` in `lab/common.sh`, as for
  `night`).
- Into the world with "Continue", not through the Load Game screen: it takes the save played last, or the one named with `SLOT=auto-4 … launch` (only in the lab's copy). `hold load` is a reload from the pause menu; if that goes
  through the Load Game screen, leave it out.
  `run` opens the pause menu once, as its last step, with the log and the kernel's lines saved before it: opened with 2x and changed to dynamic mode while it is open. Not checked any more: coming
  back from the menu with 2x. `lab/fg-pt run` doesn't open it: there `menu` is a command of its own, after `perf`.
- `key` takes a picture 1 s after each key. A launch that comes to nothing (no hooks, no limit, not on ntsync) takes the instance down itself.

| Step | Question | Done when |
|---|---|---|
| control | what do the checks say without generated pictures? | every picture ok |
| on 1 | 2x: does Streamline take both viewports? | status 0 for both, both present, 2 pictures for each pair; every picture ok |
| only | generated pictures alone | the same, one picture per pair |
| twod | 3D off and on | both eyes afterwards |
| on 2, on 3 | 3x and 4x | as for 2x, with 3 and 4 pictures for each pair |
| dynamic | the game's dynamic mode, aimed at the display | supported; it generates; every picture ok. Read the pictures per second: near 240? |
| factors | aimed at 2, 3 and 4 times the rate measured there; then at 2 and 4 in turns | the factor asked for each time; then both, changing, with every picture ok, still and turning |
| twod with `FG=6` | the same in dynamic mode | the same |
| menu, last | the pause menu, opened with 2x, dynamic mode from then on | nothing generated in halves for the menu in either mode; both eyes afterwards, in dynamic mode |

**How every picture is checked.** With `[debug] pictures = 1` the mod reads nine rows of each picture right before it goes to the real swapchain, which is
where Streamline presents its generated ones too (seen 2026-12-30: all of them are read). Each is checked for a black or darker half. `record = 240:NAME` keeps
the rows of the next 240, and `lab/pictures_fg.py` checks: as many pictures per pair as asked for; standing still, each half shows its own eye, and the
left half the left eye (against the recording without frame generation); turning, both halves move from picture to picture, alike. A half
whose generated pictures are copies, the other eye or black fails; `pictures_fg.py selftest` makes each of these faults.

### 0.4.1 in the game (30 December, 09:14 to 09:30, `lab/fg-menu`)

Instance `aberrant-fg-pt`, two starts of the frozen package (dxgi.dll c32ef8425762), 3840x2160 at 240 Hz (virtual display), HDR, path tracing, V-Sync off, at most 60 pairs a second except in the last row. Live, from the mod's log, the lab's counters and pictures looked at; no Xid.

| What | Result |
| --- | --- |
| Dynamic chosen by hand in the game's Graphics page, in 3D | The menu stays whole in both halves and nothing is generated in it. One pause of 1.2 s on the way back into the world, then both eyes in mode 3, all at 4x, 58 pairs and 232 pictures a second. |
| Saved | `"m_eDLSSFGMode": 6` right after leaving the menu and after quitting through the game's own Exit. |
| `frame_gen` 0 and 1 while playing, three times | 0: the game's flat picture with its own generation, the log says why there is no 3D and what to do. 1: 3D with generation again. No pause of 300 ms or more. |
| Prompt key after the camera stops (3c5e88a) | At the case's depth in all 28 pictures with the key (8 stops, walks of 500 and 1100 ms, the first picture within about a second, then every 1.4 s). `offsets.py`: -16.1 to -17.5 in the 17 measured. 0.4.0's code had shown the fault in one picture, so this makes it unlikely, not impossible. |
| Second start with dynamic saved | "still starting it" once at 8.7 s, 3D by itself at 25.3 s (the logos before that are flat), then Continue into the world with mode 3 in both eyes. |
| No limit, under the GPU lock (intervals between presents, generated ones included) | Standing 10 s: 232 and 235 fps, 1 % low 186 and 191, p99 5.1 and 4.9 ms. Walking and turning, 30 s and 120 s: 229 and 229 fps, 1 % low 170 and 174, p99 5.5 and 5.3 ms. No pause of 300 ms or more. |

Not covered: the mod's page in Quiver (the lab changes aberrant.ini), V-Sync on, a real display, other rooms.
