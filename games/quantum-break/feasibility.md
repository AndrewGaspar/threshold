# Quantum Break (steam:474960): stereo 3D and mod feasibility

Exploration only: static reading of copied binaries plus the web. **Nothing here was run or checked live.**

Conventions: addresses are RVAs per module (`renderer+0x…` = `renderer_x64_f.dll`, image base
0x180000000). "export" = the DLL's demangled export table; "static" = read in Ghidra decompilation or
disassembly; "string" = a defined string and its xref; "web" = the linked page; "inference" = my reasoning,
not established. "Control" facts come from `re/stereo.md` and `docs/stereo.md`.

## Verdict

- **Same-frame stereo is feasible, with Threshold's own method** (two world renders inside one engine
  frame). Confidence: high that the structure allows it (static), medium on the amount of per-eye state and
  side effects still to find (that took most of the work in Control).
- The renderer is an older version of Control's, with the same thread model, the same virtual methods, the
  same view layout and in places the same object offsets. It is simpler: no render graph, no ray tracing, no
  DLSS, a retained-mode HUD.
- **The practical obstacle is testing, not the engine**: the game exists only as a Steamworks copy whose exe
  carries SteamStub, and the project's lab refuses Steamworks copies by design. That needs the user's decision.
- DLSS super resolution / DLAA is realistic: the Luma mod already ships it for this exact build (web, source).

## 1. Build facts

Steam build id 1412244, installed on rayblaster, `QuantumBreak/dx11/` (appmanifest). Linked 2016-10-20 (PE
headers). PDB paths `w:\quantum\steam\code\remedy\bin\v140\x64\Final Steam\*.pdb` (string).

| File | sha256 | C++ exports | also exported, same mangled name, by Control's |
|---|---|---|---|
| `renderer_x64_f.dll` | `ecae3aa053ffe9ec37195198f0cc789c60fd8408a889c2593ea78fa0f74dd902` | 3223 | 1734 |
| `d3d_x64_f.dll` | `70aa964c49a41a45ba4a446d7801320f0ba139e847ba8cf62d98b60074591aa9` | 717 | 268 |
| `rl_x64_f.dll` | `59d6bee5a7b721763c2fbcda7e8d1a56001c312042e94018791bfabb685aae25` | 5302 | 3413 |
| `app_x64_f.dll` | `9ae7e7c25691723f79f225452ef8bf085ee0b6e7506e9d9f17242b18b71ce70a` | 278 | 266 |
| `physics_x64_f.dll` | `09a7914a469467e7ab87ebcc1d8d11594c8766627847b68c4e95426d926c6343` | 2871 | 253 |
| `ai_x64_f.dll` | `8c79ad5b6947866a60a3db414af031f02a93a1047996b8b0ed110a48a0252238` | 3717 | no counterpart |
| `snd_x64_f.dll` | `42845cdd808faae7f79e94029a4daaba983afd0cdfdd07de33616db69dd7292b` | 806 | 295 |
| `VideoStreamer_x64_f.dll` | `96c5ce3708c690300019dc6a6019854308f9d359c77ba7307ae47157b94c1bcf` | 100 | no counterpart |
| `QuantumBreak.exe` | `2e3baf80750f8462469fee270b6054496bda73de541bb19e72ad1ea26de4715b` | none | |

- `renderer_x64_f.dll`: PE TimeDateStamp `0x5808affa`, SizeOfImage `0x768000` (the pair to check before hooking).
- **The exe's code is encrypted**: `.text` entropy 8.00, entry point in a `.bind` section (entropy 7.99), the
  SteamStub layout. Analysis stopped there; no exe address appears below. The engine DLLs are plain (`.text`
  entropy 6.2-6.5) and hold everything the stereo work needs.
- API: Direct3D 11. `d3d_x64_f.dll` calls `D3D11CreateDeviceAndSwapChain` (import, static). A `dx11/` folder
  is the only one: this is not the Windows Store D3D12 build, though its RVA-free structure may match.
