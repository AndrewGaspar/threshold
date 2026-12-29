# Alan Wake II: feasibility of same-frame stereo 3D (Overlap)

Date: 2026-12-28. **Static work only: the game was never launched for this note.** Every claim carries how it was established:
**[rtti]** class or lambda name in the exe, **[string]**, **[import]**, **[static]** read in disassembly or decompilation, **[web]**,
**[repo]** another note of ours, **[inference]** follows from the above but nobody saw it happen, **[judgement]** an estimate.
Addresses are RVAs in `AlanWake2.exe` (image base 0x140000000) for the build below.

## Verdict

**Feasible, by the method Threshold uses in Control: render the world twice in one frame, with the camera moved.**
Confidence: high that the call structure allows it (one function takes the camera, builds the whole render graph and runs it on
the calling thread; clock, history roll-over, HUD and Present are outside it). Medium that a second render survives with ray tracing
off. Low to medium with path tracing, because of acceleration-structure builds and the amount of per-eye history. The engine offers
no multi-view path to use instead. None of this has run.

Expect about half the mono frame rate, as in Control. That suits an RTX 5090; on the 8 GB laptop GPU, only low settings without ray
tracing are plausible [judgement].

## 1. The build

| | |
|---|---|
| Version | Epic 1.2.11; PE timestamp 2026-10-11 17:14:18; 61,416,960 bytes |
| Engine | Northlight, newer than Control's; codename string "bigfish" [string]. One big exe, not per-module DLLs |
| API | Direct3D 12 only, Agility SDK 1.619.1, mesh shaders, DXR; UI is cohtml 1.40.3.4 |
| Upscaling / RT | Streamline 2.7.0; DLSS, Ray Reconstruction (RR) and DLSS-G 310.1; NRD 4.3.6 through NRI 1.99; FidelityFX upscaler and frame generation |
| Packing | None. Entropy .text 6.45, .rdata 6.54, .data 4.86; normal sections and imports |

Control's exports are gone, but **its names survive as RTTI**: 5,826 type descriptors, 559 of them in `rend`. Lambda types carry the full
enclosing method name (`rend::RendererInterface::renderWorldInternal`, `rend::OrderSolver`, `m::View`), and most render passes
are such lambdas, so passes can be found by name again after a game update [rtti].

| File | sha256 |
|---|---|
| AlanWake2.exe | `09135f128c07cfa4598b22dd4754a98b2c1f4ff816bfcb1e336ecfb4462b4163` |
| cohtml.WindowsDesktop.dll | `59bd47da8804cf66f63bf96d791bce0d7abd4e15f7b0c8d1525c871576b10986` |
| NRD.dll | `9f387f0389cfa26ecdff216b6341d67a05f29a9cc2ed3a7c4177f91c30b0034a` |
| NRI.dll | `ef52a8bf47a85df29850bb91ebbb22ddf06fa0d03ff579a1f7f98b9d07e80d60` |
| sl.interposer.dll | `5032e5f5e76260815ac309d58d9bd4bf6da5d55873c216c7141c3f192ed38105` |

## 2. One frame

All [static] unless marked; confidence high for the chain.

```
main loop 0x1834400 -> 0x1e52510 -> 0x2274a40 copies parameters + m::View into a 0x5f8-byte packet
  -> 0x12f0e80 queues it (runs it inline if already on the render thread)
RendererThread: 0x22747b0 -> 0x223b870 rt_renderFrame(RI*, params, View, captures)
    0x223bbe0  GPU capture only (called "begin" in earlier notes)
    0x2267230  renderFrame(RI*, m::View*, light, capture)   if params+8     <- the call to make twice
        0x225ab60 renderWorldInternal -> 0x22cf3d0 solve graph -> 0x22cce20 run passes in order, inline
    0x223aa00  HUD                                          if params+9
    0x2239730  end: blit to the back buffer, roll the previous camera, clear the camera cut
RendererThread, separate packet: 0x22388c0 present -> 0x204b4e0 (swapchain Present at 0x204b707)
```

