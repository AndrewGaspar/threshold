# CONTROL Resonant: same-frame stereo 3D feasibility (mod name: Aberrant)

Built since: both eyes in one update, half side-by-side, with the HUD (section 11; lab results in [LAB.md](LAB.md)). What ray
tracing in 3D would need is in [raytracing.md](raytracing.md).

**Verdict: feasible by Threshold's method; confidence high for the method, medium for the effort.**
The engine renders the world through one function which takes the view as an argument, runs on one
thread, and already supports world-only and HUD-only calls. Render it twice per update with a biased
view, capture each eye before the back-buffer blit, present once. The work is in the state that
must exist once per eye (temporal histories) or run once per update (entity/AS updates, HUD paint).

Everything here is **static**: nothing was launched. Tags say how each claim was established:
[S] disassembly/decompilation of the exe, [R] RTTI name, [Str] string, [I] import/export table,
[L] log of an earlier lab run that was only read, [W] web, [G] inference or guess.
Addresses are RVAs in `CONTROLResonant.exe` (image base 0x140000000).

## 1. Build

steam:3669870, buildid 27132321.

| file | sha256 |
|---|---|
| CONTROLResonant.exe (102,305,200 bytes) | `b8993da5edbc77d379a90e2c557d55b0dcf926d40a5086aaee9a9023af770180` |
| sl.interposer.dll | `c1ce704d4b0d573ac837a7e71081bba2e4ba11694d93cc161d0b3e0edf924262` |
| sl.common.dll | `8ef014c3f883512ef00861d0da1aa7e3c38e5d3a91853d2d6f3c2dc3520533b3` |
| sl.dlss.dll | `81648ed0745eb2d5a78c6940b37433d6c0d203ba568843bbed1742940f019832` |
| sl.dlss_d.dll | `3c053e64337612ecda4c1c0bfe669abb7f336207a2dfa6aac3fb2ce2e4067821` |
| sl.dlss_g.dll | `abe382a0322c0a2d3e82fd7d5904a48cd3540999c5c58484fecd4365ad7ab9d8` |
| NRD.dll | `f9d10127517564e7ff43e8fd1e362076fb40123ffdd288ba52a312f6f7a77870` |
| NRI.dll | `07e2b48f47dcbd9bbdfcc10e3001006136165c0899fe47746b4a57249ced7826` |

- **Not packed or encrypted**: `.text` is 59 MB with entropy 6.47 and disassembles normally; the
  import table is ordinary [S]. Steam is used through `steam_api64.dll` [I]; licence code was not
  looked at and needs no change.
- **One monolithic exe**, unlike Control: 650 exports, none of them the renderer's [I]. In exchange
  RTTI is rich (8,949 type names, many of them lambdas carrying the full signature of the function
  they live in), so functions can be named with certainty. `scripts/exeidx.py` (beside this note) indexes this.
- Direct3D 12 with the Agility SDK, Streamline 2.12.130 (DLSS SR, RR, FG, Reflex, PCL), NRD, FSR 2/3/4
  through the FidelityFX loader, MFSR, Coherent (cohtml/Renoir) UI, Bink video, Wwise, PhysX [I][Str].
- No stereo, VR or multi-view strings [Str].

## 2. The render frame

`rend::RendererInterface` is Control's class, evolved. Per game update:

| what | RVA | confidence | first bytes |
|---|---|---|---|
| game-side render (game thread) | `0x194fa10` | high [S] | `48 89 5c 24 20 55 56 57 41 54 41 55 41 56 41 57 48 8d ac 24 d0 fb ff ff` |
| render wrapper `(index, options, capture, debugger)` | `0x303d0e0` | high [S] | `48 8b c4 4c 89 48 20 4c 89 40 18 89 48 08 53 56 57 48 81 ec 50 07 00 00` |
| dispatch to the renderer thread | `0x303df80` | high [S] | `48 89 5c 24 08 48 89 74 24 18 48 89 54 24 10 57 48 83 ec 20 48 8b fa 48 8b f1` |
| begin frame | `0x300b8c0` | medium [S] | `48 8b c4 48 89 58 18 55 56 57 41 54 41 55 41 56 41 57 48 8d a8 08 ff ff` |
| **`RendererInterface::renderFrame(const RenderFrameOptions&, const FrameCapture&, const DebuggerRequests&)`** | **`0x3012a20`** | high [R]: 17 lambdas carry its name | `4c 89 4c 24 20 4c 89 44 24 18 48 89 54 24 10 48 89 4c 24 08 53 56 57 41 54 41 55 41 56 41 57 b8` |
| `rend::View::setView(m::View*)` | `0x2f28740` | high [S] | `48 8b c4 48 89 58 08 48 89 70 10 48 89 78 18 4c 89 70 20 55 48 8d 68 a1` |
| `rend::View` store-previous | `0x2f2b5c0` | high [S] | `40 53 48 83 ec 20 48 8b d9 e8 02 ff ff ff c5 fc 10 43 08` |
| scene update body (view constants, SL constants) | `0x30329a0` | medium [S] | |
| render graph (`OrderSolver`) reset | `0x30a7790` | high [S][R] | `48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 57 48 83 ec 20 48 8b 99 a0` |
| render graph solve + execute | `0x30a78c0` | high [S][R] | `48 89 4c 24 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8d ac 24 28 ec ff` |
| anti-aliasing / upscaling passes (addSSAA) | `0x301a0a0` | high [S] | `4c 8b dc 4d 89 43 18 49 89 53 10 49 89 4b 08 53 41 55 48 81 ec 38 01 00` |
| HUD pass declaration | `0x3024530` | high [R] | `48 89 5c 24 08 48 89 74 24 10 48 89 7c 24 18 55 41 54 41 55 41 56 41 57` |
| end of render (blit to back buffer, store previous) | `0x3012070` | high [S] | `48 8b c4 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 18 ff ff ff 48 81 ec a8 01 00 00` |
| present | `0x30173e0` → `0x1d847d0` | high [S] | `40 53 48 83 ec 20 48 8b d9 48 8b 49 48 e8` |

The listed bytes were compared with the binary at each RVA (all match). They verify a known address;
only `0x194fa10`, `0x303d0e0`, `0x2f2b5c0`, `0x30a7790`, `0x30a78c0` and `0x301a0a0` are unique in
`.text`. The others need longer signatures to be *found* after an update.

**Threads** [S]: the game thread builds the options and posts packets into a FIFO; the renderer
thread runs begin, `renderFrame` and present. If the caller already is the renderer thread, the
wrapper calls directly. The hook on `renderFrame` therefore runs on one thread, with the options
already copied. The thread that calls `IDXGISwapChain::Present` is that same one [S]; Streamline may
present from another when FG is on [G].

**`RenderFrameOptions`** [S]: `+0` output index, `+8` bool *render world*, `+9` bool *render HUD*,
`+0xa/+0xb` flags, **`+0x10` the `m::View`** (about 0x2d0 bytes), `+0x2e0` float.
**`m::View`**, doubles, row vectors: `+0x08` world→view (4x3), `+0x68` view→world (4x3, position at
`+0xb0`), `+0xc8` view→clip (4x4), `+0x148` clip→view (4x4).

**Where the view is consumed** [S]: early in `renderFrame`, `setView` copies it into the main
`rend::View` at `this+0x580`; everything after (culling, shadows, G-buffer, RT, post, SL constants)
takes that object. The graph is rebuilt from nothing on each call. If execution returns 0,
`renderFrame` declares it again and retries, so the hook must not count graph executions as eyes.

**End** [S]: `renderFrame` calls `0x3012070` itself. That blits the final colour (`this+0x438`, or
`+0x440`) to the back buffer, releases targets, clears the camera-cut flag (`0x6172561`) and stores
the main view as previous.

## 3. Does "render twice with a biased view" carry over?

Yes, and with fewer seams than in Control: the view is an argument rather than a slot in a frame
packet, and one function covers the frame. Proposed shape, all on the renderer thread, inside the
`renderFrame` hook:

1. Copy the options; bias `m::View` for the left eye (translate along the view's right axis, shear
   view→clip for convergence, recompute both inverses). World on, HUD off. Call the original.
2. In the end hook, keep the final colour, and skip the blit, store-previous and flag clear.
3. Swap in the right eye's state (section 4); same with the right view.
4. Compose both eyes and the HUD; let one end blit and one present through.

**Not proven:** that a second call in one frame completes. Control's version hung or faulted several
times on work that is consumed once per update (`docs/stereo.md`: occlusion results, AS builds).
Candidates here in section 9.

| approach | image | GPU cost | effort | view |
|---|---|---|---|---|
| **two `renderFrame` calls** | correct per eye, incl. reflections | about 2x the world | medium-high, mostly per-eye state | **recommended** |
| same, camera-cut flag set for each eye | correct but noisy: no history, so poor DLSS and unusable PT denoising | about 2x | low | first milestone only |
| alternate-eye (one eye per update) | eyes at different times: judder and depth errors in motion; histories still need splitting | 1x per update, half the rate per eye | low-medium | fallback |
| depth reprojection of one eye | holes at edges, wrong reflections, glass and particles | about 1x | medium | cheap fallback for path tracing |
| engine multi-view | n/a | n/a | n/a | nothing of the kind found [Str] |

## 4. State to split per eye

