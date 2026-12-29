# Ray tracing in 3D: what it would need

Now: with ray tracing, path tracing or Ray Reconstruction on, the mod refuses 3D (the game's own picture, unpacked, and a log line). This note is
the plan for lifting that. **Nothing here has run**; tags as in [feasibility.md](feasibility.md): [S] read from the exe, [G]
judgement, [C] measured in Control by Threshold (`docs/stereo.md`), an older version of this engine.

**In short.** The method stays: the same two calls. Three things are missing, in this order: one shared build of the scene for the rays (this is what
crashed the graphics card in Control), a second set of the ray tracing histories, and a second Ray Reconstruction history that is
proven to be separate. Then the question is speed, which nobody has measured. Ray tracing without path tracing is within reach;
path tracing at full quality for both eyes probably needs a very low render resolution, or sharing between the eyes, which is research.

## Order of work

| Step | What | Done when |
|---|---|---|
| 1 | **Measure one eye** in 2D: ray traced reflections, all ray tracing, path tracing with Ray Reconstruction; per pass if it can be had; memory. Needs no code | a table of frame times under the GPU lock |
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

**Here** [S]: the builder is newer (clusters, skinned templates, `RaytracingTopLevelBuilder`). Known pieces: `0x3042800`/`0x3042820`
start building from `renderer+0x310` in the lighting pass; three graph passes (`0x3025f40`, `0x3026050`, `0x3026150`) each start a job and
keep its handle in one global (`0x611bdb8`, `0x611bdc8`, `0x611bdd8`), so a second render replaces the first one's handle; the
top-level build is given the camera position; clusters rebuild by distance and hit count.

**To do:** find the update that fills the lists, its counter, the compaction steps and the command list it records; find who waits for the three
handles. Then skip the update, the build and the counter for the second call, and keep the first one's results alive until the second has used them.
The structures are culled for the first eye with a margin ("Culling view expansion"): Control's 6.5 cm between the eyes made
no visible difference [C]. Hit counts would come from one eye only, or from both: harmless either way [G].

## 3. Histories

Everything of ray tracing below is shared today, except where noted [S]. The pattern of `pair.cpp` fits: swap a pointer per eye. A null
history is created by the pass itself where the table says so.

| history | where | null is fine |
|---|---|---|
| ReSTIR reservoirs 0 to 2 and two visibility buffers (`0x304f2d0`) | graph's kept list: **already per eye** from stage d | yes |
| transparent reflections' colour (`rtprevioustransparentcolortmp`, `0x3064510`) | graph's kept list: **already per eye** | yes |
| direct light: diffuse, specular, moments (`0x31ecf30`) | globals `0x611fcc0`, `0x611fd00`, `0x611fd58` | to check |
| direct light: gradients (`0x31a01e0`) | global `0x6120240` | yes |
| reflections (`0x3211920`) | global `0x61196e0`, and its output beside it | yes |
| diffuse GI (`0x3077770`) | global `0x6119b10` | yes |
| SVGF and the other direct light variants, second specular history | near the first row | to check |
| previous camera **position** | globals `0x6172600` to `0x6172610`, beside the view's own | not a pointer: find out who reads it |
| light grids and cells (ReGIR and others) | not found yet | if they are centred on the camera, share the first eye's |

In Control the matching histories were four globals and one more that stayed hidden until a ghost showed it [C]. Expect one like it.

Two more traps: a wrong previous camera position gives motion at rest. And both eyes draw the same random numbers, so noise sits still on the
screen: at screen depth, not on the surfaces. Control gives both eyes the same numbers [C]; try both here [G].

## 4. NRD

One instance, made by begin when the size changes (`0x1d57c20`, kept at `0x5ed7438`), run by `0x3071b10` through `0x1d58330` [S]. Its histories
are inside it. A second one needs a second creation with the same settings and a swap of that global with its neighbours (`0x5ed7428` to
`0x5ed744c`). Its reset follows the cut flag [G]. Not needed at all with Ray Reconstruction: it can be left refused.

## 5. Ray Reconstruction

It runs on Streamline's viewport, which the pair already changes per eye (1 and 2), so a second history should come by itself, as it did
for DLSS [G]. To check: that options and all inputs (colour, depth, motion, albedos, normals, specular motion) are tagged for the viewport in use within each
call; that `0x3025770` doesn't keep a copy of the handle; that the memory for two fits. All inputs must be of the same eye, so sharing denoised
colour between the eyes is out.

## 6 and 7. Path tracing and the price

Two calls trace twice. Rays, reuse and denoising are the bulk and are all per eye; only the scene build is saved. So expect a little under twice the
2D time [G], from a mode that already leans on frame generation, which 3D can't use yet (feasibility.md section 15). **3D with path tracing
will feel slow until frame generation works per eye**, so that may well come first.

If the reference (6) is too slow, in order of risk:

1. lower render resolution per eye, fewer bounces: no code
2. the left eye's reservoirs of this update as extra candidates for the right eye, tested by depth and normal, **diffuse only**.
   It saves time only if the right eye traces fewer candidates of its own
3. diffuse GI of one eye projected into the other, holes traced
4. never: specular, reflections, refraction, transparent layers. They differ between the eyes, which is what makes them look right

That is Pharos's advice (feasibility.md section 10): scene build first, two full histories as the reference, sharing last. Its reason for
dropping the idea in Assassin's Creed, cheap ray tracing without reservoirs, doesn't hold here.

## Unknown

Every frame time and memory figure; the counter and compaction of the new builder; where the light grids are centred; whether a
second Ray Reconstruction viewport behaves; whether the headset or display can hide the noise at low resolution.
