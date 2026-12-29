# Overlap step 3: both eyes in one frame (first build, unverified in the game)

2026-12-28. Continues the [feasibility note](../../games/alan-wake-2/feasibility.md), same build (Epic 1.2.11), RVAs in `AlanWake2.exe`.
**Everything here is static analysis** (disassembly and decompilation) unless marked [inference]. Lab results are in [LAB.md](LAB.md).

## The first build

`src/pair.{h,cpp}`: the order of steps, no addresses, with a host test (`test/pair_test.cpp`). `src/overlap.cpp`: hooks and refusals. **Nothing here has run in the game.** The test passes, and fails when any one of the fixes is taken out; it
checks our logic against a model of the table below, not the game.

With `stereo.pair = 1` and `mode = left | right`, both eyes are rendered inside the world hook: the other eye first, the **shown** eye last. So the engine puts the HUD on the shown eye and presents it, and HUD, end and present run once.
The UI is therefore painted once per update, which CONTROL Resonant needed. The mode and stage are read once per update.

| `stereo.stage` | The second render |
|---|---|
| 0 | None: hooks only |
| a | Same camera, shared histories. Jobs joined between the calls, history reset repeated |
| b | Adds a previous camera, kept textures and a Streamline viewport per eye; the previous-transform store is left to the last call. Whether its upload state allows that is this stage's question |
| c | Adds each eye's own camera |

One render is made, with the reason in the log, when RT, PT, RR or frame generation is on, when the upscaler isn't DLSS (from stage b), when a function isn't recognised, or after a second render that took over 2 s (until `pair` is set again). Leaving or
re-entering the pair, a gap in updates and a change of the shown eye each restart the histories.

**Not included**: the two eyes in one picture, and separate SSAO, TAA, volumetric and post-process histories (owners below). Expect ghosting or flicker from those from stage a on.

The world render's other arguments can be passed twice [static]: `light` is a plain pointer, only read; `captures` is always a valid address and never read by the render.

## Answers to the two open items

**May the bottom-level structure builds run twice in a frame? Not unchanged.** Two parts of the engine count renders as frames (below). The updates can be limited to the
first eye, and a scheme for that exists on paper. With ray tracing off the question probably doesn't arise; lab run 1 shows whether it does (`rt.builds`).

**Who owns the pointer-held histories?** Six owners are known, all members of the renderer object `RI`. The light denoisers, GI and specular are not resolved.

## The frame

```
frame hook (0x223b870), only when renderWorld is set and mode is a two-eye mode
  world(left copy)      0x2267230
  copy the left picture out; swap per-eye state to the right eye's
  world(right copy)
  swap the state back
  HUD once, end of frame, present: the engine's own
```

The second call goes **inside our world hook**, not by running the frame function twice. So the frame counter (moved by its own packet), the Streamline token, the previous-camera store
and the HUD stay once per frame.

## What runs in the scene update

The "scene update" pass (0x22584c0, twin 0x2233b20) runs inside every world render, in this order:

| Call | What | A second run in the frame |
|---|---|---|
| 0x22b3510 | `RI+0x370`, activates and frees skinned geometry from dirty bits | Nothing left to do, unless the right eye brings new geometry [inference] |
| 0x22ff820 | Copies dynamic descriptors to the current frame slot (0x38a6d2c) | Same slot, same data |
| 0x22f5340 | `RI+0x238`, flushes uploads, recycles ids to a global free ring | **Open:** ids could be recycled a call too early |
| 0x227ba90 | `RI+0x310`, prepares the builds (only with the RT flags) | **Not safe**, below |
| 0x21fc310 | `RI+0x1b0`, skinned bounds jobs, joined inside | Repeats work |
| 0x22b1400 | GPU skinning, returns a fence | Repeats work; same result [inference] |
| 0x227b6d0 | Queues the top-level job (0x22753d0) and skinned-build jobs of 1024 (0x22750f0); adds 1 to `builder+0x520` | **Counter must not move twice** |

A later pass of the same graph (0x224df50) joins the jobs, waits on the fences with a GPU queue wait (0x2041280) and empties the lists. So nothing queued by the left eye is left over when the right starts.

### Static structures: compaction reads a size too early