| state | where | note |
|---|---|---|
| previous view matrices, valid flag | `rend::View` `+0x3b0`, `+0x430`, `+0x490` | swap around each call [S] |
| camera-cut / history-reset flag | `0x6172561` | same value for both eyes; clear after the second [S] |
| previous object transforms | `RenderObjectManager::updatePreviousLocalToWorld` `0x3000100` | called only by the Cleanup pass: **skip it for the first eye**, or the second gets zero object motion (Control had the same trap) [S] |
| graph textures kept across frames | registered through one function, `0x30a96d0(solver, previousHash, currentHash, …)` | one place to give each eye its own set [S]. Seen: linear depth, last colour, filtered reflections (opaque and transparent), transparent depth, ReSTIR reservoirs 0-2 and visibility buffers, FSR 2/3 histories |
| Streamline viewport (DLSS SR and RR history) | one static handle at `0x5cd49b0`, value 1 at `0x5cd49d0` | use another value for the right eye, with its own options and constants [S]. Constants set at `0x1d9b450`; evaluate at `0x1d9cee0` and in `0x3025770` |
| TAA's last three frames, volumetric lighting | objects of the renderer | section 14; split in stage f only [S] |
| NRD instance | code `0x1d57c20`, `0x1d58330` | needs a second instance; largest single item [S] |
| SSAO | `rend::SSAO` (`renderer+0x108`) `+0x148[2]`, `+0x158[2]`, by the frame number's last bit | swapped per eye [S]; section 13 |
| direct-light denoiser histories | section 14; ray tracing only | [S] |
| meshlet visibility and occlusion from the last frame | `g_bMeshletVisibilityPrevious`, `main_camera_occlusion` | shared use may cull objects in one eye [Str][G] |
| auto exposure | `this+0x180` | takes one step per update by itself: section 14 [S] |
| jitter index, frame number, random seed | `0x617258c`, `0x6172590` | same for both eyes [S][G] |
| simulation in the graph (effect graphs, vector blur) | commands queued once per update | section 14: two steps per update [S] |

Completeness is not established. The list comes from names and the functions read so far.

## 5. HUD

- Declared **inside the same `renderFrame` and graph** (`0x3024530`, body `0x3031ee0`), drawn into the
  colour target at `this+0x438` through the UI object at `this+0x598` (Coherent) [S]. HDR is handled
  in the same pass.
- With world off and HUD on, the engine builds a HUD-only graph, creating and clearing a target if
  there is none [S]. Hence world/world/HUD-only is a supported set of flags, though this order in
  one update is untested.
- World-anchored UI has its own path (`0x2fcd880`), and needs the eye's projection [S][G].
- In Control the Coherent UI painted only once per frame (live). Assume the same here: paint once
  and compose the result into both halves, or duplicate its draws as Threshold does.

## 6. Presentation

- The exe gets its DXGI factory and D3D12 device from `sl.interposer.dll` [I], so Streamline wraps
  the swapchain. Present is one vtable call at `0x1d847d0`; the next index is read from
  `GetCurrentBackBufferIndex` [S]. Reflex/PCL markers surround it.
- A `dxgi.dll` proxy sits **under** Streamline: it sees the native swapchain, and generated frames
  when FG is on. Composition belongs *above* that, in the end hook, where the back buffer is still
  the engine's. The proxy is then just the loader.
- An earlier lab run on rayblaster had 2560x1440, HDR10 `A2B10G10R10`, 2 buffers and 6 after FG came
  on [L]. FG has one viewport and interpolates a whole back buffer; for SBS, start with **FG off**
  and treat it as later work (per-eye tags and a second DLSS-G viewport are unproven).
- SBS at full size needs a doubled output; half SBS fits the existing back buffer and is simpler.

## 7. Injection under Proton

- **`dxgi.dll` with `dxgi=n,b`.** The exe does not import dxgi, but `NRI.dll` and `sl.common.dll` do,
  statically, and the exe imports `NRI.dll` statically [I]. The proxy should therefore load at process
  start, before the game's code [G: import order, to confirm live]. `NRI.dll` needs
  `CreateDXGIFactory`, `CreateDXGIFactory2`, `DXGIGetDebugInterface1` [I].
