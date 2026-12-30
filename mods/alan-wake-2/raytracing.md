# Ray tracing, path tracing and Ray Reconstruction in both eyes: the plan

2026-12-30, 15:00. **Nothing here is built or has run.** Findings are static (decompiled code and disassembly of our copy of `AlanWake2.exe`) unless a source is named; [inference] marks a conclusion of ours.
The goal: 3D with path tracing, Ray Reconstruction (RR) and frame generation, 3840x2160 from 1920x1080. Overlap 0.1.8 refuses the pair with any of them.

## What carries over from Aberrant (`wip/aberrant`, `mods/resonant/raytracing.md`)

| There, measured in CONTROL Resonant | Here |
|---|---|
| One scene build per pair: builder begin, update and build run in the first render only. Path tracing with RR ran about 27 min and 26 min clean. One Xid 109 in a menu, cause unproven | Same plan, next section. Control's `as_once=16` is the same idea, found after the other ways hung (docs/stereo.md, r8 to r51) |
| Reservoirs and most histories are in the graph's kept-texture list, already split per eye. Nine more pool textures are swapped by pointer around the second render | The kept list is split since stage d (0x3ae3a70). What lies outside it must be listed; the method is the same: look for the exit functions that give pool textures back |
| RR needs nothing but its own Streamline viewport per eye | Same (viewports 1 and 2, 0x377f250) |
| NRD refused: one instance for both eyes | **NRD doesn't run while RR is on**, whatever `m_ePTDenoisingQuality` says (below). Refuse it without RR |
| Half width per eye: apply-settings gets a copy with half the output and render width; HUD squeezed once | Same place exists: 0x22368e0 (copy at `RI+0x5d0`). The rest must be looked up again |
| The engine's occlusion test forgets the projection's sideways shift: small patches missing in one eye. Fixed by moving the shift into world-to-view for the test | **Likely the same, not proven.** The shader has the same name (`gpupipe_culling_meshlet`) and tests against `main_camera_occlusion` too (0x2255630, 0x22e37d0). `g_vOcclusionProjectionScale` is no evidence: it is the depth chain's size against a power of two. The answer is in the shader. It would already show in 3D without rays, as black specks in the eye drawn first (the right one) |
| 4K HDR, path tracing with RR: one eye 74.9 fps; two eyes at half width 65.5 pairs/s, at full width 32 to 39 with frame generation | A hint, not a forecast: another game, another scene |

## One scene build per pair

The scene update (0x22584c0, twin 0x2233b20) calls the builder (`RI+0x310`) twice, and only with ray tracing on: **prepare 0x227ba90**, then **queue 0x227b6d0**. The plan: skip both, whole, in the second render of an update,
but only if the first render ran them. Never filter lists, never repeat a build: both hung Control.

| Question | Answer |
|---|---|
| What does the skip stop from moving twice? | The static builds' state machine (0x2280e70, 0x2282a80: compaction reads its size exactly two steps after the build) and its counter `builder+0x520` (stepped in 0x227b6d0 only). Both then move once per update, as in 2D |
| Is the top level built anywhere else? | No. Its build call (0x2278df0) is reached only from the jobs that 0x227b6d0 queues (0x22753d0, 0x22750f0) |
| Does the later pass submit the first render's command lists again? | No. 0x224df50 joins the jobs, queues their lists, then sets both counts (+0x4e8, +0x4f8) to 0. In the second render it finds nothing and only waits again on the same fence |
| The free lists of the builder, which "step twice" (STEP3.md) | Harmless with the skip: 0x227d790 empties its three lists, so the second call finds none, and ids are handed out in 0x227ba90, which doesn't run again before the next update [inference]. The nine id pools (0x22f54e0) are not read to the end |
| The frame number the refits compare (0x2285550) | 0x3b6f3c0, set by a packet once per update (0x226b6e0), not by a render |