- RTTI and debug strings (tweakable names, PIX event names, resource names) are present in the renderer.
- `games/quantum-break/scripts/dump-exports` reproduces the export lists.

## 2. Render frame

Threads (static): the renderer thread "RMD - Renderer Thread" is `renderer+0xe4710`, looping over
`RendererThreading` packets as in Control. The exported `RendererInterfaceWrapper` methods only post packets.

`RendererInterfaceWrapper::renderWorld` (`renderer+0xdf290` and `+0xdf350`, exports) builds a `rend::View`,
calls `VisibilitySystem::launchAsyncQuery` (`+0x196120`), then posts a copy of the `m::View` (static). Same
as Control's.

`rend::RendererX86`, vtable `renderer+0x3329f0` (RTTI), instance from the exported `getInstance` (`+0xfe190`):

| Method | QB slot, RVA | Control slot | Evidence (static) |
|---|---|---|---|
| setScreen | 2, `+0x1057f0` | 2 | writes viewport offset, output, back-buffer, render sizes; calls `resizeBackBuffer` |
| begin | 12, `+0xf7be0` | 14 | `++renderer+0x49adf4`, `FrameBeginHandler::beginFrame` |
| **renderWorld** (2 spaces) | **13, `+0xfff30`** | 15 | `setView(*(this+0x4d8), arg)`, then renderFrame |
| renderWorld (1 space) | 14, `+0x100000` | 16 | the same, second space 0 |
| **renderHUD** | **15, `+0xff520`** | 17 | "HUD" event, `ShapeEngine::render(…, 1)` |
| **end** | **16, `+0xfa2d0`** | 18 | blits `+0x3d0` to the back buffer with `copy.rfx/copyWithGamma`, stores previous views |
| high-res screenshot prepare / tile / save | 22 / 23 / 24 | 25-27 | tile index and count, sub-pixel offsets |
| present | 26, `+0xfebd0` | 30 | `d3d::Device::present`, or deferred to `begin` |

Which of slots 13/14 the game uses is unknown (the caller is in the encrypted exe): hook both.

Inside renderWorld (static):
- `renderer+0xff980` renderFrame(this, mainView, space, space2): sets sizes, builds the jitter (4 phases, table
  `+0x474830`) and a local jittered `rend::View` with `+0x152500`, then calls the body.
- `renderer+0x1000c0`, the frame body (15 KB, one straight function where Control has a render graph): scene
  update, visibility, shadow maps, G-buffer and lighting (`+0xfa850`), effects, DOF, vector blur, auto
  exposure, flares, final image, TAA/upscale, in-world HUD shapes.

Signatures (first bytes):

| RVA | Bytes |
|---|---|
| `+0xfff30` | `48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 57 48 83 ec 30 48 8b d9 49 8b f1 48 8b 89 d8 04 00` |
| `+0x100000` | `48 89 5c 24 08 48 89 74 24 10 57 48 83 ec 30 48 8b d9 49 8b f0 48 8b 89 d8 04 00 00 48 8b fa` |
| `+0xff520` | `40 53 55 56 57 41 54 41 56 41 57 48 81 ec 80 01 00 00 48 c7 44 24 70 fe ff ff ff` |
| `+0xfa2d0` | `40 55 56 57 48 81 ec 00 01 00 00 48 c7 44 24 50 fe ff ff ff 48 89 9c 24 38 01 00 00` |
| `+0xf7be0` | `48 8b c4 48 89 48 08 41 56 48 83 ec 70 48 c7 40 c8 fe ff ff ff 48 89 58 10` |
| `+0xff980` | `48 8b c4 55 57 41 54 41 56 41 57 48 8d a8 38 f8 ff ff` |
| `+0x1000c0` | `40 55 53 56 57 41 54 41 55 41 56 41 57 48 8d ac 24 d8 e0 ff ff` |
| `+0x1528f0` | `40 57 48 83 ec 30 48 c7 44 24 20 fe ff ff ff 48 89 5c 24 48` |