- Fallbacks imported by the exe itself: `VERSION`, `WINMM`, `XINPUT1_4` [I]. The CRML mod loader uses
  [an `xinput1_4.dll` proxy](https://github.com/Nnamllit1/Control-Resonant-Mod-Loader) [W], so avoid
  that name.
- Resolve functions by signature and check against RTTI; RVAs will move with each game update.

## 8. Existing art

- **Alan Wake 2**, the nearest relative:
  [flat-to-3d PR #531](https://github.com/iannitram/flat-to-3d/pull/531) renders both eyes in one
  frame by calling the renderer's world render twice with shifted parameters, sets camera-cut for
  each eye (dropping temporal history), and handles the HUD separately. Reported at 30 fps, 1280x720
  internal [W]. It supports the method on this engine generation; it also shows what is left to do
  (histories).
- **NoMoreFlat v1.0.6**, a VR mod, runs with CONTROL Resonant:
  [OFXR-Bridge issue 42](https://github.com/djules75/OFXR-Bridge/issues/42) [W]. The thread does not
  state its method. The maintainer suggests an alternate-eye mode for this author's mods, which hints
  at alternate-eye [G]. It reports image doubling on camera rotation with one frame-generation mode.
- CRML publishes engine research, but its site refused the automated fetch; **not read**.
- No same-frame stereo mod for this game was found.

## 9. Risks, first milestone, live checks

**Risks, ranked**

1. **Work that must run once per update runs twice** in `renderFrame`: entity updates start jobs whose
   handles are kept in globals (`0x611bdb8`…`0x611bde0`) [S], plus AS builds and compaction, streaming,
   readback queues, the HUD paint. In Control this class caused hangs and GPU faults.
2. **Per-eye history is incomplete**: ghosting or shimmer that is hard to trace, worst with NRD,
   ReSTIR and Ray Reconstruction.
3. **Cost and memory**: twice a path-traced frame, and a second set of histories. Not measured.
4. Game updates move every RVA. 5. FG and Reflex with two viewports.

**First milestone:** at 1080p or less, DLSS SR or TAA, RT/PT, RR and FG off.

- *1a.* Inert proxy: check signatures, log `renderFrame`/end/present counts, thread, flags and view.
- *1b.* `mode = left|right`: one render, biased view. Proves the view math, cannot hang on a second call.
- *1c.* Two calls with the camera-cut flag set for both, composed as half SBS, HUD off.

Go/no-go is 1c running for ten minutes with a level change. Per-eye histories follow, then the HUD,
then RT, then PT with RR.

**What a live run must establish**

1. The proxy loads through `NRI.dll`, and Steam and Streamline start normally.
2. `renderFrame`, end and present calls per update, their thread and flags: world, menu, pause, video, loading.
3. Handedness, units and depth direction of the view; whether culling follows the biased view.
4. A second call returns, graph execution returns 1, and no job, fence or queue stalls.
5. The final colour's format and state at the end hook.
6. Motion vectors are zero with a still camera, in both eyes.
7. DLSS and RR accept a second viewport; VRAM for it.
8. Whether a second UI paint draws anything.
9. GPU time per pass, under the GPU lock.

## 10. Ray and path tracing

Plain per-eye rendering comes first. Sharing between the eyes is a later optimisation.

**Passes present** [R][Str]: real-time path tracing (`PathTracing::realTimePathTrace`, `0x308e0d0`; SER,
OMM, transparent reflections, refraction), ReSTIR direct lighting (`0x304f2d0`; candidates, temporal
and spatial reuse), ReGIR grid, RT direct lighting, reflections (opaque and transparent layers),
diffuse GI, NRD denoiser (`0x306e2b0`), in-house denoiser, DLSS Ray Reconstruction. Acceleration
structures: TLAS and clustered/skinned BLAS builds with compaction (`0x3042820`).

| class | passes |
|---|---|
| view-independent in principle | BLAS builds, skinning, SDF, baked illumination volumes, perhaps the ReGIR grid |
| shareable with care | TLAS: its build gets the camera position [S] and there is a "Culling view expansion" setting [Str], so contents depend on the view. Threshold shares the left eye's TLAS in Control (`as_once` 16) |
| could be reprojected or reused | diffuse GI; ReSTIR reservoirs, as extra candidates with depth and normal tests |
| per eye | primary visibility, specular and reflections, refraction, transparent layers, light tiles |

**Ray Reconstruction** takes noisy colour, depth, motion, diffuse and specular albedo,
normal/roughness, specular motion vectors and a few guides [S]. All are made in the same
`renderFrame`, so per-eye rendering supplies a consistent set. Each eye needs its own viewport and
history, and all inputs from the same eye. Sharing denoised colour across eyes breaks that.

**Advice from the Pharos session (judgement, not measured here):** measure GPU time per pass first;
share the acceleration structures next, as it costs no quality; build two complete RR histories as
the reference; only then feed the left eye's *current* reservoirs into the right eye's reuse, diffuse
only. That saves time only if fewer initial candidates are traced. Its reason for dropping the idea
in AC (no ReSTIR ran there, and RT was cheap) does not apply to path tracing.

Its traps, checked against this exe:

- *Light or shadow data relative to the camera*: **not established.** RT light cells and the ReGIR
  grid exist; their origin was not found. Check before sharing either.
- *A forgotten previous camera position gives false motion at rest*: `renderFrame` also keeps the
  camera position in globals (`0x6172600`…`0x6172610`) [S], beside `rend::View`. Split or check both.
- *Specular is eye-dependent*, and *the same random seed puts noise at screen depth*: both apply [G].

**Measure first:** AS builds, initial candidates, reuse, path-trace dispatch, denoise/RR, each per eye.
AS build time and initial candidates bound what sharing can save.

## 11. Step 3: both eyes in one update (works in a first short run)

`src/pair.cpp`; procedure and results are in [LAB.md](LAB.md). The table is [S]; that the whole of it works in the game is [L],
for a few minutes in one place.

Inside the `renderFrame` hook, on the renderer thread, when the options ask for the world, the view passes the check, a
world frame has been seen, and ray tracing, path tracing, RR and frame generation are off. Any other update is one call
with the game's own picture (when that still goes into both halves: "Telling the display" below).

| | left call | right call |
|---|---|---|
| options | copy, left camera | copy, right camera |
| cut flag `0x6172561` | the game's; 1 when the pair is new or (stages a to c) always | the same value again (the left call's end cleared it) |
| previous camera `rend::View+0x3b0..0x490`, last jitter `+0x498` | put back from the left eye's last frame, saved after | the right eye's |
| graph's kept textures `0x6119610` | the left eye's list | the right eye's list |
| ambient occlusion histories | the left eye's | the right eye's |
| Streamline viewport `0x5cd49d0` | the game's (1) | 2 |
| what the update made for one render (section 13) | as begin left it | put back |
| previous transforms `0x3000100`, `0x321f900` | skipped | run |
| the particle engine's marks `renderer+0xc8` (which views it has culled for) | cleared by begin | cleared again (`0x309e7d0`) |
| UI | painted and composited | composited |
| end `0x3012070` | clears, draws into the left half | clear skipped, draws into the right half |

**Halves.** While end runs, its one drawing call gets the half's viewport and scissor, set again when the call binds its
target. No copy, no Direct3D objects of our own, SDR and HDR alike. Whether the drawing shaders cope with a viewport that
isn't the whole target is the first thing stage b shows. The rectangles, the full or half choice and the option are in
`src/stereo_common/output.h` for Alan Wake II.

**Guards.** A second call longer than 2 s, or a present longer than 5 s after a pair, ends 3D until `stereo.mode` is set
again. With an upscaler other than DLSS or TAA the histories are reset every frame (their context isn't split).

**Known gaps.** What takes a step twice per update, and what doesn't: section 14. After 3D is
switched off, the left eye's kept textures stay allocated until it is on again. Streamline's second viewport is never freed.
Histories that both eyes still share: section 14.

**Telling the display.** The mod says `mono` to Quiver at launch, `hsbs` in the update of the first pair, and `mono` again in the update
in which 3D goes off or is refused (`quiver_set_stereo_layout`, `settle_packing` in `pair.cpp`). The picture changes in the same
update: a refused one is the game's own, over the whole width. Two exceptions keep the halves, with one picture in both: menus and loading
screens without a world after a pair, and up to 10 updates in a row in which the camera isn't one we know. With `output = sbs` the
back buffer is always in halves, so it says `sbs` from the first update on. The window's Hyprland tag follows the same rule, but needs
the compositor's socket, which Steam's container doesn't share: there Quiver has to set the tag, or the user (README). Checked
against the stand-in only: what the mod asks of the SDK, not that Quiver receives it.

## 12. First live run and what it settled

Details in [LAB.md](LAB.md). [L] = live, 2026-12-29.

- One `renderFrame`, its end inside it, then one present, on one thread, in the world and the pause menu [L].
- The `m::View` layout and the moved camera are accepted: culling, shadows and DLSS show nothing wrong, by eye [L].
- The shift between the eyes is what the formula says, and one world unit is one metre (inferred from object sizes) [L].
- Read from the binary for step 3 [S]:
  - The blit helper `0x3085b20` has **no viewport argument**. End sets the viewport once (`0x3012442`, through
    `0x1d70ce0`, whole output) and then draws by one of three paths: `0x3085b20` (SDR; it binds its target itself, which
    resets viewport and scissor), `0x31e1180` (SDR, when `renderer+0x130` is set) or `0x3085040` (HDR). End clears the back
    buffer every time (`0x30123c6`), so a second end wipes the first eye unless that clear is skipped.
  - Binding a target (`0x1d70540`) sets viewport and scissor to its whole size. `0x1d70c40` sets the scissor.
  - The frame number `0x6172590` is written only at `0x300b7ec`, once per update: both calls get the same jitter and noise.
  - Begin (`0x300b8c0`), once per update, clears "already culled" marks per view (`0x309e7d0` on `renderer+0xc8`: the particle engine's, section 19).
    A second call needs them cleared again.
  - `0x61190f3` = any ray tracing this frame, `0x6119109` = path tracing, both set by begin; `0x5cd49f7` = RR in use;
    `0x5cd4a24` = frame generation on.
  - The graph's kept textures are one list, `0x6119610` {pointer, count, capacity}, matched by name and size at the start of
    the graph and rebuilt at its end. Unmatched textures go back to the pool.
  - A second store of previous transforms, `0x321f900`, runs beside `0x3000100` in the Cleanup pass.
  - The UI (`ui::UIRenderer`) paints its views in `0x353e040` (drains a queue) and composites them in `0x353e3c0`.
  - DLSS options and constants are sent on every render, for the handle at `0x5cd49b0`.

## 13. What one update makes for one render

The first run of step 3 ([LAB.md](LAB.md)) died in the first pair, reading address 0 at `+0x323ded4` [L]. The causes here are
[S]. All fixes were on in the second run, which had no fault [L]; that each one is needed was not tested one by one.

**Cause.** Begin puts its per-frame constant buffer (`renderer+0x490`) in the global `0x6172618` (`0x300f032`, the only
writer), and the tail of `renderFrame` clears it (`0x30170ae`). The second call's lighting passes (`0x32023b0`: deferred
point lights, and five more functions) read null. The buffer itself is still there. It is Control's first trap again.

**Method.** Call graphs of begin (`0x300b8c0`) and `renderFrame` (`0x3012a20`), following direct calls and lambdas through
their vtables: 1319 and 4264 functions. Compared: globals written by begin or outside against those read and cleared in the
render; members emptied in the render and appended to outside it; every wait; every use of the frame number. **Virtual calls
on engine objects aren't followed**, so a consumption behind one can be missing from this list.

| Used up by the first call | What the second one would do | Fix in `pair.cpp` | From stage |
|---|---|---|---|
| constants pointer `0x6172618` | read null: the crash | put back | a |
| frame fences `0x5ed7390`: end first frees every frame whose fence is done (`0x1d57700`), then queues {frame number, fence} (`0x1d575b0`). Both calls share a frame number | end of the second call frees the frame's memory, begin's buffers included, while its own GPU work isn't even submitted | drop the first call's entry; its work is still submitted | a |
| `0x611975b` (from begin; cleared in the scene and HUD pass `0x3032947`) | miss the reset | put back | a |
| `0x611975e` settings changed, used up in `0x3019380`, raises `0x611975d` (reset of DLSS, TAA and exposure histories), cleared by the tail | keep a stale right history after a settings change | raise `0x611975d` again | a |
| SSAO: textures by frame number, last frame's released at the end of its filter (`0x2fa3c30`) | no history for the right eye, the right eye's for the left | each eye its own four pointers | d |
| `GfxGraphEngine` (`renderer+0xe8`): command lists at `+0x28`, `+0x38`, `+0x48`, filled by the update's messages, emptied in `0x31b0eb0` and `0x31b1380` | leave these effects out of the right eye | put the counts back, and each particle command's handle count (`+0x648`), which recording adds to | e |
| the shape engine's queues (`renderer+0xa8`; 14 of 0xe8 bytes): shapes queued by the update, among them the full-screen one that fades to and from black; drawn by `0x2fcd880` in the HUD pass, emptied by end (`0x3012070`) through `0x2fce650` | draw the right eye without the fade: a black left eye beside a visible right one [L] | the first call's end takes back only what its own render queued; the list of what to free (`+0x70`) waits for the second end [L: both eyes alike] | a |

Stage e runs those commands twice. They draw, dispatch, clear, resize or swap textures (vtables `0x52063f0` to `0x5206960`),
so an effect that swaps its textures takes two whole steps per update: right in form, twice as fast. That is why e is the
last stage. Not seen as wrong in stills [L]; speed wasn't looked at. Leaving the steps out for the second eye was tried and failed: section 14. The list at `+0x58` (particles into textures) is left at once per update.

**The reverse trap: work that must be taken once per update.** The game queues a UI frame per update, and `0x353e040` paints
all that are queued. Each takes the next slot of a small ring of upload buffers and waits for the fence of its last use
(`0x1db4700`, `0x1d60150`). Stages a to d used to leave the HUD out of both calls; after 30 s the first paint came round to a
slot used by the same, unsubmitted, command list and waited for ever [L: the hang and its stack; S: the reason]. Now the first
call paints in every pair. The mode and stage are read once per update, so a change can't fall between the calls.

**Looked for and not found:** Control's second trap, results that are popped once per update and waited for. Every job wait in
the tree is on a job made in the same call or checks a generation number; GPU waits are on work already submitted.

**Fine as they are:** the other globals the tail clears (`0x6172600` to `0x6172680`) are set again in each call or not read;
the options and capture handle are read or counted, never moved out; object uploads are mapped and unmapped within a call;
building the graph twice is something the engine does itself (loop at `0x3016f2d`).

**Still different in the picture:** clouds and shadow statistics may step twice (not looked into). In stages a to c both calls
send Streamline constants for the same viewport and frame.

The stand-in program plays all of these, and `test/run` was seen to fail with each fix taken out in turn (the UI one with the old DLL).

## 14. Every history, and whether each eye has its own

All [S]: found by following the names of history, previous-frame and temporal inputs to where their textures live. "Split" is
what `pair.cpp` does, by stage; what the other column says happens without a split is reasoned, not seen.

**With ray tracing off** (what this version allows):

| history | lives in | split | if shared |
|---|---|---|---|
| depth, last colour (source of screen-space reflections) | graph's kept list | d | |
| **filtered reflections**, opaque and transparent; transparent depth | graph's kept list | d | |
| FSR 2 and 3 | graph's kept list (their context isn't) | d, and reset every frame | |
| DLSS | Streamline viewport | d | |
| ambient occlusion with sun shadow and reflection occlusion | `rend::SSAO+0x148`, `+0x158` | d | |
| previous camera, jitter, object transforms | section 11 | d | |
| **volumetric lighting** (the grid of the view volume) | `renderer+0x1b0`: filtered volumes at `+0x00..0x1f`, valid byte `+0x81` | **f** | each eye blends in the other's, placed with its own old camera: fog and light shafts off by the eye distance, and trailing in one eye when moving |
| **volumetric light blur** | `renderer+0x110`: texture `+0x10`, camera `+0x38` | **f** | the camera seems to jump by the eye distance twice an update, so the blur is weakened |
| **TAA**, three frames by frame number | `rend::SSAA` (`renderer+0x168`): from `+0x18`, stride 0x2d8, a view and a texture | **f** | the second eye overwrites the first's picture, so both blend with the second eye's |
| smoothed screen-space reflections ("SSR:Filter SSRC") | global `0x6112088` | no | off by default and nothing found that turns it on |
| exposure | `renderer+0x180` | shared | both eyes start from the last update's value, so it takes one step; the second eye's result is kept |
| meshlets seen last frame | mesh engine | no | shared, and not harmless: only the first eye is tested for what is hidden, with a test that forgets the shift of its projection. Section 19 |

**With ray tracing on** (refused): all shared, except the reservoirs, which are in the graph's list. See raytracing.md.

Threshold needed the same three splits in Control (ambient occlusion, volumetric light and the TAA ring: `docs/stereo.md`, the
`history_mask` option). Here they are **stage f**, which has only met the stand-in program; the default stays e, the last
stage that ran in the game. Null textures are safe there: the engine makes the missing ones at the start of its lighting
(`0x2f20e00`), as in its own first frame, before the filter (`0x2f232d0`) that reads them.

### What takes a step per render

[S], checked against the stand-in program; what ran in the game is marked [L]. World and real time advance once per update, in begin
(`0x300b820`, `0x300b8c0`); particles are simulated by the game on the CPU, also once per update. Inside the part called twice:

| What | Twice per update? | What the mod does |
|---|---|---|
| auto exposure | **no**: `0x323eb90` reads slot N&1 and writes the other, N the update number, so both eyes step from the same old value. An earlier version of these notes had this wrong | nothing |
| videos (`0x2f2cc70` in the world, `0x2f2cd90` in the HUD) | yes, those with manual timing: `0x2f2f120` adds the frame's time at each call. Others follow Bink's clock, but could change picture between the eyes | the second eye skips the call and shows the first one's picture |
| effect graphs (the first list of `GfxGraphEngine`) | yes: dispatches, swaps, and drawing on top of the last frame's picture | nothing: leaving the steps out broke the picture (below) |
| lens flares and their occlusion queries | yes | below |

**Effect steps** (`effects.cpp`, `effects_once`): **off: the rule below, seen in the game, is harmless but holds only 2 of 68 commands (LAB.md, fourth launch).** The first rule judged a command by what it
writes. In the game it left out 32 commands per pair in every scene, and both halves showed the first eye; with it off there is depth [L].

Why, from the code [S]; which of the 32 it was in the game isn't known, since their list wasn't logged:
- A dispatch's command holds every resource it reads or writes: its constructor (`0x31a71c0`) puts each parameter of type 0x0d to 0x14 into the
  list at +0x08 (count +0x88, 32 at most), and the engine declares the command from that list alone (`0x31a4b00`). The old rule never looked at the inputs.
- The picture can be one of them: the engine's textures are entries of type 6 (depth: 7), looked up anew in each render. A
  step that copies one into a lasting texture looked like a simulation. Left out, the second eye goes on with the first one's copy.
  (An earlier version of these notes took `0x31b0bb0` for the place where the picture enters the table. It sets type 1, the two *views*:
  camera and frustum planes, handles at `+0x130` and `+0x134` of the table's object.)
- A draw onto a texture (`0x31a5660`) lists its targets only. What its materials read isn't in the command, so a draw can never be judged harmless.
- Parameter types (`0x31a36a0`): 2 to 0x0a are numbers and vectors, 0x0b a 4x4 matrix (perhaps the view's), 0x0c a texture by bare pointer.

The rule now: commands that share any resource, read or written, form a group. A group is left out only as a whole, and only if each command in it is a
dispatch, a swap or a clearing, everything it touches is lasting and known, and it has no parameter of type 0x0b or 0x0c. So some real simulations
go on running twice per update (`steps_mixed` counts part of them). The stand-in program now carries a picture through such steps: with the old rule
the second eye gets the first one's, with this one its own. **Not run in the game.** Switching the option on writes each command's verdict to the log once.

**Lens flares** (`flares.cpp`). Each flare keeps four samples and empties them unless it was seen at the update before; both eyes share that
number, so the second eye found all of them "new" and dark. It now starts from the first one's state. The samples come from occlusion
queries with four results in flight. **A stale result is possible, as in Control:** the fence a poll waits for is set only by the next update's begin
(`0x1d674f0`), so a poll after a draw in the same update returns what an older query left. Hence one poll and one draw per
update for each query. Where both eyes have the light they take turns drawing it, and both use the result of the eye that saw
more, up to 16 updates old: a light that only one eye sees has its flare in both. The flares are equal in both halves in the game [L].

### The close-up limit

Control's (`src/stereo_common/comfort.h`, `max_crossed`, 3 % of the width in cutscenes, 2.5 times that in play). It works in the game's opening scene [L] (LAB.md, third try of `new`); the
reading back was tested on a real Direct3D 12 device (vkd3d-proton, AMD) with `src/stereo_common/test/rows_test.cpp`.

- **Near depth:** the linear depth the graph keeps for the next frame (name hash `0xca970354dafdca24`, R16 or R32 float, render size). After the
  engine's present, 18 rows are copied without waiting, ten times a second, and at every pair while a new shot has no reading (or, for the markers,
  72 rows at every pair). The nearest 5 % count. It holds
  metres, to within about 10 % [L]; `near_m` in the lab's `stereo` answer shows it.
- **On the renderer's thread and the engine's queue** (`0x5ed76a8`), since 0.4.2. Until then it hung on the swapchain's Present. With frame generation Streamline
  presents on another thread [L: the log of a session with 0.4.1 and dynamic mode: the renderer is thread 668, "no depth reading: no linear depth" came from thread 900,
  0.45 s after generation began], at any time in the next pair, while the engine makes its list of textures anew. So depth could come from an unfinished picture,
  and [S, not seen] a list or a buffer just freed could be read. The queue was the one the swapchain was made with, which Streamline chooses. Stand-in case `thread`.
- **Cutscene signal:** the game's `timeline_cinematics_control` (`0x18c5f20`), run at every update, leaves whether a timeline controls the camera and
  whether it takes the controls away. Either counts as a cutscene. Without word from it for 0.5 s, or on another build, it is play. Whether
  conversations set it isn't known. The renderer's own `g_bCinematicActive` is never written, so it is no use.
- A cut, the engine's or a jump of the camera, assumes 0.8 m until the first reading; after six pairs without one the setting returns.

### Detail for one eye only?

In one cutscene picture a wall beside the camera was smooth in the left half and textured in the right. **Nothing found that decides for one eye
[S]:** textures are shared; levels of detail and textures are chosen in each render from the same per-object lists (`0x2fff1c0`, `0x30044e0`,
`0x2fff370`, `0x313cad0`); the streaming estimates (`0x2f8dc90`, `0x2f8c230`) run in a job of their own. Where an object's level is first
chosen wasn't traced, so a difference for one frame at a change of level isn't excluded. Enlarged, the left half does have the texture [L, by eye],
at a flatter angle and blurred by depth of field: the wall is only about 0.1 to 0.2 m from the camera, where 65 mm give a really different view. Most
likely no fault [G]. The check is in LAB.md.

### Open suspect: the floor highlight

In one still of the second lab run (stage e, taken after turning and walking) a highlight on a shiny floor was clearly larger and
brighter in the left eye. In another still of the same place the floor matched [L, by eye]. Three explanations:

1. A glint: highlights and reflections really differ between two eyes, and the eye that sees more can be either one.
2. A shared history. The reflection histories are split, so what remains is volumetric light over the floor. It depends on
   movement, which fits a still taken just after walking.
3. Something else used once per update.

`session glint` in the lab tells them apart. The first call always draws the left half, whatever `swap_eyes` says, so with the
eyes swapped a glint changes sides and an effect of the order doesn't; at separation 0 both calls get the same camera, and
anything left between the halves is an effect of the order. Stage f is tried at the end.

**A limit of that check:** the camera stands still, and most shared histories only show when it moves. If it says VIEW, the
stills taken in motion (`session walk-look`) are still to be compared by eye.

## 15. Frame generation and HDR

All [S] unless marked. Frame generation has not been run with the mod.

| | in this version | what happens |
|---|---|---|
| the game's frame generation: DLSS (any multiplier, dynamic) and FSR | **refused in 3D** (but see `stereo.frame_gen` below) | half side-by-side: one call, the game's own full picture, no halves, no window tag, one log line. Full side-by-side: the swapchain is twice as wide from launch, so there is no "own picture": **the mod keeps frame generation off** (below), at launch and when it is switched on later, and 3D goes on. One log line |
| Ray Reconstruction, ray tracing, path tracing | **refused in 3D** | one call, the game's own full-width picture, "mono" to Quiver |
| HDR output | **passed through, seen right at 3840x2160 under gamescope** | the pair is drawn into its halves by the game's own HDR drawing (`0x3085040`) |
| Reflex, DLSS Super Resolution, DLAA | passed through | DLSS with one viewport per eye |

**What frame generation the game's way does with our picture.** The game uses one Streamline viewport. In each render it tags depth, motion
vectors, the picture without HUD and the distortion for it, each as a whole (`0x1d9d240`, `0x1d9cad0`), and it sets the options once per
present (`0x1d9d5f0`). A back buffer with two halves doesn't match them, and the second render overwrites the first one's pictures: they are one
set of copies (`0x5cd4a38/40/48/50/58`). FSR's (`0x2fdcdd0` prepare, `0x2fdcb90` configure) takes one set as well.

**One per eye: `stereo.frame_gen = 1`** (`src/fg.cpp`; since 0.4.0 on in the shipped `aberrant.ini` and on the options page, since 0.4.1 live; off when the file doesn't name it; DLSS's only; half side-by-side only; stand-in case `fg`; **run in the game on 2026-12-30 without rays: both eyes at 2x to 6x and in dynamic mode**, LAB.md).
Streamline's DLSS-G takes several viewports that write into one back buffer: NVIDIA's guide 2.12.0 section 5.3, and the shipped `sl.dlss_g.dll` 2.12.130
keeps data per viewport and evaluates all at the present. Its text "supports just one viewport" belongs to creating a second swapchain.
- On from the launch: during the logos the game has no upscaler yet (`0x6117cd4` = 0), so an update is the game's own picture; 3D follows by itself, after about 16 s [L: r25, 2026-12-30, build 9d8393b,
  dynamic; then two eyes at mode 3 in the world for 3 minutes, one half width switch]. Since 0.4.1 the log calls that waiting [stand-in case `fg`]. 3D isn't started earlier: a pair without DLSS has no viewport per eye.
- The pair already gives each render its own viewport, 1 and 2, for DLSS, so the game's constants and tags go to the eye's own.
- `render_once` exchanges the five copies around the second render: each eye has a set. When the game lets go of its set, the other is freed too.
  At another size nothing needs freeing: the game's own copying (`0x1d9e340`, `0x1d9e580`) compares the size with the copy that is there and makes it anew [S].
- After the game's tags, the mod tags the eye's half of the back buffer (type 53, no resource, only the rectangle).
- The game keeps Streamline's functions in two pointers (`0x5ed7938` state, `0x5ed7940` options). The mod puts its own there: viewport 2 gets the same options
  in the same present. An update without a pair but in halves (a menu) switches both off and keeps their memory. With the game's own picture
  viewport 1 has the whole back buffer again, and viewport 2 is off and lets its memory go.
- Streamline does the rest as before: generating, pacing, multi frame, dynamic mode (next paragraph).
- The picture without HUD is as wide as the output, a half is half as wide: Streamline says it ignores one that doesn't match. So the HUD could smear
  in generated pictures [G]; it was sharp and single in those looked at (2026-12-30).
- If Streamline refuses either viewport, both are switched off before that same present, then 3D refuses frame generation as before, and says so.

**With the hallway's own textures per eye** (`stereo.feedback`, `src/feedback.cpp`; its notes come with 0.3.2) [S: read from both sources; not run together in the game]:
- They are read and written by the two renders only. Streamline never gets them: the game tags depth, motion and the picture without HUD (`0x1d9d240`), and the mod's five copies per eye are other textures. A generated
  picture is made from two finished pictures of the same eye, so it shows that eye's hallway.
- They advance once per pair, whatever the factor: `feedback_swap` runs around the second render, `feedback_presented` once after the engine's present. So 4x doesn't make the copies in the hallway follow each other faster or
  move them four times. Fewer pairs a second make them follow more slowly, as in the flat game.
- `feedback_presented` puts its copies on the game's queue after the present has returned. What Streamline needs for that present is tagged as valid until the present, and none of it is touched by the copies.
- What can look wrong is in the picture, not in the mix of the eyes: the surface's motion is the wall's, not that of the copies seen in it. When walking, a generated picture may draw the far copies a little off, in both eyes
  alike [G]. The flat game has the same.
- Memory: the second eye's textures come on top (at most 1 GB, 18 textures in that hallway).

**One factor for both eyes, fixed or dynamic** [S: the shipped `sl.dlss_g.dll` 2.12.130, sha256 abe382a0, its `sl.reflex.dll` and `sl.common.dll`; the mod's
part on the stand-in and, on 2026-12-30, in the game without rays: one count for both, the aim 230 on a display of 240 Hz, 4x at 60 pairs]. RVAs of `sl.dlss_g.dll` unless named:
- At each present `0x45bc0` makes one record from all viewports' options (`0x49350` once per viewport): the highest count, the highest target rate, and
  "on" before "dynamic". Every viewport is then evaluated with the count in that record: `0x3e6f0` hands it to `0x5df60`, which sets NGX's
  `DLSSG.MultiFrameCount` from it. A viewport has no count of its own at that point. So two factors in one picture can't happen, whatever each eye asked for.
- What can happen is one eye without generated pictures: a viewport whose options are off, whose constants are missing or whose NGX part couldn't be made
  is left out. The mod sends both the same options or switches both off; the lab's picture checks look for the rest (a half that stands still).
- Dynamic mode (`0x46460`) chooses the count once per present, in that same record: `n = round(target x frame time - 1)`, kept while the exact value is less
  than 0.8 from the count in use, at most the driver's maximum (5 generated). It may be 0: nothing is generated when the rate is there already.
  The frame time is that between the last two frames' "simulation start" markers (`sl.reflex` `0x3cfc0`, `0x3d8a0`; no smoothing): one marker per update,
  so with two eyes it is the time of a pair. Without markers the count stays as it is, 0 at first.
- The target: the game's number if it sets one (`0x5cd4a20`), else the refresh rate of the monitor the window is on (`sl.common` `0x6b960`, QueryDisplayConfig).
  Both halves go to that one display, so its rate is the right aim for pairs too. A dynamic mode of our own would add nothing.
- Dynamic mode needs a driver with the "required components" (`0x3c4d0`: a number of at least 0x20018; what it counts is not traced); the game asks at start
  and passes dynamic mode on only then (`0x5cd4a1c`).
- The state's "pictures presented" is one number for the back buffer (`0x561d0`), so it can't tell the eyes apart. The mod counts pairs by it: `fg.now`, `fg.factors`,
  `fg.changes` in the lab's `stereo` state.
- The HUD differs between the eyes since 0.3.1 (section 17). Nothing here assumed one HUD for both [S; stand-in case `markers`]: the game tags depth, motion and the
  picture without HUD (types 0, 1 and 2, `0x1d9d240`), no HUD colour or alpha. Each eye tags the one its own render copied, for its own half of the
  back buffer, which has that eye's HUD. A marker's distance between the eyes in a generated picture is Streamline's guess, as in 2D its place is.
- `[debug] fg_target = RATE` replaces the aim in 3D for both eyes alike; `A/B` takes turns, 30 pairs each, so that the factor changes while running.

**Where it is switched, and how the mod keeps it off** [S; the mod's part on the stand-in, `test/run` cases `wide` and `wide-fg`]:
- `0x30174f0` applies the settings: the renderer's `+0x61c` = DLSS frame generation (0 off, 6 dynamic), `+0x620` = FSR's. It zeroes the first
  itself when DLSS isn't the upscaler, then copies it to `0x611a228` (and "is 6" to `0x611975a`).
- `0x3018de0(self, output w, h, back buffer w, h, window mode, DLSS count, FSR)` follows, and also runs in every renderFrame before anything
  reads those values. It gives the swapchain its kind (`0x1d84580`: 0 plain, 1 DLSS, 2 FSR; another kind means a new swapchain).
- In the frame, `0x30329a0` passes `0x611a228` to `0x1d9b450`, which writes Streamline's switch `0x5cd4a24`; present sends it (`0x1d9d5f0`).
- With a wide back buffer the mod hooks `0x3018de0` and zeroes the two arguments, the two fields and the two globals, as the game does
  itself. The swapchain stays plain, the switch stays 0, nothing is tagged. The game's menu may go on showing the setting as on.
- Half side-by-side looks at the two fields and the switch, so FSR's is refused too (the first package only knew DLSS's), and from the
  first frame. After switching DLSS's off, 3D returns one update later.
- Not covered: the engine's own developer override for dynamic frame generation (`0x5ed7a58`, -1 unless set), and what a driver
  or tool adds after present (such as NVIDIA Smooth Motion), which sees two halves as one picture.

**HDR.** End takes the HDR path when the output's flag is on (`0x1d85070`). It binds the back buffer, sets the viewport and draws one full-screen
pass; the pair hooks that call as they do the two SDR ones, and the HUD was drawn earlier, in the same graph. Each half holds the
whole picture [L]. Not known: whether the display's 3D mode takes HDR.

**When end draws nothing.** With SDR, a gamma setting of exactly 1 (`0x5cf9d00`) and the final colour already being the back
buffer, end skips its draw (`0x3012220`). There would be no halves. Not seen; if it happens ten times running, 3D stops
and says so in the log.

## 16. The game's settings, changed live

[S], tried on the stand-in only. The game sends its picture settings to the renderer's thread as a packet (handler `0x3247850`), like begin, render and
present. The handler calls `0x30174f0(renderer, settings, force output mode)`, which copies 0xdc bytes to `renderer+0x5b0`, writes the
switches of the passes, corrects what doesn't go together, and calls `0x3018de0`. `src/live.cpp` calls it right after present, on the same thread.

| `renderer+` | renderer.ini | read from |
|---|---|---|
| `0x5f8` `0x5fc` `0x600` `0x604` | RT reflections, transparent, indirect diffuse, ReSTIR (direct light) | the switches they set; transparent 3 needs Ray Reconstruction |
| `0x608` `0x60c` | direct light denoising, debris | the same |
| `0x610` `0x614` | path tracing, its denoising | with path tracing on, reflections and indirect diffuse are switched off, whatever they say |
| `0x618` `0x61c` `0x620` | upscaler (2 DLSS), DLSS frame generation (N generated per rendered frame, 6 dynamic), FSR's | section 15 |
| `0x634` | Ray Reconstruction (u8); needs path tracing, transparent or direct light | |
| `0x654` `0x65c` `0x664` | output, back buffer and render size | passed on to `0x3018de0` in this order |

## 17. Markers and the reticle at their depth

`src/markers.cpp`, `src/markers_logic.h` (the rules, tested alone in `test/markers_test.cpp`), stand-in case `markers`. [S] from the exe, the UI library and the
game's own page; [M] from one launch, 2026-12-30 (LAB.md, "Results: markers and half width"). What is marked **new** was written after it; in the launches of 02:10 and 02:34 the ring was whole and the slivers were gone [M], the icon was not cured.

**How the game places them.** One function projects a world position for the HUD: `0x181eed0(out {x, y} 0..1, world, view, clamp)`, matrix at view `+0x1c8`. The result
goes to the page as a property, and the page puts the element there with a transform. So the page has no depth, but the game had it a moment before. No list of icons:

| On the page | Rule |
|---|---|
| points of interest and waypoints, interaction prompts, conversation markers, enemy health bars with their level, reach and execution prompts, ability targets, explosive and warning indicators, timed prompts, localized overlays, call to action, camera lock | placed through `0x181eed0`: the depth of that position |
| the reticle (dot and ring) | placed by its own system (`0x1f59c00`), in the middle or a little off it: the depth of what lies there |
| a marker held at the edge of the screen, for a place out of view | not where its place projects to: on the screen |
| player status, pinned enemy bars, quest log, compass, abilities, messages, damage indicators, threat borders, menus, the map | on the screen |

**Which draw is which.** The UI library (cohtml, Renoir) hands commands to `ui::UIRendererBackend`: `0x3530b70(self, command buffers, n, constants, m)`. A vertex (0x20 bytes) names a row in the
vertex shader's constants, its element's transform, and one in the pixel shader's, its look. The mod works out where each transform puts its vertices. An element whose origin or middle lies on a projected position (0.0006 of
the width) belongs to it; smaller things within 0.05 of the width are its parts (number, icon). What stays put while the place moves on isn't a part.

**One picture per eye.** Each call runs twice, the second time into textures of our own (one for every texture the page draws into), with the transforms' x moved by half of the element's disparity and nothing
else changed. When a marked element shares its constants with one that isn't, the commands are cut in two and the constants written again between them. The page's vertices are written into memory of the mod's first,
because the game's upload memory is slow to read; the buffers are discarded with each map (type 3 at `+0x58`), so the whole copy at the unmap is right.
The page is told to paint all of itself (byte `+0x97` of its packet, `cohtml+0x858c`): it redraws only where something changed, and doesn't know what we moved.
**New:** the byte is half of it [S]. The library has a switch for views that are painted anew each time (view `+0x289`): with it, it also adds the whole view to the region of what changed (`cohtml+0x32dc`), which the packet takes
along and which is what gets cleared. With the byte alone, slivers of a label stayed behind it for some pictures while the camera moved, on the side it had been moved to [M]. Now both.

**New: what else belongs to a marker** [S].

- Rectangles that cut (command 10, `{on, x, y, w, h}` in texels). A prompt's ring lies in a tight one and lost as much as it was moved, about 6 texels of 3840 [M]. Each eye gets a rectangle of its own: moved along if all under it moves alike,
  else wide enough for both places.
- Draws with a shader of the page's own (command 7): the transform is in the command (`+0x80`), not in the constants, with the same arithmetic. One a gauge of an ability slot, one the icon of a prompt, by their places in the
  list [inferred]: seven a paint, as counted [M]. They now go with their marker. **That doesn't cure the icon beside a prompt's words**, as first thought: it is five draws of path geometry (command 0x12, 16-byte vertices)
  under a cutting rectangle of their own, which 0.3.1 left where they are, so it stayed on the screen [M, dump of 0.3.1]. Next point.
- Outlines of vector pictures (command 0x12: `{index count, first, base vertex, instances, first instance}`), new in 0.3.2 and right on the stand-in only. Their vertices are 16 bytes, `{f32 x, y, two for the edge}`; the transform's and the
  look's rows come from a second vertex buffer (command 0x13 binds both), 4 bytes with the bits a vertex of the page has at `+0x0c` [S: `PathVS`, `PathPS` in `gameface_ui`]; that it holds one per *instance* follows from the draw's arguments, not
  from the layout itself [inferred]. They go the same way as other draws now, with the same rules for what belongs to a marker. If the outline was made before we could read it, its cutting rectangle, which fits it, stands in for it.
  In the dumps of 0.3.1 these used them: the icon beside a prompt's words (five draws), and two things that stay on the screen, a round gauge at the top right (four) and a small sign at the lower right (one). The dumps show no waypoint, health bar or jump point.
- Other vertices are left where they are. `debug.ui_dump` names each.

**A menu's title in front of the screen: 0.4.1's fault, fixed in 0.4.2, seen right in the game** (LAB.md, r31) [reported by the user and measured in their picture: 23 texels of 1920 between the eyes, 0 with `ui_markers` off].

- Cause: "smaller things within 0.05 of the width are its parts" didn't ask whether the page has a marker there. The game projects places all the time, 16 to 80 of them in the dumps of play, and shows an element for four at most [M]. A title that lies near one of the others was moved:
  the user's second picture and its dump show the place at 0.6394, 0.4650, 2.17 m, behind the menu, no marker on it, and three pieces moved as its parts: the title in two, and one run out of the middle of a line of text [M]. The test for what lies there by chance needs the place to move on the screen, and behind a menu nothing moves.
- It can happen to any element smaller than 0.22 x 0.2 of the picture, on any page during which the game goes on projecting; in one menu's dump it projected nothing [M]. It also happened in play: a marker held at the edge of the screen got the depth of a place 46.8 m away [M, dump of r28]; now it stays on the screen.
- Now a part needs a marker: an element whose origin or middle lies right on the place, in the same picture (whatever the order: a prompt's icon is drawn before its words) or a tenth of a second ago. In the seven dumps in the game, of prompts, a waypoint, a jump point's ring and a bar, every moved element but that one at the edge has its marker in the same picture [M].
- While the player doesn't play (the reticle's system is silent: so in the two menus dumped [M]; it may be so in scenes and conversations too), lying on a place isn't enough: the element must have gone along when the place moved, or been a marker 0.35 s before. So a marker that is new in a scene with a camera at rest stays on the screen
  until the camera moves. A menu isn't recognised as such: no sign of one is certain enough to take the depth from real markers.
- **Health bars of ordinary enemies: broken by that rule, a second one for them** [M, r31: 620 paints with 686 bars, 5 to 45 m]. A bar is one element, with its level and frame. Up to about 20 m its origin is on its place. Farther away the page makes it smaller (width x distance is constant,
  2.15 to 2.29) around a point above the origin, so the origin leaves the place: by 0.0225 x (1 - size) of the height, 0.003 at 26 m, 0.009 at 40 m. One that moves fast misses it by as much, because the page is late. 0.4.1 caught them with "anything within 0.05"; "needs a marker" left 483 of the 686 on the screen.
  The new rule: while the player plays, an element with a bar's shape (0.03 to 0.13 wide, at least twice as wide as high, its origin just below it) is the marker of the nearest place within 0.012 of its origin, unless it stays where it is while the place moves on. Calculated over the recorded pages:
  686 of 686, as with 0.4.1, and width x distance says that it is the right place; the same from the mod's own code (`test/page_replay.cpp`), with nothing of the 518 pieces in menus. Not in the game yet.
- Why not 0.4.1's rule whenever the player plays: a menu with a grid of tiles was drawn while the reticle's system still ran, and 0.4.1 moved 52 of its pieces; in play it also moved pieces of the round map, about 900 in those 620 paints. Neither happens now.
- Left open: while the player doesn't play (scenes, conversations), a bar beyond about 20 m stays on the screen.
- What can still go wrong: while the reticle's system runs, an element right on a place by chance, about 0.0006 of the width; and in play, something flat close to a real marker while neither moves.
The right eye's panels show the right eye's own backdrop, one pair late.

**Depth.** Its own, 1 / distance. When at least 60 % (35 % once hidden) of the scene right around it, as the right eye saw it, is nearer by over 0.5 m and 5 %, it is hidden: `stereo.ui_hidden` says whether it goes in front of that (0.5 % nearer), fades
at its own depth, or both. Surfaces nearer than 2 m (`stereo.ui_nearest`) are taken for the player. A new target gets its depth at once; the same one goes nearer at once, and farther only after 0.12 s, then with a time constant of
0.12 s. A camera cut (2 m, 8 degrees or another zoom in one frame) forgets all. The reticle follows the line from the camera through the scene's depth to the first surface; the sky is far away.
The scene's depth is the close-up limit's (72 rows, every fourth texel), copied on the GPU and read some pairs later without waiting.

**It gives up** (log: `markers go back to the screen: ...`) when the page is drawn with more than one sample or in pieces that begin without a target. With another UI library it never starts.

**Checked** [M]: the projection and the page's transform agree (a waypoint on its object: -24.7 against -23.8 texels of 3840; the reticle on a wall: -25.8 against -25.5). Painting the page twice at 3840x2160: 0.4 ms of 19.6.
A prompt behind the player's own arm goes to the arm's depth and back again when the arm is gone (0.3.2).
**Seen with 0.4.1** [M, r28; LAB.md, "Coverage of 0.4.1"]: health bars of the player's own allies, two at once, at their owners' depth, also in dynamic; a jump point at its ledge; the three `ui_hidden` modes behind the figure, `front` behind a ledge. The game takes some markers away itself behind a wall. **Not seen yet:** an enemy's health bar, a dialog panel. **The outlines hold** [M, r23]: key and icon of a prompt at -10.36 and -10.37 texels. A part could stay on the screen for a moment after the camera stopped (seen once); fixed in 0.4.1: 28 pictures in the game without it.

## 18. The infinite hallway: pictures an effect graph feeds back to itself

The user's report: a room that repeats without end "doesn't read as infinite" in 3D. The fix is on by default since 0.3.2 (`stereo.feedback` = 2), and on the options page.

**In the game** [M, 2026-12-30, that hallway, 3840 wide]: a lamp's copies 1, 2, 3 at -37, -37, -39 with 2, where 0 gave +19.5, -9.6, +4.2 and 1 gave -18, -8.5, -4.2. 0.25 ms of 25 ms; 18 textures, 197 MB, 102 at half width.
The Gap looks right with it. Looked at standing, turning and walking, in stills taken while moving: every copy deeper than the one before it, no doubled edge; not as a film. **Not tested in the game: everything else that 1 and 2 touch**, which is the travel doors, the trails
of a dodge and of double exposure, and the Hiss (below). If one of those looks wrong in 3D, `feedback` 0 tells whether it is this.

**How the game draws it** [S: `boss_gate_generic.gfxgraph` and `boss_gate.binshader`, technique `recursion_pattern_feedback`]. No mirror, portal, second
camera or ray: a surface in the opening shows a picture that the graph copied from the engine's colour at an earlier render (`copySampling` into the
lasting texture `PrevTex`). That picture has the surface in it, and so on. The pixel shader reads it at

    uv' = 2 (uv - 1/2) + 1/2 - (n.x / 2, -n.y) + ripple      n: the surface's normal in the view; ripple: noise over the screen, by time