**Open, before the first launch:**
- Object uploads (0x22f5340) and dynamic descriptors (0x22ff820) still run twice in the same pass. Does the first render's top level refer to anything they replace?
- The second skinning (0x22b1400) writes the same vertices again. The builds may be on the asynchronous queue (switch 0x3773243, read by the build jobs), but before any tracing the first render makes the main queue wait for them, and the second skinning comes
  after that on the main queue [inference; whether skinning can itself be asynchronous isn't read].
- **The cluster path.** With NVIDIA's cluster structures (capability +0xaf of 0x38a6cc8) prepare fills other buffers. Our Proton branch `ge11-19` has a commit that adds that support (e88c00fe), so the Proton build decides which path the game takes.
  Log the byte at the start. The exe has an option `noclusters`; whether it is honoured isn't known.
- Who reads the counts that prepare clears at its start (`builder+0x2e8` to `+0x318`) after 0x224df50?

## Which passes run, and whose history they keep

The flags are worked out in 0x2268550, once per update: its two callers (0x23a9330, 0x23a9390) are frame packets. The passes and their owners, from the graph's declaration (0x225ab60, twin 0x2261000):

| Owner | Pass | Runs when | Its history |
|---|---|---|---|
| `RI+0x360` | path tracer 0x22c1b90 | path tracing, 0x38a494e | open |
| `RI+0x360` | 0x22c3420 | 0x38a493e, a second mode of the same setting (0x3ae3d30 = 2) | open |
| `RI+0x330` | reflections 0x2299670 | 0x38a4952 | open |
| `RI+0x338` | diffuse GI 0x22a9860 | 0x38a4947, not with path tracing | open |
| `RI+0x340` | 0x22a6db0 | 0x38a494a | open |
| `RI+0x348` | 0x2290cf0, ReSTIR direct light by its neighbours [inference] | 0x38a4953 | open; the names `g_tTemporalReservoirs0/1` are textures |
| `RI+0x350` | NRD 0x229ed60 (reaches 0x2028320 through 0x229d380 [inference]) | 0x38a4957 | one instance, made by size in 0x2028dc0 |
| `RI+0x358` | ReGIR light grid 0x2292ef0 | 0x38a4943 | follows the camera and keeps its last position: the second eye would see a step of one eye distance |
| `RI+0x328` | light cells 0x22a1d40 | in every pass 0x224df50 | open |

- **NRD and RR exclude each other**: 0x2268550 clears the NRD flag 0x38a4957 whenever RR (0x377f29f) is on. So for the wanted settings NRD needs no second instance.
- The path tracer is told about the mode at 0x3790748 (values 1 and 3 matter). Its link to the settings file isn't established.
- `g_rwbRtxdiGIReservoirBuffer` is a **buffer**, not a texture: if it is in use, looking for textures given back won't find it.
- Still to be placed: specular 0x2293850, fog volume `RI+0x1b8`, the owners marked open.

**Textures kept outside the graph's list**, complete by one criterion: every global that has an exit function giving it back to the texture pool (0x22271d0; the functions are 0x25f6c50, 0x25faaf0 to 0x25fda50, 0x2608460 to 0x2608550). There are 17:

| Pass | Globals |
|---|---|
| Denoiser 0x236c500 | 0x3ae3bf0, bf8, c00, c08, c10; and 0x3c23388, 3680, 3410, 3ea0, 3690, 3658 (function statics: whether they last beyond a render isn't known) |
| 0x233a030 | 0x3ae3c40 |
| Denoiser 0x2388e80 | 0x3ae39d0, 39d8 |
| GI 0x22a7520 | 0x3ae3a88 |
| 0x2387b80, 0x2385ff0 (`m_pColorHistory`) | 0x3ae39c8 |
| SSAO variant 0x238b2f0, also from the GI pass | 0x3ae3720 |

A pass makes the one it misses (null), and 0x2388e80 replaces one of the wrong size. So the second eye's set can start empty. Members of the owners above and buffers don't show up this way.
- Every history goes by update, not by render (0x3b6f3c0), so exchanging pointers per eye keeps the two sides in step.

## Steps

Each has its own option, **off by default**; off means the refusal stays as in 0.1.8. Each ends with the whole test suite plus its own case, and that case must fail when the fix is taken out.

| Step | Option | What | Stand-in case |
|---|---|---|---|
| 0 | - | Static: the open questions above, a list of every history with its owner, the occlusion test | `test/engine_test.cpp`: signatures, each unique in the exe |
| 1 | `stereo.ray_tracing` (`src/rays.cpp`) | One build per pair; lifts the refusal for ray tracing without path tracing. NRD and cluster structures refused (`stereo.ray_clusters = 1` allows the second). Counters: built, left out, second render alone. Two steps of the builder in one update switch 3D off | A stand-in builder with the real state machine (build, size two steps later, free one later). Must fail on a second step, a dropped build, a list submitted twice, a skip after a first render that built nothing |
| 2 | the same; `stereo.ray_histories = 0` shares them again, for comparison | The 17 textures outside the kept list, exchanged by pointer with the two of stage d (`src/pair.cpp`) | Every owner gets its own eye's object back; a size change drops both; switching off leaves the engine its own |
| 3 | `stereo.path_tracing` | Path tracing with RR, transparency 3 | Refused without RR; RR's viewport and inputs change with the eye |
| 4 | `stereo.half_width` | Half the width per eye, hsbs only | Every size the engine reads is the half one, the back buffer and HUD the whole one; switching during play |
| 5 | `stereo.frame_gen` (exists) | All together, 2x to 4x | The frame generation cases again, with half-width pictures and with rays |

Step 4 doesn't depend on 1 to 3 and can be tested without rays. Step 1 also needs a repair for missing patches if step 0 finds Aberrant's occlusion fault here.

## Risks

1. **A GPU hang** (Xid 109 or 13) from a build repeated, dropped or freed too early. One build per pair is what held in two related games; it is unproven here. It showed at area changes in Control, so each run has some.
2. **The wrong Proton looks like our fault.** Without the shader reordering fix this game hangs by itself with path tracing, and with ray traced transparency (proton-ge `AW2_PATH_TRACING_XID109.md`). Every slot starts with the same settings in 2D, on the same Proton.
3. **A history we miss**: ghosts or flicker in one eye. Not a crash. The eyes at separation 0 show it, apart from noise.
4. **Speed.** One game thread was near its limit in 3D without rays (46.8 pairs/s in the slow place, provisional). Half width helps only the graphics card; frame generation smooths but doesn't raise the pairs. The skip saves one build per pair.
5. **Memory** at 4K with path tracing, two sets of histories and frame generation. Resonant used 14 to 16 GB; not measured here.
6. **Frame generation for two viewports** hasn't run in this game yet. Its own slot comes first.

## Lab slots

On top of the two planned (timing, frame generation without rays). Stop at the first Xid, as always.

| Slot | Content | Passes when |
|---|---|---|
| A | Clusters off. 2D with path tracing as the reference; then step 1, reflections only; clusters on at the very end, as a run of its own | 10 min in 3D with area changes, no Xid, one build per update in the counters |
| B | Step 2: all ray tracing, transparency 3, at separation 0 and then real | Eyes equal but for noise |
| C | Step 3: path tracing with RR, 1080p output, then 4K | 10 min with area changes |
| D | Step 4: half width without rays, then with path tracing | Picture, HUD and cutscene bars right; times under the GPU lock |
| E | Step 5: 4K HDR, 2x then 4x, then a long run of 25 min | No Xid; memory steady; times under the GPU lock |

**Proton** [from the proton-ge project's session, 2026-12-30; its measurements, not ours]:
- `GE-Proton11-19-hypxr-r2` for these slots: it has the reordering fix (b7fc6e66), the fsync fix and cluster support. Path tracing in this game hasn't run on it; a build from the same commits was fine in a short run.
- The user plays on `GE-Proton11-12-hypxr-aw2`: the fix as an earlier commit (623c11ae), **no cluster support**, and the fsync freeze (LAB.md). So "clusters off" is closest to their game, and **one run on exactly that build comes before anything goes to them.**
- Clusters off: `VKD3D_DISABLE_EXTENSIONS=VK_NV_cluster_acceleration_structure,VK_NV_partitioned_acceleration_structure` (used in Resonant, not in this game yet). `DXVK_NVAPI_LOG_LEVEL=info` shows what the game asks for.
- 2D reference: path tracing with RR, 1080p internal, one still view, short runs: 77 to 78 fps on three builds, no Xid.
- Unexplained so far: the black screen on -r2 (LAB.md, r12), and Xid 109 in Resonant with path tracing on several builds.

**Five slots if all goes well; count on seven or eight**, since two or three will find a fault. B can join A, and D can join C, if the first half passes early.