**Submission.** One immediate context. Worker jobs record G-buffer and primary passes on D3D11 *deferred
contexts* (`CreateDeferredContext` in `d3d+0x18400`, `FinishCommandList` in `Device::finishThread`), and the
renderer thread executes the lists inside the body (`executeDeferredThreadCleanup`), after waiting for the job
category (seen for the G-buffer; static). So a copy made on the immediate context between two renderWorld calls
should be in order (inference). Control needed D3D12 list-ordering care here; D3D11 does not.

**Present** (static): `d3d::Device::present` (`d3d+0x1e800`) calls `IDXGISwapChain::Present(interval, 0)` on
`Device+0x20`. The swapchain is B8G8R8A8_UNORM, 2 buffers, DISCARD. The tweakable "Renderer:Present on begin"
(`renderer+0x49bde8`) moves Present into the next `begin`. D3D11 always renders to buffer 0, so skipping a
Present cannot desynchronise a buffer index as in Control.

## 3. Does Threshold's approach carry over?

**Yes (static).** renderWorld copies its `m::View` argument into the main view `*(RendererX86+0x4d8)` and runs
to completion on the renderer thread. The frame counter, previous-view storing and Present are outside it. The
engine's own high-resolution screenshot support renders several offset tiles per picture.

Layout check: `rend::View` holds the `m::View` at +0x10 (world-to-view +0x20, view-to-world +0x80,
view-to-clip +0xe0), stored previous clip +0x3d0, previous world-to-view +0x450, has-previous +0x4b0. These are
**the same offsets as Control's** (static: `+0x1528f0`, `+0x152500`, `+0xfff30`).

Differences that matter:
- `m::View::setViewToWorld` / `setViewToClip` are **not exported** here. `rend::View::setViewToWorld` and
  `setViewToClip` are (renderer). Either bias the main `rend::View` at renderFrame (`+0xff980`), or fill all
  matrices of the `m::View` copy ourselves. The first is simpler, but `renderWorld` also stores the camera
  position (`+0x49aeb0`) from the argument, so the second is more complete.
- **Visibility has Control's trap.** The body's visibility step (`+0x197560`) waits without timeout on two
  semaphores (`+0x4a8530`, `+0x4a8460`) for one finished query each and returns the buffers to a pool. One
  query is launched per posted renderWorld, so a second render would wait forever, as Control's did. The fix is
  the same: give the right eye the left eye's results.

| Option | Quality | Cost | Effort |
|---|---|---|---|
| **World twice per update** | correct reflections, shadows, transparents, per-eye history | about half the frame rate (Control measured 0.50) | medium; most of the design exists |
| Alternate-eye frames | motion mismatch between eyes; TAA history must be split too | halves each eye's rate | low, but poor in motion |
| Depth reprojection of the second eye | holes at edges; wrong transparents, reflections, the time effects | lowest | medium |
| Driver-style per-draw stereo (3DMigoto) | good after many shader fixes | high CPU cost | high; needs its own stereo driver replacement |

**Recommendation: world twice per update.** The game is from 2016 and the target GPU is an RTX 5090, so GPU cost
is unlikely to decide this; the CPU cost on the renderer thread might (both inference).

## 4. Per-eye state

All static. Every history is pointer-held, so Control's swap method applies.