| RVA | What | First bytes |
|---|---|---|
| 0x2267230 | world render, Control's slot 15 | `48 8b c4 4c 89 48 20 4c 89 40 18 55 53 56 57 41 54 41 55 41 56 41 57 48` |
| 0x223b870 | render-thread frame | `48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 57 41 56 41 57 48 83 ec 30` |
| 0x225ab60 | renderWorldInternal | `4c 89 4c 24 20 4c 89 44 24 18 48 89 54 24 10 55 53 56 57 41 54 41 55 41` |
| 0x22cf3d0 | graph solve and execute | `4c 8b dc 49 89 4b 08 48 81 ec 38 01 00 00 48 8b 0d` (then rip-relative) |
| 0x223aa00 | HUD | `48 8b c4 48 89 58 08 55 56 57 41 54 41 55 41 56 41 57 48 8d a8 58 fa ff` |
| 0x2239730 | end of frame | `48 8b c4 48 89 48 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 f8 fb` |
| 0x21befc0 | store previous camera | `40 53 48 83 ec 20 48 8b d9 e8` (then a call target) |
| 0x204b4e0 | swapchain present | `4c 8b dc 49 89 5b 10 49 89 6b 18 56 57 41 54 41 56 41 57 48 83 ec 50 4c` |
| 0x2060130 | Streamline constants and options | `c5 fa 11 54 24 18 c5 fa 11 4c 24 10 55 56 41 54 41 55 41 56 48 8d ac 24` |
| 0x205f5b0 | DLSS / RR evaluate | `48 89 5c 24 08 48 89 74 24 10 48 89 7c 24 18 55 48 8d ac 24 70 f9 ff ff` |
| 0x12bb1d0 / 0x12bb580 | `m::View` setViewToClip / setViewToWorld | `40 53 48 83 ec 20 c5 fc 10 02 c5 fc 11 81 d0` / `48 8b c4 48 89 58 08 55 48 8d 68 a1 48 81 ec c0` |

**Camera.** `m::View` has Control's layout, row-vector doubles: +0x10 worldToView, +0x70 viewToWorld (right, up, forward, position at +0xb8),
+0xd0 viewToClip. 0x2267230 copies the projection and the pose from its argument into the renderer's own `rend::View` (`RI+0x598`). So a copy of
the argument with a moved position and a sheared projection is the whole camera change, as in Control. Whether an off-centre projection upsets a
pass is a live question (it did not need engine changes in Control).

**What stays constant across two calls:** the temporal frame counter 0x39271d4 and its 64-bit twin 0x3b6f3c0 (written by a separate packet, 0x226b6e0),
hence the same jitter in both eyes; the Streamline frame token 0x377f268; the previous camera (rolled only by the end call); the camera cut flag
0x38a4962, set by a render when it detects one, cleared by the end call.

