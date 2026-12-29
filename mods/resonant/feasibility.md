# CONTROL Resonant: same-frame stereo 3D feasibility (mod name: Aberrant)

Milestone steps 1a and 1b (section 9) are built: `src/`, first live run in `LAB.md`. Step 1c is designed in section 11.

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
| TAA previous frame | `SSAA::m_pPreviousFrame` (`this+0x168`) | [Str][S] |
| NRD instance | code `0x1d57c20`, `0x1d58330` | needs a second instance; largest single item [S] |
| direct-light denoiser histories, SSAO, volumetric lighting | pointer members (names in strings) | [Str] |
| meshlet visibility and occlusion from the last frame | `g_bMeshletVisibilityPrevious`, `main_camera_occlusion` | shared use may cull objects in one eye [Str][G] |
| auto exposure | `this+0x180` | should be *shared*: take the left eye's [S][G] |
| jitter index, frame number, random seed | `0x617258c`, `0x6172590` | same for both eyes [S][G] |
| simulation in the graph (particles, vector blur) | uses dt at `0x617259c` | runs twice; dt = 0 for the second eye is a candidate [S][G] |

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

## 11. Step 3: both eyes in one update (design, not built)

Steps 1 and 2 are built (`src/engine.cpp`, `LAB.md`), not yet run in the game. This is the plan for 1c;
every line of it depends on what those two show.

**Where.** Inside the existing `renderFrame` hook, on the renderer thread, only when the options ask for the
world and the view passes the check. Menus, video and loading (no world) stay one call, shown in both halves.

**One update, `mode = sbs`:**

| | left call | right call |
|---|---|---|
| options | copy, left view, HUD flag **off** | copy, right view, HUD flag as the game set it |
| cut flag `0x6172561` | save its value; set 1 | set 1 again (the left call's end cleared it) |
| `updatePreviousLocalToWorld` `0x3000100` | skipped | runs |
| end `0x3012070` | runs, so that targets are released, but its image goes to the left half | runs, right half |
| main `rend::View` previous state `+0x3b0..+0x490` | saved before, put back after | runs normally |

With the cut flag set for both, histories are reset rather than split: noisy, but it separates "does a second
call survive" from "are the histories right". The per-eye state of section 4 follows, one item at a time.

**Getting each eye out.** Preferred: let the engine's own end-of-render blit draw into one half of the back
buffer. That is half side-by-side without a copy, in SDR and HDR alike, and needs no engine texture type. The
candidate is the blit helper `0x3085b20`, called from end at `0x3012613` [S]; another path (`copyWithColorSpaceConversion`)
is taken under conditions not established. Its viewport argument was **not** established, nor whether end
clears the back buffer between the two. Fallback: copy `this+0x438` to a texture per eye and compose with
plain Direct3D 12, as a shared helper in `src/stereo_common` (Alan Wake II needs one too).

**HUD.** First on the right call only (so it shows in one eye): that tests the paint. Then duplicated.

**Guards.** `sbs` only runs after a mono world frame was seen; if the second call takes more than 2 s, or Present
stops for 5 s (the core's stall report), log it and stay mono for the rest of the run. RT, PT, RR and FG must
be off: refuse the mode otherwise until each has been tested.

**Settled by the first live run:** render and end are strictly nested on one thread (the order string); the view is
accepted; moving the camera alone upsets nothing (culling at the screen edges, shadows, exposure, TAA/DLSS).
**Only step 3 itself can show** whether once-per-update work survives a second call.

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
  - Begin (`0x300b8c0`), once per update, clears "already culled" marks per view (`0x309e7d0` on `renderer+0xc8`).
    A second call needs them cleared again.
  - `0x61190f3` = any ray tracing this frame, `0x6119109` = path tracing, both set by begin; `0x5cd49f7` = RR in use;
    `0x5cd4a24` = frame generation on.
  - The graph's kept textures are one list, `0x6119610` {pointer, count, capacity}, matched by name and size at the start of
    the graph and rebuilt at its end. Unmatched textures go back to the pool.
  - A second store of previous transforms, `0x321f900`, runs beside `0x3000100` in the Cleanup pass.
  - The UI (`ui::UIRenderer`) paints its views in `0x353e040` (drains a queue) and composites them in `0x353e3c0`.
  - DLSS options and constants are sent on every render, for the handle at `0x5cd49b0`.

## Not established

Whether a second call survives; any cost figure; the complete per-eye state; the camera-relative
question; packet ids for begin and present (inferred from order); NoMoreFlat's method.