so each copy is half as large as the last, around a point that only the camera's direction decides: the same for both eyes. The surface fades with the
distance (`g_fFeedbackDistance`) and towards its edge. It writes one colour target and no motion.

**What 3D does to it.** `PrevTex` is one texture. Each eye's render draws from it and then overwrites it, so each eye finds the *other* eye's picture:
every copy changes the sign of the offset and halves it.

**Seen in the user's recording** [L, both eyes separated from the weave; pixels of 3840, negative = behind the screen, infinity about -40]: room and opening
-28 to -39; the lamp -41, its copies +24 and -12; the frame of the first copy +19 and +17. Copy sizes 0.54, 0.51, 0.5, 0.5. Both fit the shader. That this
room uses this graph follows from those numbers and the ripple; the level's data wasn't followed to it.

**What it should be.** With d the offset, A the one of infinitely far things, and each copy half as large:

| | next copy | series from -39 |
|---|---|---|
| now | -d / 2 | +19, -10, +5: in front, behind, in front |
| each eye its own picture | d / 2 | -20, -10, -5: comes back to the screen while it shrinks |
| and the picture read around each eye's own vanishing point | d / 2 + A / 2 | -39.5, -39.8, .. to A |

The last is exact for everything in the copies, not only for the opening: a thing at depth z has the offset A (1 - C/z), C the screen's distance, and its copy
gets A (1 - C/2z): that of a thing at 2z, which is also what its half size says. So each room is twice as deep as the one before, as the
game's own picture has it in 2D; equal rooms would shrink as 1/n, and the game doesn't draw that. The point is moved by moving the kept picture: by A/2 per
eye, right for the right eye (`0.5 m00 e / C` of its width).

