# Ray tracing in 3D: what it would need

Now (0.3.0): with ray tracing, path tracing or Ray Reconstruction on, the mod refuses 3D (the game's own picture, unpacked, and a log line that names both ways out), unless
the option `stereo.ray_tracing` is on (off by default). **With it on, two eyes ran once, clean** (2026-12-29, LAB.md "Path tracing in both eyes: the first run"; the switch was
`[debug] rays3d = rt,pt,rr` then, gone since 0.3.0). This note was the plan for getting there. Tags as in [feasibility.md](feasibility.md): [S] read from the exe, [G]
judgement, [M] measured in this game, [C] measured in Control by Threshold (`docs/stereo.md`), an older version of this engine.

**In short.** The method stays: the same two calls. Three things are missing, in this order: one shared build of the scene for the rays (this is what
crashed the graphics card in Control), a second set of the ray tracing histories, and a second Ray Reconstruction history that is
proven to be separate. Then speed. By one eye's measured time, path tracing for two eyes at 3840x2160 with DLSS Performance would give about 38 to 40
pairs a second, and 60 to 64 if each eye is rendered at the half width it is shown at. **So half width per eye is the way to go**; the
HUD doesn't fit there yet.

## Order of work

| Step | What | Done when |
|---|---|---|
| 1 | (path tracing done, section 6; ray tracing without it still to do) **Measure one eye** in 2D: ray traced reflections, all ray tracing, path tracing with Ray Reconstruction; per pass if it can be had; memory. Needs no code | a table of frame times under the GPU lock |
| 2 | **One scene build per update**: the second call uses the first's acceleration structures | ray traced reflections only: ten minutes and several level loads without an Xid |
| 3 | **Histories per eye**: the list below | stills and motion: no ghost in one eye; `session glint` says VIEW |
| 4 | **NRD** a second time | the same with NRD chosen |
| 5 | **Ray Reconstruction** per eye, without path tracing first | the same, sharpness as in 2D |
| 6 | **Path tracing** with everything per eye: the reference | the same; frame time against step 1 |
| 7 | Sharing between the eyes, only if 6 is too slow | faster than 6 and not visibly worse |

Stop after any step and ship what is there: the refusals can be lifted one by one (reflections, direct light, GI, path tracing).

## 2. The scene build

**Why first.** In Control, building twice per update crashed the GPU within minutes in ordinary play (Xid 13, 109). The engine's
bookkeeping for each mesh counts renders: build, read back the size, compact one or two renders later. Two renders per update
broke those steps. What held was letting the second eye trace the first eye's structures and skipping its whole
update, counter included [C]. The same must be assumed here.

**Here** [S]: the same machine, newer parts. The builder is `*(renderer+0x310)`. One render calls, in this order:

| what | where | does |
|---|---|---|
| begin | `0x3040040`, from the graph pass `0x3026df0` | gives back the instances the last render dropped (`+0x300`, `+0x250`), drops the transient ones (`+0x1e8`) |
| update | `0x30411a0`, from the pass `0x3028040` | empties the lists of builds, compactions and refits (`+0x320`, `+0x330`, `+0x340`, `+0x4e8`), walks the bit sets of what changed and **clears them**, adds instances |
| ... its state machine | `0x3049910`, `0x304a970` per mesh | with the render counter: state 0 builds and notes the counter (`mesh+0xd0`), state 1 reads the compacted size back **when the counter is exactly 2 higher**, state 2 frees the big one on the next render |
| build | `0x3042820`, same pass | **counts the render** (`+0x550`), starts the jobs: `0x3045a80` (uploads, builds), `0x3044100` (refits by 1024; the last one builds the top level into `+0x530`) |
| wait | `0x3042ad0`, from the pass `0x3025b30` | waits for the jobs (`+0x510`), submits their command lists (`+0x520`), empties both, makes the graphics queue wait for the fence `+0x540` |

Two renders per update make "2 higher" one update: the size is read before the graphics card wrote it. That is Control's crash. The
update number `0x6172590`, which picks the refits of far objects, counts updates, so it needs nothing.

Corrected: `0x3042800` only copies a switch (which queue the jobs record for), and the three handles `0x611bdb8`, `0x611bdc8`, `0x611bdd8` aren't the
scene build and have no reader but the passes that write them (levels of detail and instances).

**Built, and run once in the game** (about 27 minutes with rays in both eyes, no Xid, always one build per pair [M]): `rays.cpp`. In the second call begin, update and build are skipped if the first call of the same update did them;
the wait runs, finds empty lists and a fence that has passed. Off unless `stereo.ray_tracing = 1`, which lifts
the refusals, and only when all three hooks are in, so there is no way to build twice. On the stand-in (`test/run`, case `rays`):
one begin, update and build per update, also when rays go off and on in a running pair.

The next update's refits write in place, but their queue first waits for a fence of that update's graphics work, so they come after the second eye's rays.
The structures are culled for the first eye with a margin ("Culling view expansion"): Control's 6.5 cm between the eyes made
no visible difference [C]. Hit counts would come from one eye only, or from both: harmless either way [G].

## 3. Histories

| history | where | per eye |
|---|---|---|
| ReSTIR reservoirs, visibility (`0x304f2d0`) | graph's kept list | since stage d |
| transparent reflections' colour (`0x3064510`) | graph's kept list | since stage d |
| direct light, in-house denoiser (`0x31ecf30`, `0x31a01e0`): diffuse x2, specular x2, moments, gradients | globals `0x611fcc0` `0x611fcc8` `0x611fd00` `0x611fd08` `0x611fd58` `0x6120240` | `rays.cpp`, stand-in only |
| reflections (`0x3211920`): input, output | `0x61196e0` `0x61196e8` | the same |
| diffuse GI (`0x32102c0`) | `0x6119b10` | the same |

**The globals are complete** [S]: each one that holds a texture of the engine's pool has an exit function that gives it back (`0x2ff9600`). There are ten:
these nine and `0x6112088`, whose pass is off (feasibility.md section 14). Histories inside objects can't be listed that way; none was found in the ray passes.
Each pass makes the texture it misses and a new one when the size changed, so null is fine for all nine [S]. The engine drops them
when settings change (`0x304f210`, `0x300a2e2`); the mod then gives back the other eye's.

What turned out not to be a history [S]:

- `0x6172600` to `0x6172610`: the pointer to the view and **this** render's camera position, set anew by each `renderFrame` (`0x3013520`).
- the ReSTIR object `*(renderer+0x350)`: its 16 bytes at `+0x10` are the last render's `shared_restir_constants`: settings and a frame number, no camera.
- light cells (`*(renderer+0x328)`, `0x3073820`): filled anew by every render. No ReGIR grid is built in this exe; only a shader's name is left.

Still open: noise. Both eyes draw the same random numbers, so it sits still on the screen: at screen depth, not on the surfaces. Control gives
both eyes the same numbers [C]; try both here [G].

## 4. NRD

One instance, made by begin when the size changes (`0x1d57c20`, kept at `0x5ed7438`), run by `0x3071b10` through `0x1d58330` [S]. Its histories
are inside it, so two eyes would mix. `0x61190ff` says that it is in use this frame; begin never sets it with Ray Reconstruction on. **Refused in 3D.**
A second one needs a second creation with the same settings and a swap of that global with its neighbours (`0x5ed7428` to `0x5ed744c`).

## 5. Ray Reconstruction

Read through, and nothing in the way [S]: options (`0x5ed7948`), constants, all tags (`0x1d9cee0`: colour, depth, motion, output, exposure, albedos, normals, hit
distance and the rest) and the evaluation name the one handle at `0x5cd49b0`, in every call, whose number the pair swaps (1 and 2). Nothing is remembered as
"already set". The matrices come from the view of that render. (`0x3025770`, suspected here before, only forwards to a pass.) To see in the game: memory for two, and that
the second history really is one.

## 6 and 7. Path tracing and the price

**One eye, measured [M]** (2026-12-29, rayblaster, RTX 5090, output 3840x2160 HDR, 3D off, path tracing 3 with Ray Reconstruction, one corridor,
camera still, `lab/rays.py`, GPU lock, three rounds of 8 s; memory is the whole card's, desktop included):

| DLSS mode | Rendered at | fps | ms | p99 ms | GB |
|---|---|---|---|---|---|
| Quality | 2560x1440 | 51.6 | 19.40 | 22.33 | 12.7 |
| Balanced | 2227x1253 | 61.7 | 16.20 | 18.67 | 12.8 |
| Performance | 1920x1080 | 74.9 | 13.35 | 15.29 | 12.1 |
| Ultra Performance | 1280x720 | 108.6 | 9.21 | 10.90 | 11.6 |
| Quality, output 1920x2160 | 1280x1440 | 86.1 | 11.62 | 13.94 | 12.8 |
| Performance, output 1920x2160 | 960x1080 | 119.1 | 8.39 | 9.97 | 12.7 |
| Ultra Performance, output 1920x2160 | 640x720 | 159.5 | 6.27 | 7.94 | 11.6 |
| Performance, no ray tracing | 1920x1080 | 134.0 | 7.46 | 8.93 | 12.4 |

At full output that is 5.8 ms plus 3.7 ms per million rendered pixels.

**Frame generation, one eye, full output [M]** (the same launch, from the frame counts in the mod's log over about 12 s each; three rounds of 2x, two of the others,
because the person started a game and the run gave way):

| | Rendered | Presented | More per rendered frame | GB |
|---|---|---|---|---|
| Performance 2x | 61.9 | 124 | 2.8 ms | 14.0 |
| Performance 3x | 56.7 | 170 | 4.3 ms | 13.7 |
| Performance 4x | 53.8 | 215 | 5.2 ms | 14.7 |
| Quality 4x | 40.6 | 162 | 5.3 ms | 15.6 |

**Two eyes, measured without frame generation [M]** (2026-12-29, r16: the same corridor, output 3840x2160 HDR, half width per eye, path tracing 3 with Ray Reconstruction, camera
still, GPU lock, three rounds of 15 s; the mod's own counts agree):

| DLSS mode | Each eye rendered at | Pairs per second | ms | p99 ms | Against one eye at half width |
|---|---|---|---|---|---|
| Quality | 1280x1440 | 49.7 | 20.13 | 24.96 | 1.73 times |
| **Performance** | 960x1080 | **65.5** | 15.27 | 20.31 | 1.82 times |
| Ultra Performance | 640x720 | 84.5 | 11.83 | 16.60 | 1.89 times |

The card held 14.1 to 14.6 GB, desktop included. Full width was not measured with rays.

**Two eyes, estimated before that run [G]; the rows with frame generation are still only this.** Pairs per second: rendered / shown. The low end takes 1.98 times one eye's time (what 3D costs without ray
tracing, measured), the high end 1.85 (a guess at what one shared scene build saves). Frame generation is counted once per eye, and at half width at half the
time (assumed: it goes by output pixels).

| | No frame generation | 2x | 3x | 4x |
|---|---|---|---|---|
| Quality | 26-28 | 23-24 / 45-48 | 21-22 / 64-67 | 20-22 / 82-86 |
| Balanced | 31-33 | 27-28 / 53-56 | 25-26 / 74-78 | 24-25 / 94-99 |
| Performance | 38-40 | 31-33 / 62-66 | 29-30 / 86-90 | 27-28 / 108-114 |
| Ultra Performance | 55-59 | 42-44 / 84-88 | 37-39 / 112-117 | 35-36 / 139-145 |
| Quality, half width | 43-47 | 39-41 / 77-82 | 37-39 / 110-116 | 35-37 / 142-150 |
| **Performance, half width** | **60-64** | **52-55 / 103-109** | 48-50 / 143-151 | 46-48 / 183-193 |
| Ultra Performance, half width | 81-86 | 66-69 / 131-139 | 60-63 / 179-189 | 57-59 / 227-238 |

Controls follow the first number, not the second: frame generation adds smoothness and takes a little response. A fight or a wide view will cost more than this
corridor; how much isn't known.

**Half width per eye** costs little to look at, because the display shows each eye 1920 columns wide anyway; what is lost is the smoothing from squeezing
3840 columns into 1920. The switch is `stereo.half_width = 1` (`src/half.cpp`; off by default; stand-in case `half`;
run once in the game, 2026-12-29: 114 pairs a second against 79 at full width without rays, HUD and pause menu whole in both halves, nine switches [M]). Static unless noted:

- **Sizes.** `0x30174f0` applies the settings. The mod hands it a copy with the output's width (`+0x654`) and the render width (`+0x664`) halved, rounded up to even; the
  back buffer (`+0x65c`, `0x6172538`) stays, so each half is drawn 1:1. DLSS and Ray Reconstruction get their sizes from those two. They ran at 1920x2160 with one eye (r15, live).
  The switch is made right after a present, once the picture is in halves, and taken back when it isn't: 3D off, or refused. Menus and
  loading screens between pairs keep it. Each switch is a change of resolution for the engine: expect a hitch.
- **3D view.** Its shape comes from the game's camera, not from the output. Right at 1920x2160 (seen, one eye). The close-up limit works in fractions of the picture.
- **HUD and menus.** The game lays them out for its own full size, whatever the renderer's output is, and the UI object (`renderer+0x598`) paints them
  1:1 into a texture as big as the output (`0x353e040`): at half width the right part was missing (seen). The shader that lays them over the picture
  (`0x353e3c0`) reads that texture texel by texel. So the mod paints at the full width and squeezes the texture once per update, with the engine's own copy (`0x3085b20`), for both eyes.
  Cost: one copy of 1920x2160 texels per update, and one texture.
- **Cinematic bars, lens effects.** Three instructions (`0x2ff6abd`, `0x2ff6ce9`, `0x2ff3301`) read the output's width to compare its shape with the camera's; with half of it the
  bars would be far too large. They read a number of ours instead, twice the width while it is halved. Done the first time it is switched on.
- **Effect graphs** (the Hiss' haze, distortions, dissolves; anything built with the engine's GfxGraph): the second copy of the scene seen in play on 2026-12-29, twice as
  wide, gone at once with half width off. The graphs are evaluated by the *game's* side, which has the sizes from its own globals (`0x5cb6768` render, `+8` post, `+0x10` output;
  written by `0x1b44e70` and always full). Each update `0x1b252a0` copies them into the graphs' resource and at a difference sends what restarts the graphs; `0x1b23580` hands the
  resource to the nodes `RenderResolution`, `OutputResolution`, `EngineTextureResolution`, `EngineDepthBufferResolution`, `EnginePassResolution`, and takes the view's jitter from it. So
  a graph that asks for the resolution got twice the width of the textures it works on. Since 0.3.1 the mod hooks `0x1b252a0` and leaves half the width in the resource; the globals stay (the HUD
  reads them). A switch goes through the game's own change of resolution, once. Stand-in case `half`; **In the game** [by eye, 2026-12-30]: 0.3.0 shows the copy at the case in that room with half width on, 9d8393b doesn't (LAB.md, "The last launches of 2026-12-30").

**Every use of the sizes that half width replaces** (all references to the four globals of the renderer and the three of the game, followed one by one; static):

| who reads a size | gets | state |
|---|---|---|
| renderer, output and render size (`0x6172540`, `0x6172548`, `0x6172558`; about 25 and 100 functions): G-buffer, shadows, ray traced effects, path tracing, ReSTIR, denoisers, reflections, transparents, refraction, fog and volumetric spot lights, depth of field, displacement, upscalers, NGX and Streamline | half | right: all written by `apply`, from the copy we halve; textures and shader constants come from the same numbers |
| vector blur's kept buffers (`0x2f33f60`) | half | right: made again when the size changes. Its reach goes by the longer side, so it differs a little from full width: looks only |
| bars, lens effects (3 instructions) | full, a number of ours | covered |
| back buffer (`0x6172538`) and `end` | full | meant so |
| the HUD's paint, its composite, its backdrop | full, squeezed or stretched by us | covered |
| effect graphs (`0x1b252a0`) | half since 0.3.1 | **was the hole** |
| the game's HUD code (24 readers of `0x5cb6778`), the page's variables (`0x29cd700`), options menu, Lua, telemetry | full | meant so: the HUD is laid out for the full width |
| detail of view-dependent pictures (`0x1bdc7b0`) | full | harmless: at most one step finer than needed |
| material debug view (`0x3148610`) | half | not in play |

- **Not solved, to look at:** pixels are twice as wide as high on the screen, so blurs of a fixed size in pixels (bloom, depth of field, motion blur) may look
  stretched sideways, and so may film grain. Memory while both sizes exist is unknown.
- **With frame generation per eye** the picture without HUD becomes as wide as its half of the back buffer, which is what Streamline asks for (feasibility.md section 15). A switch of the width while pictures are generated
  needs nothing from us [S]: the game compares each of its picture copies with the size wanted, in each render, and makes it anew (`0x1d9e340`, `0x1d9e580`),
  and the sets change places around the second render, so each eye's is remade in its own. Path tracing and Ray Reconstruction go through the same place that hands over depth and motion
  (`0x3033530`). Not run either.

If the reference (6) is too slow, in order of risk:

1. lower render resolution per eye, fewer bounces: no code
2. the left eye's reservoirs of this update as extra candidates for the right eye, tested by depth and normal, **diffuse only**.
   It saves time only if the right eye traces fewer candidates of its own
3. diffuse GI of one eye projected into the other, holes traced
4. never: specular, reflections, refraction, transparent layers. They differ between the eyes, which is what makes them look right

That is Pharos's advice (feasibility.md section 10): scene build first, two full histories as the reference, sharing last. Its reason for
dropping the idea in Assassin's Creed, cheap ray tracing without reservoirs, doesn't hold here.

## Unknown

What two eyes really cost, in time and memory; ray tracing without path tracing; path tracing outside one corridor; half width per eye in the game; where the light grids are centred; whether a
second Ray Reconstruction viewport behaves; whether the headset or display can hide the noise at low resolution.

## 10. A hung graphics card in the game's menu, 2026-12-30, 01:01:17 (Xid 109)

Facts only. One hang proves no cause. All [M], from the logs of the run (`r19`), the guard, quiverd and the kernel; copies are kept outside the repository.

`Xid 109, name=CONTROLResonant, channel 0x0000003c, errorString CTX SWITCH TIMEOUT, Info 0x5c043`. No other `NVRM` line in the kernel log, which begins on 2026-12-29 at 21:59 (the machine started on 2026-12-28, and what was logged before is gone).
The guard killed the game in the same second, the instance was down at 01:01:19, the card idle and healthy at 01:01:47 (P8, 55 °C, 27654 MiB free).

**The last seconds** (quiverd's log for the key, the mod's log and its file time for the picture)

| time | what |
|---|---|
| 01:01:03.6 | Down: "Open" is chosen under the one game on the Load Game screen. A screenshot after it, finished before 01:01:09 |
| 01:01:12.33 | Return on "Open": the game goes on to that game's list of saves. **No save was being loaded** |
| about 01:01:12.5 | the last picture (the mod: none for 5360 ms, written at 01:01:17.85), pair 14086. That was 14994 presents after the start |
| 01:01:17.78 | the kernel's line |

The next screenshot was asked for 2.5 s after the key, so after the last picture: no capture was running at that moment, no config was changed, nothing recorded.
Whether the list came up isn't known: there is no picture of it.

**What ran, against the trips through the same menu**

| | slot 2, the hang | slot 1, fine | 00:38, cut off by our script after 25 s |
|---|---|---|---|
| build | 0.3.0 (8519b2b82efd) | 0.3.1 (547ba17047eb) | 0.3.1 |
| 3D in the menu | on, `sbs`, stage e | the same | the same |
| half width per eye | **on**: 960x1080 rendered for each eye | off: 1920x1080 | off |
| HUD | flat, painted once | painted per eye | painted per eye |
| pairs a second in the menu | 205 to 229 | 120 to 136 | not measured |
| power, temperature in the menu | 475 to 500 W, up to 79 °C | 520 to 550 W, up to 81 °C | not measured |
| Return on "Open" | 93.5 s after the start: the hang | 92.2 s after the start: fine, and the save loaded after it | never got there |

The same in all three: 3840x2160, HDR, DLSS Performance, path tracing with its denoising and Ray Reconstruction, frame generation off, GE-Proton11-19-hypxr-r2 with ntsync, gamescope at 240 Hz, the same saves,
one build of the ray scene per pair (`alone` 0). The mod had stopped nothing and logged no fault before the hang.
The hang came in the second start of the evening that got that far, half a minute after the one before was taken down.

**What else used the card**: the video wallpaper (mpvpaper, 710 MiB), SREyeTracker (498 MiB), hypxr-srweave, Hyprland, quickshell, Chrome, quiver-app, Steam. All of them were there in slot 1 too, and mpvpaper is the same process since 2026-12-28.
**Not known: whether mpvpaper was drawing** in slot 1, or at the hang. It has used 9 % of a processor core on average since its start, and next to nothing (0.08 s in about 90 s) from 01:02 to 01:04, so it plays at some times and not at others. Nothing logs when.

**Against the earlier cases** (all rayblaster, 2026-12-20, local time, CONTROLResonant, Xid 109 CTX SWITCH TIMEOUT, driver 620.85.02, the user's own desktop sessions, not gamescope; taken from the session records of the my-proton-ge project,
not from a kernel log we have seen; no mod is mentioned, but that wasn't noted for each)

| time | channel | Info |
|---|---|---|
| 12:26:28 | 0x38 | 0x21c01c |
| 12:30:29 | 0x38 | 0x1dc025 |
| 14:25:14 | 0x19 | 0x8c01a |
| 14:32:31 | 0x21 | 0xd8028 (at 14:33:36 an Xid 31, MMU fault, from the same process) |
| 14:42:44 | 0x1c | 0x8c01e |
| 15:07:12 | 0x1c | 0x8c022 |
| 15:13:00 | 0x1c | 0x8c022 |
| 15:19:59 | 0x1c | 0x8c020 |
| 15:39:34 | 0x1c | 0x2ac020 |
| 21:25:20 | 0x37 | 0x2c038 |

None is equal to ours (0x3c, 0x5c043), but they also differ among themselves, so the values neither link ours to them nor separate it from them.
Many of them came within about a second of opening a menu or a dialogue choice with path tracing on; ours came within about half a second of a menu key, with path tracing on.
That project's leading suspect is the mpvpaper wallpaper (with it paused, the same settings ran about 2 hours without an Xid); not proven. It never got the hang in the lab: 26 menu cycles in gamescope, 30 under headless Hyprland.
Control's hangs with two scene builds per update were Xid 13 and 109 too [C].

**For contrast, without an Xid**: 137 minutes of the user's own play with 0.3.0, half width on at first and then off (how long isn't noted here); 20 minutes of slot 1 with 0.3.1, in which half width was switched on and off six times, in the world and in the pause menu;
the runs in LAB.md, among them the long one at half width (df30ae5).