**Culling: no CPU problem as in Control.** The CPU only picks sets of clusters; the GPU culls clusters, then meshlets, first against last frame's visible list and then
against a fresh depth pyramid ([web], [Remedy's REAC 2024 slides](https://enginearchitecture.org/downloads/REAC_2024_Remedy.pdf); the shaders and the two-step order are in the exe: 0x2255630
calls 0x22f0a70, 0x22f07b0, 0x22f0280 [static]). The pyramid is rebuilt in each world render. The last-visible lists are pointers at `RI+0x288..0x2a8`; if the eyes share them, the first eye's
list is only a worse guess for the second, which the second step repairs [inference]. The CPU query pool that hung Control's double render was not found here.
Where the lists roll from current to previous was **not found**. A light or a cluster set chosen on the CPU from the unmoved camera could
be missing at the outer edge of an eye.

## 3. Which method

| Method | Picture | Cost against mono | Effort | |
|---|---|---|---|---|
| **World twice, same frame** | Correct, moving scenes and reflections included | ~2x GPU | Medium to high: per-eye history | **Recommended** |
| Alternate-eye | Eyes at different times; histories mixed unless split anyway | ~1x per frame, half rate per eye | Low to medium | Exists already (section 8) |
| Reprojection from depth | Holes at edges; glass, reflections, fog, hair wrong | ~1.1x | Medium | Fallback for the 8 GB laptop |
| Engine multi-view | - | - | - | No view-instancing, split-screen or stereo path in names or strings |

Costs in this table are [judgement], except that Control's double render measured 0.50x the mono rate [repo, `docs/stereo.md`].

## 4. State to split per eye

| State | Where | Plan |
|---|---|---|
| Previous camera | `RI+0x598`: +0x3c0, +0x440, valid flag +0x4a0 | Save and restore per eye. Store runs once per frame, so call it per eye |
| Persisted graph textures: previous linear depth, last colour, visibility buffer, filtered reflections; probably previous G-buffer depth, transparent depth and reservoirs | `OrderSolver` list: pointer 0x3ae3a70, count 0x3ae3a78, entries of 0x70 bytes, keyed by FNV-1a 64 of the name | One list per eye, swapped as a unit (Control's `eyestate.cpp` does this) |
| DLSS / RR history | Streamline viewport **id at 0x377f250** (handle struct 0x377f230) | Second id during the right eye's render |
| NRD history | Instance made at 0x2028dc0 (from 0x2268550), run at 0x2028320, camera at 0x2028b70 | A second instance; off in the first milestone |
| Histories held by pointer in pass objects: TAA (0x21f3060), SSAO (0x21f1ca0), volumetric light (0x21b5a10, 0x21b8f10, 0x21bac90), light denoisers (0x233a030, 0x236c500, 0x2387b80, 0x2388e80, 0x238b2f0, 0x22a7520), deferred shadows (0x2251c40), vector blur (0x21cb1a0) | Allocation sites given. **Most owners' addresses not established** | Swap per object, on the evidence of a visible fault |
| Auto-exposure | 0x23a06b0 | One value for both eyes |

Many of these alternate between two slots by the parity of 0x39271d4, which 97 functions read [static]. Both eyes see the same parity, so without a split
the right eye overwrites the left's slot, and next frame both read the right's [inference].

`slSetConstants` has exactly one call site (0x2060130) and `slEvaluateFeature` one (0x205f5b0, plus an inlined path in 0x22642b0 that reaches it), so the viewport change has few
places to go wrong [static, whole-image scan]. That Streamline accepts two viewports on one frame token here is [inference].

## 5. HUD

0x223aa00 makes the created colour target (`RI+0x448`, output size from 0x3ae46b8/bc) and a depth target, then hands both to the UI renderer
at `RI+0x5a8` (slot 0 sets the target, slot 3 draws) [static]. It runs once, after the world, in SDR and HDR.
First version: run it once into its own target and composite that into both halves at screen depth, or call it once per half. Control's better way, duplicating each draw
into a double-width target with an offset, can follow. Cohtml's extra per-view surfaces (0x24c0160: UI drawn inside the world) belong to the world and need nothing.
Whether two HUD calls in one frame advance animations twice is a live question.

## 6. Presentation and Streamline

- The exe imports the DXGI factory and D3D12 device calls from **sl.interposer.dll**, not from dxgi or d3d12 [import]. The swapchain the game holds is therefore Streamline's.
  A `dxgi.dll` proxy sits **below** it and sees the real, generated frames; hooks in the exe sit **above** it.
- The two halves should be put together above Streamline, before 0x22388c0. The game's own backbuffer index comes from the swapchain each present.
- Side-by-side at full width needs a swapchain twice as wide as the window. The special Proton build below has opt-in support for that (`WINE_VULKAN_ALLOW_LARGER_SWAPCHAIN=1` with `PROTON_ENABLE_WAYLAND=1`)
  [repo, proton-ge `LARGER_SWAPCHAIN.md`]. Half side-by-side needs nothing.
- **Frame generation off at first.** The game copies one depth and one motion image per frame for it (0x377f2e8/f0, in 0x22642b0) and sets its options for one viewport at present (0x2062590): with two world renders it would get
  the right eye's data with a side-by-side picture. Later: Threshold's own frame generation path, once per eye.

## 7. Getting in under Proton

`dxgi.dll` next to the exe with `dxgi=n,b`, as in Control. The exe statically imports NRI.dll, which statically imports dxgi.dll, so the proxy loads before the entry point [import; the load itself inferred].
Alternatives the exe imports directly: `winmm.dll`, `version.dll`. Not established: whether sl.interposer opens dxgi by bare name or by system path. It decides only
whether factory calls pass through our proxy; the in-exe hooks don't need them.

**Lab runs need the special Proton.** GE-Proton11-12 makes shader execution reordering available through its vkd3d-proton (SM 6.9). The game then takes that path and the NVIDIA GPU hangs 10 to 30 s into play:
Xid 109 with path tracing, Xid 13 or 109 with ray-traced transparency. `GE-Proton11-12-hypxr-aw2` carries the fix [repo, proton-ge `AW2_PATH_TRACING_XID109.md`].
With another build, that hang would look exactly like the fault we fear most from a double render. `aw2-ge1119` on rayblaster held only an install and no run logs when checked.

## 8. What exists

- **NoMoreFlat** ([VRto3D wiki](https://oneup03.github.io/VRto3D/wiki/NoMoreFlat)) [web]: alternate-eye. Its page reports odd 3D when the camera turns, lights that "flicker crazily" with ray tracing, and many flat scenes; it asks for frame
  generation, motion blur, film grain and lens distortion off. The flicker fits one lighting history fed by alternating eyes [inference], which argues for same-frame rendering with split histories.
- No Luke Ross or geo-11 version, and no free-camera tool, turned up in a short search. That is not proof there is none.
- The game has its own photo mode ([Epic](https://store.epicgames.com/news/how-to-take-spectacular-screenshots-with-alan-wake-2-s-photo-mode) [web]; `bf_photo_mode_enabled` [string]): a frozen scene for comparing eyes.

## 9. Ray tracing across the eyes (later; not part of the first version)

**Start with every ray traced per eye.** That is also the quality reference for anything below. "Pharos" is the sibling project's session; its advice is judgement unless marked measured.

| Group | Passes the exe names | Sharing |
|---|---|---|
| Doesn't depend on the eye | Skinned, cluster and opacity-micromap builds; top-level build (0x227b6d0, `RaytracingTopLevelBuilder`); ReGIR light grid (0x2292ef0); light cells (0x22a1d40); ambient probe (0x23ba260); illumination volumes; SDF | Do once. Small risk to the picture, real risk to stability (below) |
| Nearly the same | Diffuse GI (0x22a9860); ReSTIR DI (0x228f630) and ReSTIR GI reservoirs | Reuse as an extra input, with depth and normal tests |
| Depends on the eye | Primary hits, reflections (0x2299670), refraction, transparency, RR's guide images | Per eye |

- **Ray Reconstruction limits what can be shared.** It gets one noisy colour image with diffuse and specular together, plus depth, motion, `ptnormalroughness`, `ptdiffusealbedo`, `ptspecularalbedo`, `ptspecularhitdistance`,
  `ptlineardepth` and `sss_guide` (0x22642b0 [static]). All come out of the same graph run, so a plain double render feeds each eye a consistent set. Both eyes need their own RR history;
  one eye's denoised colour must not go to the other.
- **Pharos's trap, lights stored relative to the unmoved camera: not seen, partly checked.** The view position (0x39271f8..0x3927200) has one writer, 0x2267230, on every world render. Of its five readers, 0x21f73b0 and 0x22b8150
  are called from the light pass 0x2258680 inside the graph; for 0x2220200, 0x21f5880 and 0x22b5eb0 the calling moment is not established. So per-render light data should follow each eye [inference]. Buffers filled before the packet arrives were not traced.
- **Pharos's other traps apply as written.** The camera "previous" to a left-to-right reuse step is the left eye's current one. An extra reservoir source needs correct weights, or one eye gets brighter. Strips only one eye sees need their own samples.
  Motion vectors must be zero at rest: one stale previous camera position put false motion on 43 % of a still picture in its game (measured there).
- **Same frame counter, probably same noise.** Equal random numbers in both eyes put the noise at screen depth; different ones shimmer. Compare both.
- **Pharos's reason to skip this doesn't carry over.** In Resynced all ray tracing cost 0.5 to 0.9 ms a frame (measured) and no ReSTIR pass ran. This exe ships ReSTIR DI and GI and full path tracing,
  where rays should dominate the frame [inference]. But reservoir reuse alone **saves nothing**: time drops only once the right eye traces fewer initial rays, which means changing a shader or its dispatch.
- **References.** [Olegård, KTH 2024](https://www.diva-portal.org/smash/record.jsf?pid=diva2:1886983): 30.1, 29.7 and 7.7 % less frame time in three static scenes, direct light, no denoiser, RTX 3060 Ti.
  [Philippi et al., EGSR 2023](https://diglib.eg.org/items/25d39acb-b94d-45db-9258-28d98ce15cb0/full): filtering across eyes, 0.31 to 0.48 ms, RTX 3090.

**Measure first**, at the settings in actual use: GPU time per pass (structure builds, initial candidates, temporal and spatial reuse, final shading, RR), and CPU time of the structure update apart from it. The ceiling is the right eye's
share of the first two groups. RR and the third group stay at two full evaluations.

## 10. Cost

All [judgement]; the only measured input is Control's 0.50x.

- **RTX 5090:** about half the mono rate before frame generation. DLSS per eye at a lower quality step is the main lever. Path tracing twice is the case to measure, not promise. 32 GB should hold a second set of histories.
- **RTX 5070 Laptop, 8 GB:** memory is the likely limit, before speed: second histories plus a second DLSS feature. Low textures, no ray tracing or path tracing; it may not fit at all.
- Less CPU cost than Control's second render, since most culling is on the GPU. Shadow maps are redrawn inside the graph (0x2257ee0), so drawing them once is an early saving.

## 11. Risks, ranked

1. **The second render repeats one-time work.** The "scene update" pass (0x22584c0, a lambda of renderWorldInternal) prepares the structure instances (0x227ba90), then queues top-level build jobs on worker threads (0x227b6d0).
   In Control, running the build lists twice hung the GPU, and dropping the right eye's list left structures unbuilt; both ended in Xid 13/109 [repo]. Here a later pass of the same graph (0x224df50) joins the jobs and empties their
   lists [static], which is encouraging. Whether the bottom-level builds tolerate a second run is **open**. Both calls sit behind a flag (0x38a494f or 0x37a8900), so ray tracing off probably avoids them [inference],
   but the pass also makes calls that always run (0x22b3510, 0x22ff820, 0x22f5340, 0x21fc310); what those consume was not traced.
2. **Incomplete history split.** Ghosting, shimmer or an uneven eye, worst with NRD, ReSTIR and RR.
3. **Cost and memory**, above all path tracing twice and 8 GB.
4. Streamline with two viewports, and frame generation on top.
5. Screen-space passes that assume a centred projection; CPU light and cluster selection from the unmoved camera.
6. Game updates move every address. Find functions by RTTI and signature, and switch the feature off on a mismatch.

## 12. First milestone and live checks

Settings: the special Proton, 1920x1080 or less, SDR, ray and path tracing off, frame generation off, motion blur, film grain and lens distortion off, DLSS on.

1. **Proxy and census, no change to the picture.** The DLL loads and all signatures match. Log per frame: thread and count of 0x2267230, 0x223aa00, 0x2239730 and 0x22388c0. *Expect one each, one thread.*
2. **One moved eye.** Pass 0x2267230 a changed copy of its `m::View`. *Expect correct shadows, reflections and culling at the edges.*
3. **Twice, zero separation.** Call it twice, keep the left picture between the calls, swap the previous camera, the graph list and the viewport id. **Pass: 10 minutes of play and one area change with no hang or Xid, and both eyes equal in photo mode apart from noise.** This is the go or no-go.
4. **Real separation**, half side-by-side, HUD in both halves.
5. Ray tracing, then path tracing with RR, one setting at a time; then per-pass GPU times.

Also to read off live: return codes of `slSetConstants` and `slEvaluateFeature` for the second id; video memory for the second eye; shared against separate visible lists; structure-build counts per eye; whether factory calls reach the proxy; HUD animation speed.
Test level streaming early: that is where Control failed.

## Not established

Owners of most pointer-held histories; where visible lists roll over; whether the bottom-level update may run twice; the graph's effect on async queues and fences; Streamline's dxgi load path; any timing or memory figure for this game.

## Method and scripts

- `scripts/idx.py EXE` builds an index (functions, RTTI, vtables, references); `scripts/q.py` queries it. Its `xs()` misses vector-encoded accesses; use `raw()` before claiming something is the only reader or writer.
- `scripts/Dec.java`: Ghidra headless script that decompiles a list of RVAs without the full analysis.
- Ghidra project, binaries and decompilations stay local (gitignored).