The manager (global 0x3b70f88) is advanced by 0x2280e70 -> 0x2282a80, once per scene update. An entry goes 0 -> 1 (built), then 1 -> 2 when `builder+0x520` is **exactly** two higher (copied to
a compacted size the GPU wrote back), then 2 -> 3 (original freed). The size is read from a mapped buffer, one slot per parity of the counter, **with no fence check**.
One render per frame: the read comes two frames later. Two renders per frame: one frame later. The CPU can then read a size the GPU hasn't written, and compact into the wrong space [inference: the likely result is
a device fault, as in Control]. Compaction has two switches, 0x37917c0 and 0x37917a8 (both 1).

### Skinned structures: rebuilt instead of refitted

The build list (`builder+0x4b8`, count +0x4c0, 12-byte records at +0x4a8) is made anew by each prepare. Time slicing by (frame + order) mod N picks the same entries again in the same frame. 0x2285550
refits only if the last build was in frame − 1; a second build in the same frame becomes a full rebuild **into the same memory** the left eye's work may still read [inference].

### Scheme for the right eye

1. Skip 0x2280e70. Its output lists (`builder+0x2f0/+0x300/+0x310`) are zeroed by the caller before the call, and new static structures wait for the next left eye, as they already do when over budget.
2. After 0x227ba90, drop from `+0x4b8` what the left eye built this frame. **Keep entries only the right eye has**: in Control, dropping the whole list left structures unbuilt and hung the GPU.
3. Hold `builder+0x520` so that it moves once per frame.
4. Let 0x227b6d0 build the top level for the right eye (0x2278df0 also runs with an empty list).

Not covered yet: the cluster path (NVAPI cluster structures; capability byte +0xaf of 0x38a6cc8; count `+0x364` is copied inside 0x227ba90, before we could filter; `noclusters` is a command-line
option of the exe and may avoid it), the async-queue variant (flag 0x3773243, set in 0x2258680), and the id recycling above.

## What one update makes for one render

2026-12-29, after CONTROL Resonant crashed on its second render (section 13 of `mods/resonant/feasibility.md` on `wip/aberrant`). All static; none of the fixes has run.

**Method.** Call graphs of the world render (2,577 functions, lambdas followed through their vtables, 13 added by hand), HUD, end and present. Compared: globals and pointer members written outside the render against those read and
cleared in it, waits and job joins, uses of the frame number. **Virtual calls on engine objects aren't followed**, so the list can miss something.
A cross-check: when a frame has no world render, the frame function (0x223b870, from 0x223b9a0) does the per-update work itself, so that branch is the engine's own list.

| Used up or rolled by the first call | What the second call would do | Fix |
|---|---|---|
| **Previous transforms.** The graph's last pass (0x223bf80) calls 0x222a9d0: it copies the GPU buffer bound as `g_sbInstanceLocalToWorld` over `g_sbInstancePreviousLocalToWorld` (0x222aa8b), does the same on the CPU, clears the dirty bits, and rolls the LODs (0x2230c60) | See previous = current: **no object motion in the right eye**, so smearing on moving things with DLSS. No crash | Skip 0x222a9d0 (one caller) in the left render. Whether its upload state (`+0x300`, `+0x3a8`) allows a skip is open |
| History reset 0x3b6f3cb: raised by two messages (0x2237700, 0x226b4f0) and by a mode change (0x3b6f7e7), cleared by the render's tail (0x22681c5) | Keep a stale right history after a settings change. A camera cut is safe: 0x38a4962 stays set until the end call and raises it again | Note both flags before the first call, raise 0x3b6f3cb before the second |
| Four jobs joined only by the end call: texture LODs (handle 0x38a6fb8, started by 0x2228340), mesh streaming (`RI+0x1e8`, +0x60), and the handles at `RI+0x200` +0x2a8 and `RI+0x1a8` +0x628 | Overwrite a handle, so the first job is never joined, and write what that job may still read | Join all four between the calls the way the end does: 0x2454100(job system at 0x392f370, handle). Joining twice is harmless (flag at +0xb) |

**Resonant's six, looked for here**

| There | Here |
|---|---|
| Constants pointer set by begin, nulled by the render's tail (the crash) | Not found. 0x223bbe0, called "begin" so far, only takes GPU captures. The view pointer 0x3927240 is nulled by the tail but set by each call. The mapped object buffers nulled in the render (0x2230d10) are mapped by the same pass (0x22313e0) |
| Frame fences freed by end | **Yes, corrected.** The end call frees finished frames by number (0x20271d0) and pushes {frame number, fence} to the list at 0x3989a48. Harmless while the end runs once per pair, as in this build. Present has a second fence and reclaim (0x203f400), also once. Two renders use more upload memory between presents |
| Reset flag from begin | Yes, 0x3b6f3cb |
| Settings-changed flag | Yes, 0x3b6f7e7. 0x3b6ff45 (resolution) is safe: it leaves the previous camera invalid until the end call, which counts as a cut |
| SSAO textures by frame number | Owner `RI+0x108`, below; its swap isn't traced |
| Effect command lists emptied by the render | Not found as such; effects behind virtual calls (`RI+0xe0`, `RI+0xe8`, slot 4, also in 0x223bf80) aren't read yet |