| State | Where | Control's counterpart |
|---|---|---|
| Previous camera | main view +0x3d0 / +0x450 / +0x4b0; stored for all views by `+0x1528f0`, called from `end` | same |
| TAA ring, 3 × {`m::View`, texture} | `SSAA*` at RendererX86+0x150: slot i at +0x40 + i·0x2f0, texture at +0x320 + i·0x2f0, index `counter % 3` | same layout, at +0x138 |
| SSR ping-pong | `SSAO*` at RendererX86+0xe8: +0x180 / +0x188, `counter & 1` | +0x100.. pairs |
| Screen-space diffuse ping-pong | same object: +0x198 / +0x1a0 | same kind |
| AO / sun-shadow buffers | same object: +0x160, +0x168, +0x170; which one is history is not resolved | same kind |
| Previous linear depth | RendererX86+0x440 / +0x448, swapped at the end of the body (`+0x102412`) | persisted graph resource |
| Previous colour (SSR input) | RendererX86+0x3e0, consumed and cleared in `+0xfa850`, refilled later in it | `lastcolorbuffer` |
| Object previous transforms | `Object`+0x70 → +0xa0, in `+0x1b68a0` at the end of the body, **only if tile index `+0x49ae10` == count `+0x49ae14`** | the same gate; Control's `tile_hold` trick applies |
| Previous skinning | bone sets keyed on a frame number (`+0x19a0f0`), gated on tile index < 1 | similar |
| Volumetric light | object at RendererX86+0xf8: +0x10 / +0x18, remembered camera +0x40..+0x70 | same idea |
| View-volume lighting | `+0x106860`, "VolumeLight:Enable Temporal Filtering"; fields not resolved | same kind |
| Auto exposure | object at RendererX86+0x188: pair +0x30 / +0x38, `counter & 1`. Sharing one exposure between the eyes is probably right (inference) | same question |
| `rand()` per render | called from `+0x285dd0` (scene update) and `+0x2a05f0` (SSAO/SSR) | replay for the right eye, as in Control |

There are no NGX features, denoisers or acceleration structures to split. GPU culling with a history (HZB) was
not seen; culling is Umbra on the CPU (exports). Things a second render may advance twice, all to be tested:
the terrain tessellator thread's lock/unlock, video decode start (Control needed to skip it), particle
simulation ("UpdateFlakeParticles", `ShaderEmitter`), GI (`renderer+0x492b50`), and the game's time-distortion effects.

## 5. HUD

`ShapeEngine::render` (`+0x27d230`, export) replays a **retained command list** (scissor, transform, draw
records). `ShapeEngine::clearBuffers` (`+0x279670`) is called from `end`, not from `render` (static). So
**renderHUD can probably be called once per eye**, with RendererX86+0x3d0 pointed at each eye's image. Control
could not do this (its Coherent UI paints once) and duplicates every draw instead. Two helpers called at the
start of `render` were not read, so this needs a live check. No Scaleform, Coherent, Noesis or Iggy string is in
any engine DLL.

`render(…, 0)`, the in-world shapes, already runs inside each world render, before the image is final. For HUD depth, each retained
draw record carries its own state, so per-element shifts look possible at record level (inference). HelixMod's
fix gave the crosshair the depth of the aimed target and offered HUD depth presets; plan for both.

## 6. Presentation

- The game renders the frame into RendererX86+0x3d0; `end` draws it to the back buffer at viewport offset
  `+0x49ae20`, output size `+0x49ae28`; back-buffer size `+0x49ae30`, render size `+0x49ae40` (static). These
  are Control's concepts one for one, so a 2W texture in +0x3d0 with a doubled output size should work unchanged.
- Full-width output needs a 2W back buffer. `present_set_width_scale` works at the DXGI level and should apply.
- Exclusive fullscreen stalled Control with a 2W swapchain; assume borderless only until tested.
- No Streamline and no frame generation in the game.

## 7. Injection

- `dxgi.dll` is not a direct import. The exe imports `d3d_x64_f.dll`, which statically imports `d3d11.dll`;
  DXVK's `d3d11.dll` imports `CreateDXGIFactory1` from `dxgi.dll` (checked in GE-Proton11-12). With `dxgi=n,b`
  Threshold's proxy in `dx11/` should therefore load before the exe's entry point (inference; needs a live check).
- Alternatives: `d3d11.dll` (proven here by 3DMigoto; two functions used by the engine), or `d3d9.dll`, of
  which the renderer uses only `D3DPERF_BeginEvent` / `EndEvent`: the smallest proxy, and it leaves
  `dxgi.dll` free for ReShade/Luma.