**On the stand-in** (`test/run`, case `hallway`, `test/fake_hall.h`: the built mod, a loop like the graph's with its textures on a real Direct3D 12 device, the
integrated GPU, the shader's arithmetic done on numbers). A lamp 100 m away, `separation` 50, `convergence` 2; left eye's x less the right's in pixels of 1920, for the room and four copies,
each eye's own place also checked to 1.1 pixels:

| `feedback` | | the rule above |
|---|---|---|
| 0 | -42.3, +21.2, -10.6, +5.3, -2.6 | the same |
| 1 | -42.3, -21.2, -10.6, -5.3, -2.6 | the same |
| 2 | -42.3, -43.2, -43.6, -43.8, -43.9 | -42.3, -42.8, -43.0, -43.1, -43.2: whole texels, 22 for 21.6 per eye |

The same with the eyes swapped (every sign turns), at half width, with three mip levels, at separation 0 (nothing), after switching live 0, 1, 2, 1, 0, 2, and after the hallway was out of
sight. A trail's texture becomes one per eye and isn't moved; one made from numbers alone stays shared; at 0 and in 2D every texture goes back to the pool. After switching on, one more
update shows the old state in one eye. That the game's graph has these commands and this shader is still [S].

**What stays wrong:** the ripple is the same on both screens, not in space; a copy shows the update before, per level, as in 2D; objects in a copy
have no parallax of their own beyond the offset (things don't uncover anything); whole texels only, so up to half a pixel off per eye; a strip as
wide as A/2 at one edge of the kept picture is unmoved.

**The mod** (`src/feedback.cpp`, `stereo.feedback`, live, 2 by default):
- 1: before a pair it follows the update's commands. A lasting texture (type 3, life 1) counts as the eye's when a dispatch writes it that reads an
  engine texture (type 6, 7) or another such texture, or when something is drawn into it with the picture's view (`+0x38` of the draw against the two handles
  above); exchanges of textures carry it on. It gets a second texture from the engine's pool (`0x2ff9af0`, description by `0x31b57a0`), filled with the first
  one's contents after a present, and the pointers (`+0x58`) are exchanged around the second eye. At most 1 GB.
- 2: also moves the kept picture of draws that have the parameter `g_fFeedbackDistance`, which only this shader has. After the engine's present, on
  its own queue (`0x5ed76a8`, `+0x10`), through a texture in between.

- `failed` with `no texture in between` in the log is harmless [M, run of frame generation, 2026-12-30: 6 over seven changes of `half_width` in a session, first 0.15 s after one]: at a new size the texture in between can't be replaced
  while the graphics card still works on the last copy, so the kept picture isn't moved in that one update (two counts, one an eye). The next one is right. Rising without a change of size would be something else. Keeping the old
  texture until it is free, and making the new one at once, would avoid it: not done.

**What else is affected** [S, by the graphs' nodes; none looked at in the game]: the same fault, cured by 1, should be in the travel doors
(`fast_travel_door_portal`: the same loop, but turned and scaled by the distance, 2.3 - 0.1 d, so 2 leaves it alone), the trails of a dodge and of double
exposure (`PlayerBlurredPrevRT`, `ObjectBlurredPrevRT`), and the Hiss (`rmd_hiss`: feedback on the screen, with the picture's motion). The last is part of the
"screen space" look the user reported; section 20 has the other part. It also ends their taking two steps per update, where all of the state is in textures. Real mirrors
(`glass_mirror_*`) have no such graph: they are the ray-traced or screen-space reflections of sections 10 and 14.

**Denoiser, DLSS:** the copies are a picture, drawn by rasterizing whatever the ray tracing settings, so no ray or denoiser history belongs to them. The surface
gives no motion, so if it is drawn before DLSS, DLSS follows whatever has motion there, as in 2D, with each eye's own history. Before or after: the
kept texture's size in the log tells.

**Cost** [G; measured above]: per texture its size again (4K, 4 bytes a texel, without levels: 32 MB; 8 bytes: 63 MB); mode 2 four full copies per update while the
hallway is on, some tenths of a millisecond at 4K on the user's card. Nothing on the CPU but following a few dozen commands.

## 19. Black specks: the test for what is hidden forgets the projection's shift

The user's report: black specks on the back of the jacket, in the left eye only, gone after a turn of 30 degrees. In the lab [M, LAB.md]: only in the render that comes first; only with the sideways shift of the projection
(none at `convergence` 1000 with the camera moved as before, many more at 2); also in `mode = left`, which renders once; not in 2D; with or without path tracing.

**Not it:** the frustum. Begin's marks at `renderer+0xc8`, suspected at first, are the particle engine's (`0x309e820` reset, `0x309eb00` cull), and every cull gets the eye's own camera [S].

**The cause** [S, read from the shaders `gpupipe_culling_meshlet`, `gpupipe_culling_draw`, `gpupipe_culling`, `particle_engine_culling`, `heightfield_culling`; that it explains the specks: M, by the switch below, 2026-12-30].
The engine tests on the graphics card whether a thing lies behind what is already in the depth picture (`main_camera_occlusion`): it takes the thing's bounding sphere, works out the rectangle it covers, and looks
there. For a perspective camera it uses the projection's two scales only (`[0][0]`, `[1][1]`) and leaves out the shift (`[2][0]`, `[2][1]`), which is 0 in the game's own cameras; the branch for parallel cameras has it. An eye's camera
in 3D has a shift, so the test looks beside the thing, `offset x m00 / convergence` in halves of the width: about 15 texels of 3840 at the defaults. A small patch of the figure next to a nearer part of the same figure is then
taken for hidden, and the black behind it shows. That fits all of the above.

**Why only the first eye** [S]. A set is tested only if its last cull was the last update's (`0x3125980`: its number at `+0x80` or `+0x18`, plus one, against `0x6172590`). The first render's cull writes this update's number
(`0x312ea24`), so the second render of the update finds that and tests nothing: it draws more, and nothing is missing. *Not explained:* the second render leaves "all visible" behind, and the first one of the next update, which
starts from that list, still loses patches.

**The mod** (`src/culling.cpp`, `debug.culling`, live, not on the options page). A shift in the projection is the same as a shear of the view: `x' = x + z [2][0] / [0][0]`, and the projection without a shift gives the same places in the
picture and the same distances. For the time of the engine's cull call (`0x3127750`) the view of a render of ours has its matrices so (`rend::View` `+0x494`, `+0x514`; the byte at `+0x848` = 0 makes the constant block anew from them), and gets
the old ones back after it. Views that a set brings itself (shadow cascades) are left alone.

| `debug.culling` | |
|---|---|
| 1 (default) | the corrected view for meshes, both renders |
| 2 | for particles too (`0x309eb00`, which also sets the constants one by one) |
| 3 | no such test for meshes in our renders (`0x6128e10`, the engine's own setting): what the second eye has anyway, and slower |
| 0 | as the game has it |

**In the game** [M, LAB.md, "0.3.2: one short launch"]: 0 specks in the left eye only; 1, 2 and 3 none in 30 pictures each; 1 and 2 take away nothing that 3 shows, in two places. The specks are gone at 1 in a second room too (r23). 2 is no better than 1 there, so 1 stays the default. On the stand-in (`test/fake_cull.h`, case `culling`) the shader's arithmetic is done on numbers.

**Open:** the terrain has the same fault, but its shader takes a matrix the processor makes (`0x31914e0`), so it isn't corrected. Pieces of ground missing beside a near object, in the first eye, would be this. A later fix.

## 20. The Hiss' flames: a fluid on the screen, dissolved by a pattern at screen depth

Seen [L, 2026-12-30, the red box in the Gap, still camera]: the solid parts are alike in both eyes, the flames over the lit panels aren't. The user's
"screen space or something, not at the expected depth" was said of a build without `feedback`, so both faults below were there.

**How the game draws them** [S: the shaders of `gfxgraphs_hiss.binshader`, disassembled, and `rmd_hiss.gfxgraph`]. Things with the Hiss on them are drawn into
a small picture with the colours of the engine's picture (the seed). A two-dimensional fluid (velocity, vorticity, pressure) carries that picture
on from frame to frame, moved along with the camera by the previous camera's matrix; a second small texture carries a depth along with it. The result is laid
over the picture by that depth. Sizes at 4K with DLSS Performance: colour 1280x720, velocity, pressure and depth 640x360.

**The possible causes, one by one**

| | | |
|---|---|---|
| random numbers, noise, frame number, time | the same for both eyes: the shaders have no seed; time and step are numbers in the graph's commands, which run twice unchanged; the frame number is one per update (section 11) and only spreads the last step by a texel | [S] |
| state shared by the eyes | with `feedback` 0: each eye goes on from the other's flames, the box's offset beside its own, two steps an update. With 1 and 2 every kept texture of this graph is one per eye: the sizes in the log are the graph's | [S], sizes [M] |
| previous camera of the wrong eye | no: the matrix comes from the view, whose previous camera is each eye's own (section 11, clean in a slow turn) | [S] |
| **a lookup at the wrong eye's place** | **yes: the pattern below** | [S] |
| ray reconstruction's noise | can't be the main thing: whole tongues differ, and the lit panels under them don't. As a small difference that the fluid lets grow: not excluded | [L], guess |

**The pattern.** The step that lets the flames fade (`hiss_simulation`) reads `g_tHissMask` at the pixel's place on the screen plus time, and lets them fade up to
0.3 a unit of time where the pattern is bright, not at all where it is dark; the same number also sets how much they spread and take the scene's colour. The texture is
`hiss_pattern_01` (512x512; of 38,725 textures the only one whose id is in the graph), stretched once over the screen: hard stripes, about 2 % of the width each. Both eyes read
it at the same place, so it lies at the depth of the screen while the box is behind it. How much of it still agrees [computed from the texture]:

| offset, of 3840 | -8 | -16 | -26 (the box) | -40 (far away) | -80 |
|---|---|---|---|---|---|
| correlation | 0.89 | 0.67 | 0.39 | 0.02 | -0.34 |

So the farther the flames, the less the eyes agree on where they break up, which fits "especially visible in the distance shot". The seeds use the same texture, but by the direction of
the surface's place from the world's origin (`setView` writes the camera's true position into `g_mViewToWorld`): the same for both eyes, right as it is.

**Is their depth right?** From the shaders, with `feedback` 1 or 2: yes for where they start (each eye's own picture of the thing) and for what hides them (each eye's own carried
depth); from there they move by each eye's own flow, on the screen, so a tongue has no depth of its own, and the two eyes' tongues drift apart. The pattern that cuts them is at the screen: wrong. With 0: wrong altogether. In the pictures the
flicker's own offset can't be measured: likeness at the box's place and at the screen's is the same within what six pictures give (`lab/flames.py`).

**What isn't explained.** (1) How much of the difference the pattern makes: two fluids with slightly different input may part by themselves. (2) The flicker was stronger in the right half in all six
still pictures (1.1 to 3.7 times); nothing above prefers an eye. (3) Whether `feedback` 2 and 0 differ here: likeness 0.58, -0.04, 0.04 against 0.55, 0.58, 0.01, which decides nothing.

**`debug.hiss_mask = N`** (off; needs `feedback` 1 or 2; live) puts the pattern N metres away. The texture is read back once, and the simulation's draw, not the seeds', gets a copy per eye, moved by
the offset of what is N metres away. It takes effect some updates after switching on. A parameter of type 0x0c is a pointer to a pointer to the engine's
texture, of which only `+0x188`, the d3d one, is read (`0x31a37aa`); all commands of a graph apply theirs through `0x31a3140`. On the stand-in, with a real BC4 texture: within 0.3 of 1/1024 of the width of the right
place at all distances, across the edge, with the eyes swapped; the seeds' texture, and both at 0, untouched. **Not run in the game.** One distance for the whole screen: right for the flames that are there, less wrong than the screen for most others. For each pixel its own
would need another shader. Even right, it can only make the two fluids' input alike, not the fluids.

**In the game** [M, r29, the red box, 15 pictures a row, box about 22 m away; `lab/flames.py`]. Likeness of the moving part at the box's place, at the screen's, and how much stronger the right half flickers:

| | box | screen | right / left |
|---|---|---|---|
| as it is (`feedback` 2), twice | 0.45, 0.42 | 0.51, 0.41 | 1.33, 1.58 |
| pattern moved to 22 m, twice | 0.48, 0.32 | 0.38, 0.22 | 1.57, 1.91 |
| `feedback` 0: one fluid, two steps | 0.66 | **0.86** | 0.93 |
| both eyes at one place, `feedback` 0 | **0.96** | | 1.03 |
| both eyes at one place, `feedback` 2 | **0.50** | | 1.19 |
| eyes swapped | 0.55 | | 1.10 |

- **The pattern isn't it.** `debug.hiss_mask` gains nothing and stays off.
- **The two copies part by themselves**: with the same input for both eyes they are no more alike than in 3D. So it isn't the parallax, and it is ours: `feedback` 1 and 2 give each eye a fluid of its own. Whether that is only the fluid's own instability on slightly different noise or an input that advances per view isn't
  decided. The right half stays the stronger one when the eyes are swapped, so it goes with the second render.
- Leaving these textures shared, a small change, brings the first fault back: alike, but at the screen's depth.

**One fluid for both eyes: `stereo.hiss_once = 1`** [built 2027-01-02, **not run in the game**; 0, a fluid for each eye, is the default until it has been seen there; live; needs `feedback` 1 or 2]. Unlike the first plan, nothing is written back after
the pair: the second eye gets the first one's finished flames just before they are laid over its picture.

1. *Which commands.* The game's only shader with a parameter `g_fHissNearClipStart` lays the fluid over the picture [S]. Of the graph's own textures it reads two: the flames' picture (1280x720 at 4K with DLSS Performance, 16-bit float) and the depth that is carried along
   (640x360, a 32-bit number, larger is nearer, none up to 429568). From those two back through the update's commands: whatever only makes them, or what they are made from, is a step. A command that writes something of the engine's, something we can't name, or something that anything
   else reads stays. So nothing is found by size or by a name list.
2. *The second eye leaves the steps out*: one simulation a pair, as often as without the mod. This only saves time. If a command is kept that could have gone, the picture is the same.
3. *The move* comes when it is the turn of the second eye's compose, on the engine's own command list, which gets its state back by the engine's function for that (the engine calls it after DLSS [S]). Something at the carried depth's distance z goes from the first eye's place to the second's: by
   the separation times (1 - convergence / z), for each texel of depth. Nearest wins. The result is copied into the second eye's own two textures.
4. *Then the game's compose runs unchanged*, and compares the moved depth with the second eye's own picture: things in front hide the flames there as they should.

| | | |
|---|---|---|
| a place without a depth | the game shows nothing there in either eye, and no more does the second eye after the move | [S] |
| where the second eye sees behind something | if the first eye had the two sides next to each other, the farther one goes on behind the nearer with its last colour; else empty | |
| the edge of the picture | what only the second eye sees has no flames: a strip at one side, 1 to 2 % of the width at the usual separation | computed |
| a tongue of flame | lies at the depth that the fluid carries for it, in both eyes: flat on the thing it comes from, as the game means it | [S] |
| `feedback`, pictures within pictures | the second eye's copies of all other textures go on as before. Switched off again, or with no flames for a moment, its fluid starts from the first one's, not from what it was long ago | stand-in |
| cuts, loads, a new graph | nothing of ours is kept between pairs: no history, only the textures' sizes | stand-in |
| half width | the shift is in widths, so the same | stand-in |
| generated frames | made from the finished pictures: nothing to do | |
| cost | four small compute steps and two copies at 640x360 and 1280x720, for the whole simulation saved. Not measured | |

If compose never has its turn in three pairs, or a texture is of another kind, it goes back to a fluid for each eye and the log says why; the state has `pair.flames`.

Not known: how much smearing at edges the coarse depth gives; whether the game has commands that need the steps' textures (`needed` in the state); what the user thinks of it. Whether the depth of the flames is then right to the eye, too: the same flat tongue in both eyes is steadier, not deeper.

## Not established

Whether 3D holds in cutscenes, combat, other levels and long play; any cost figure; the complete per-eye state; the camera-relative
question; packet ids for begin and present (inferred from order); NoMoreFlat's method.