Also stepping twice, both in 0x223bf80: the free lists of the ray-tracing builder (0x227d790) and nine id pools (0x22f54e0, `RI+0x248` to `+0x280` and `+0xd8`). An id freed by this update could be reused one render early [inference].
Mesh streaming (`RI+0x1e8`, 0x22dab10) doesn't start again while its jobs run. The last render also decides which picture the HUD is drawn on (`RI+0x448`, set in 0x223bf80): the right eye's.

## Per-eye state

| State | Where | Known |
|---|---|---|
| Previous camera | `RI+0x598`: +0x3c0, +0x440, valid flag +0x4a0 | Yes. The end call stores one eye's; store the other's ourselves |
| Persisted graph textures | List: pointer 0x3ae3a70, count 0x3ae3a78, capacity 0x3ae3a7c | Yes. Swap all three together |
| DLSS and RR history | Streamline viewport id 0x377f250 (1) | Yes. Use 2 for the right eye |
| TAA / supersampling | `RI+0x168` | Owner |
| SSAO | `RI+0x108` | Owner |
| Volumetric light | `RI+0x110` | Owner |
| Deferred light filtering | `RI+0x118` | Owner, probable |
| Vector blur | `RI+0x140` | Owner |
| Post-process, auto-exposure | `RI+0x188`; two lens-distortion textures at +0x20, indexed by the parity of frame + 1 | Owner. **Share the exposure**, or the eyes differ in brightness |
| NRD | Passed through its pass (0x229d380) | Partly. Off at first |
| ReSTIR and direct-light denoisers (0x233a030; 0x236c500 through 0x2285d00), GI (0x22a7520), specular (0x2293850), deferred shadow buffers (0x2251c40) | - | **No**. The last one may matter with ray tracing off too |

For an owner object, the plan is Control's: a second set of the history textures, pointers swapped around the right eye's render. Which fields of each object are the textures isn't listed yet.
Lab check at separation 0: any owner we missed shows up as a difference between the eyes.

## Composition and the HUD

- Copy the left picture out before the right render overwrites it, and compose **above Streamline**, before the engine's present (0x22388c0). Lab run 1 says what our dxgi proxy sees.
- HUD once, into both halves. The composition is generic and belongs in `src/stereo_common`.

## From play in Control

The person playing Control reported two things in cutscenes. Both probably apply here [inference], since the engine is related:

- **The depth-of-field cut-out around a character sits beside the character, in opposite directions per eye.** Some pass uses a mask or depth from the wrong eye, or from the unmoved camera. Look for
  it here in step 2 already: compare depth of field on and off in one eye, in a cutscene. The first lab runs have it off.
- **Extreme close-ups have far too much disparity to fuse.** Limit it: cap the near disparity by lowering the separation (or moving the convergence nearer) from the nearest depth in the picture,
  smoothed over time, reset on a camera cut. `convergence` and `separation` are per-frame inputs to the shared maths, so this can be shared between the games.

## Order of work

1. Lab runs 0 to 2 of [LAB.md](LAB.md).
2. World twice at separation 0, RT, PT and FG off, with the first three rows of the table split.
   **Pass: 10 minutes and one area change with no hang or Xid**, and the eyes equal but for noise. Test streaming early: that is where Control failed.
3. The owner objects, one at a time, each judged by the difference between the eyes at separation 0.
4. Real separation, composition, HUD.
5. Ray tracing with the scheme above (first with the `noclusters` option, if that works). Then path tracing with RR. Frame generation last.

## Corrections to the feasibility note

- 0x12bb580 is the setViewToWorld of the larger `rend::View` (it writes up to +0x768). **Never call it on an `m::View`** (0x2e0 bytes): it would write past the end. 0x12bb1d0 stays inside. Overlap calls neither: it uses
  `stereo_common/view.h`.
- 0x223bbe0 isn't the start of the frame's setup: it only takes GPU captures.
- The 24-byte signatures there are not unique (0x223b870's matches 138 places). Use those in `src/engine.cpp`: each matches once in `.text`.