- The mod must only hook the engine DLLs. It must not touch the exe image: its code is decrypted by the Steam
  stub, and nothing here needs it. DRM stays as it is; the game must be started through Steam normally.

## 8. Prior art

**HelixMod 3D Vision fix** (DJ-RK, updated by masterotaku to v2.1, 2019;
[page](https://helixmod.blogspot.com/2016/10/quantum-break-steam-version.html)). 3DMigoto, Steam build only.
What it had to fix is a list of effects that rebuild positions from the depth and *one* camera:

| Fixed there | Expected when the world is rendered twice (inference) |
|---|---|
| Global illumination, spotlights, shadows, volumetric light, light clipping | correct: the engine's own matrices are per eye |
| Screen-space reflections | correct if previous colour, depth and history are per eye |
| Fog, generator electricity (were flat) | correct if drawn with the view's matrices |
| Time ripple effects | probably correct; the ripple may keep state across renders |
| Bloom and lens flares (treated as a flat post effect) | each eye computes its own; flare queries need a check |
| HUD, crosshair | not solved by two renders; needs our own depth |

Its known defects: bloom separating at high convergence, shadows breaking at extreme depth, GI at Medium
lighting surfaces differently per eye (High did not), a flat crosshair reported at 720p, and low GPU use because
the CPU limited it. It recommends in-game upscaling off for sharpness.

**Luma Framework** ([source](https://github.com/Filoppi/Luma-Framework/tree/main/Source/Games/Quantum%20Break),
listed as finished in its wiki; active in late 2026): HDR, tone mapping, DLSS/FSR, ultrawide beyond 21:9 and
black-bar removal. Its hooks check TimeDateStamp `0x5808affa`, and seven of its byte signatures match my copy
(checked), so it targets this build. Its source independently agrees with the view offsets, the frame counter and the TAA
functions above, and its authors validated them in the running game. The licence is non-commercial with
attribution: use it as a reference for facts, do not copy code.

**Camera tools** by Hattiwatti ([FRAMED guide](http://framedsc.com/GameGuides/Quantum_Break.htm)): free camera,
FOV, time stop, HUD toggle. The guide warns that its aspect override breaks the game's lights if left on.
A WSGF 21:9 fix also exists. I found no VR mod.

## 9. What else a mod should offer

1. **DLSS super resolution and DLAA: realistic, recommended.** The TAA/upscale functions (`+0x10bcb0`,
   `+0x10cd30`) receive the view, output, colour and depth in one place; velocity is `VectorBlur`+0x128 (string
   "VectorBlur::m_pVelocityBuffer", render size); jitter is in the view's projection (static). "Upscaling on"
   renders at 2/3 per axis (`setScreen`, static), which is DLSS Quality's ratio; off gives DLAA. Luma's notes
   list the traps: replace the 4-phase jitter with a Halton sequence, take depth before linearisation, feed
   linear colour, and fall back to the game's TAA during loading transitions. For stereo: one feature per eye.
2. **Frame generation: not a first goal.** To my knowledge DLSS-G has no D3D11 path, so it needs the frames
   moved to a D3D12 or Vulkan presenter; Threshold's `fg/` is D3D12 and reuses Control's own NGX, which this game
   lacks. Generic frame generation outside the game is the cheap alternative for 2D (inference).
3. Film grain, motion blur, DOF and similar: plain exported booleans in `rend::RenderOptions` (`FilmGrain`,
   `RenderVectorBlur`, `RenderDepthOfField`, …). Cheap to expose.
4. HDR and wider aspect ratios: Luma does both. Ultrawide patches the exe's memory there; not something to copy.

**Known complaints** (web). Launch, Windows Store version, 2016: could not hold 60 fps, uneven pacing, forced
upscaling that looked soft, no quit button
([GameSpot](https://www.gamespot.com/articles/quantum-break-on-pc-cant-run-at-60-fps-doesnt-have/1100-6438677/));
a patch made upscaling and grain optional and fixed frame timing, with native resolution costly
([Kotaku](https://kotaku.com/massive-update-fixes-a-lot-of-quantum-breaks-pc-problem-1774009227)). Ghosting
behind moving objects comes from the four-frame 720p reconstruction
([NeoGAF on Digital Foundry](https://m.neogaf.com/threads/digital-foundry-tech-analysis-quantum-break.1203754/),
seen as a search summary). Steam version: startup crashes and live-action playback problems, still open in the last notes
([Steam](https://steamcommunity.com/app/474960/discussions/0/340412628174842201)). Under Proton, search
summaries of ProtonDB reports say the game runs well but the streamed episodes do not; the page itself could
not be read. PCGamingWiki refused automated access, so its issue list is not covered.

## 10. Code sharing with Threshold

Line counts from `wc -l`; the split is my estimate.

| Part | Lines | Reuse |
|---|---|---|
| `src/core` (config, hooks, log, lab, Quiver, Hyprland, module lookup) | ~1,800 | nearly all; Control's DLL names and game id become per-game data. `present.cpp` is DXGI-level and mostly applies; its command-queue part is D3D12 only |
| `stereo/stereo.cpp` (modes, eye bias, convergence, visibility hold, output) | 1,730 | the logic, once engine calls go through a per-game table; the RT, FG and DLSS parts do not apply |
| `stereo/engine.h` | 232 | the format; every value is new |
| `stereo/eyestate.cpp` | 665 | the swap mechanism; a new, shorter table, no denoisers |
| `stereo/gpu.cpp` | 746 | rewrite for D3D11, much smaller: no barriers, fences or own command lists. `d3d::Device::copyRegion` is exported |
| `stereo/window.cpp` | 263 | likely; 266 of the 278 `app` exports also exist in Control's, offsets need re-reading |
| `stereo/ui.cpp` | 683 | little: written for Coherent and D3D12 draws |
| `fg/`, `dlss.cpp`, `nav.cpp`, `rsettings.cpp` | | no |

Roughly half the stereo and core code could be shared. The prerequisite is separating "what to do" from
Control's addresses and from D3D12 in `stereo.cpp`, which other Remedy targets would also need.

## 11. Risks, first milestone, live checks

Risks, ranked:
1. **No lab route.** `CLAUDE.md` says the lab refuses Steamworks copies by design, and there is no DRM-free
   build here. Without one, tests are runs of the user's own copy, started by the user. *User decision.*
2. **State advanced twice by the second render** (particles, tessellator lock, GI, time effects). The time
   effects are this game's signature and the least understood part. Each costs a debugging round.
3. **CPU cost** of the second render: HelixMod users already hit a CPU limit.
4. Live-action episodes under Proton: outside the mod, but they sit between acts and may block testing progress.
5. Users who also run Luma: both hook the same functions, and its single DLSS history would mix the eyes.

**First milestone (smallest proof): log, then one biased eye.** A proxy that loads, checks the renderer's stamp
and signatures, logs one frame's thread ids and call order for slots 12-16 and 26, and offers `mode = left /
right` by moving the main view sideways. It needs no GPU code and changes no history handling. Passing means the
proxy loads and the camera path is right. Second milestone: two renders with separation 0, visibility results
held for the right eye, and an image difference between the halves; that exposes risk 2.

Live checks needed:
- the proxy loads through DXVK's `d3d11.dll` under the game's Proton, together with SteamStub;
- slot 13 or 14 in gameplay, and once per frame; everything on the renderer thread;
- a second render does not hang once visibility results are held;
- `renderHUD` called twice draws the HUD twice;
- eye axis and sign, by measured disparity;
- a time stutter, a time rush, a combat scene and a checkpoint reload;
- the frame-rate cost, under the GPU lock.

Not established: who calls the renderer in the exe, cutscene and pause behaviour, which AO/shadow buffers are
history, the view-volume history fields, and the state behind the time effects.
