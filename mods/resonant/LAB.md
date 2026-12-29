# Aberrant: the first live run

**Status: not run yet.** The hooks were tested only against a stand-in program (`test/run`). This run decides
whether they fit the real game. Don't start it until the coordinator clears rayblaster.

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
$L list                                                 # is there already a `resonant`? whose?
$L create steam:3669870 --name resonant --display 1920x1080@60 --exe CONTROLResonant.exe \
  --proton GE-Proton11-12-hypxr-aw2
$L edit resonant mod_dir=$PWD/build/resonant/mod log_file=run:aberrant.log \
  'reload_pattern=config (loaded|reloaded)' dll.dxgi=n,b \
  env.PROTON_ENABLE_NVAPI=1 env.DXVK_ENABLE_NVAPI=1
$L up resonant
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
$L launch resonant --wait frame
$L shot resonant --settle 2
$L logs resonant                    # prints the run folder: aberrant.log, game.log
```

Expected in `aberrant.log`:

```
aberrant 0.0.1 (built ...), game image ... size 0x65c3000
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
| the game doesn't start | `$L launch resonant --no-mod --wait frame`. If that works, it is the proxy: stop and report |

## B. The trace

Getting into the world: wait for the title (`$L wait resonant frame --stable`), take a screenshot, and press
`Return` or `Escape` only on a screen you recognise as splash, title or menu. Choose Continue if there is a save. If there
is none, stop at the main menu: B still gives an answer for menus, and the person decides whether a new game may
be started or a save copied in as a fixture. The menu keys aren't known yet: write them down here.

In the game's display options choose: DLSS Super Resolution or TAA; ray tracing, path tracing, Ray
Reconstruction and frame generation off; no motion blur. Then:

```sh
$L set resonant 'install:aberrant.ini:[trace]enabled=1' --wait
sleep 3; $L call resonant calls; $L call resonant view; $L call resonant stereo; $L status resonant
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
$L shot resonant $PWD/build/c-off.png --settle 3
$L set resonant 'install:aberrant.ini:[stereo]mode=left'  --wait; $L shot resonant $PWD/build/c-left.png  --settle 3
$L set resonant 'install:aberrant.ini:[stereo]mode=right' --wait; $L shot resonant $PWD/build/c-right.png --settle 3
$L call resonant stereo                    # "moved" rises, "left_alone" stays 0
$L set resonant 'install:aberrant.ini:[stereo]separation=100' --wait; $L shot resonant $PWD/build/c-right-wide.png --settle 3
$L set resonant 'install:aberrant.ini:[stereo]mode=off' 'install:aberrant.ini:[stereo]separation=32.5' --wait
$L shot resonant $PWD/build/c-off2.png --settle 3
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
$L set resonant 'install:aberrant.ini:[stereo]mode=off' 'install:aberrant.ini:[trace]enabled=0' --wait
$L logs resonant; $L kill resonant; $L down resonant
```

Report the order strings per screen, the thread names, `view`, what the screenshots show and any Xid. Correct
this file and `feasibility.md`. **Go for step 3 if** the order is as expected on one thread, `view.check` is ok, C's
geometry is right and there was no Xid.
