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

**Built, never run in the game:** `rays.cpp`. In the second call begin, update and build are skipped if the first call of the same update did them;
the wait runs, finds empty lists and a fence that has passed. Off unless `[debug] rays3d` in `aberrant.ini` names `rt`, `pt` or `rr`: each lifts
its refusal in 3D, and only when all three hooks are in, so there is no way to build twice. On the stand-in (`test/run`, case `rays`):
one begin, update and build per update, also when rays go off and on in a running pair.

The next update's refits write in place, but their queue first waits for a fence of that update's graphics work, so they come after the second eye's rays.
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

Every frame time and memory figure; where the light grids are centred; whether a
second Ray Reconstruction viewport behaves; whether the headset or display can hide the noise at low resolution.
