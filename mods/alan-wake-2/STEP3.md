# Overlap step 3: both eyes in one frame (stages 0 to e have run in the game; f, the fix for effects, and the close-up limit have not)

2026-12-28. Continues the [feasibility note](../../games/alan-wake-2/feasibility.md), same build (Epic 1.2.11), RVAs in `AlanWake2.exe`.
**Everything here is static analysis** (disassembly and decompilation) unless marked [inference]. Lab results are in [LAB.md](LAB.md).

## The first build

`src/pair.{h,cpp}`: the order of steps, no addresses, with a host test (`test/pair_test.cpp`). `src/overlap.cpp`: hooks and refusals. Stages 0 to c ran in the game for 13 minutes on 2026-12-29, d for 1.6 ([LAB.md](LAB.md)). The test passes, and fails when any one of the fixes is taken out; it
checks our logic against a model of the table below, not the game.

With `stereo.mode = sbs`, both eyes are rendered inside the world hook: the right eye first, the left, the **shown** eye, last. (Up to r17: `stereo.pair = 1` with `mode = left | right`, the one named last.) So the engine puts the HUD on the shown eye and presents it, and HUD, end and present run once.
The UI is therefore painted once per update, which CONTROL Resonant needed. The mode and stage are read once per update.

| `stereo.stage` | The second render |
|---|---|
| 0 | None: hooks only |
| a | Same camera, shared histories. Jobs joined between the calls, history reset repeated |
| b | Adds a previous camera, kept textures and a Streamline viewport per eye; the previous-transform store is left to the last call. Whether its upload state allows that is this stage's question: it does (r14) |
| c | Adds each eye's own camera. The last stage of build 1d7734f |
| d | Later build. Adds a shadow and a volumetric-light history per eye, the latter with its camera |
| e | Later build. Both eyes in one picture, HUD in both. **The default** |
| f | Effects, lens flares and occlusion queries for both renders (`src/effects.{h,cpp}`). **Not run in the game** |

One render is made, with the reason in the log, when RT, PT, RR or frame generation is on, when the upscaler isn't DLSS (from stage b), when a function isn't recognised, or after a second render that took over 2 s (until `mode` is set again). Since 0.1.8 the picture is then the game's own, and Quiver and the window tag say "mono"; before, it went into both halves with "hsbs", except with frame generation. Leaving or
re-entering the pair, a gap in updates and a change of the shown eye each restart the histories.

**Not in 1d7734f**: stages d and e. Expect shadows and volumetric light to ghost or flicker up to stage c. The fog volume is shared in every stage.

The world render's other arguments can be passed twice [static]: `light` is a plain pointer, only read; `captures` is always a valid address and never read by the render.

## Answers to the two open items

**May the bottom-level structure builds run twice in a frame? Not unchanged.** Two parts of the engine count renders as frames (below). The updates can be limited to the
first eye, and a scheme for that exists on paper. With ray tracing off the question probably doesn't arise; lab run 1 shows whether it does (`rt.builds`).

**Who owns the pointer-held histories?** With ray tracing off: known, under Per-eye state, but for vector blur and one SSAO variant. The ray-tracing denoisers, GI and specular are not resolved.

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
cleared in it, waits and job joins, uses of the frame number. **Virtual calls on engine objects aren't followed**, so the list can miss something; the two in the render's tail were read by hand (next section).
A cross-check: when a frame has no world render, the frame function (0x223b870, from 0x223b9a0) does the per-update work itself, so that branch is the engine's own list.

| Used up or rolled by the first call | What the second call would do | Fix |
|---|---|---|
| **Previous transforms.** The graph's last pass (0x223bf80) calls 0x222a9d0: it copies the GPU buffer bound as `g_sbInstanceLocalToWorld` over `g_sbInstancePreviousLocalToWorld` (0x222aa8b), does the same on the CPU, clears the dirty bits, and rolls the LODs (0x2230c60) | See previous = current: **no object motion in the right eye**, so smearing on moving things with DLSS. No crash | Skip 0x222a9d0 (one caller) in the left render. A skip is safe as far as the code shows: next section |
| History reset 0x3b6f3cb: raised by two messages (0x2237700, 0x226b4f0) and by a mode change (0x3b6f7e7), cleared by the render's tail (0x22681c5) | Keep a stale right history after a settings change. A camera cut is safe: 0x38a4962 stays set until the end call and raises it again | Note both flags before the first call, raise 0x3b6f3cb before the second |
| Four jobs joined only by the end call: texture LODs (handle 0x38a6fb8, started by 0x2228340), mesh streaming (`RI+0x1e8`, +0x60), and the handles at `RI+0x200` +0x2a8 and `RI+0x1a8` +0x628 | Overwrite a handle, so the first job is never joined, and write what that job may still read | Join all four between the calls the way the end does: 0x2454100(job system at 0x392f370, handle). Joining twice is harmless (flag at +0xb) |

**Resonant's six, looked for here**

| There | Here |
|---|---|
| Constants pointer set by begin, nulled by the render's tail (the crash) | Not found. 0x223bbe0, called "begin" so far, only takes GPU captures. The view pointer 0x3927240 is nulled by the tail but set by each call. The mapped object buffers nulled in the render (0x2230d10) are mapped by the same pass (0x22313e0) |
| Frame fences freed by end | **Yes, corrected.** The end call frees finished frames by number (0x20271d0) and pushes {frame number, fence} to the list at 0x3989a48. Harmless while the end runs once per pair, as in this build. Present has a second fence and reclaim (0x203f400), also once. Two renders use more upload memory between presents |
| Reset flag from begin | Yes, 0x3b6f3cb |
| Settings-changed flag | Yes, 0x3b6f7e7. 0x3b6ff45 (resolution) is safe: it leaves the previous camera invalid until the end call, which counts as a cut |
| SSAO textures by frame number | Not by frame number: swapped once per render at `RI+0x438` (Per-eye state) |
| Effect command lists emptied by the render | **Yes**, and lens flares and occlusion queries break too: last section |

Also stepping twice, both in 0x223bf80: the free lists of the ray-tracing builder (0x227d790) and nine id pools (0x22f54e0, `RI+0x248` to `+0x280` and `+0xd8`). An id freed by this update could be reused one render early [inference]. With one scene build per pair this is harmless for the builder: [raytracing.md](raytracing.md).
Mesh streaming (`RI+0x1e8`, 0x22dab10) doesn't start again while its jobs run. The last render also decides which picture the HUD is drawn on (`RI+0x448`, set in 0x223bf80): the right eye's.

## The unread parts of the render's tail: safe to run twice

2026-12-29, static: disassembly of each function and its callers. **Nothing found makes the first build (1d7734f) unsafe to launch.** None of it has run twice in the game.

| Part | What it does | Twice in one update |
|---|---|---|
| `RI+0xe0` slot 4 (0x2211cd0), `rend::ShadowInterfaceDepth`; `RI+0xe8` slot 4 (0x2212bf0), `rend::ShadowInterfaceColor` | Give back the shadow slots: count and pointers to zero, the first under its lock | Safe. The slots are handed out (slot 2, 0x2211ed0) by 0x21f73b0 and 0x2379670, both under 0x2258680, inside the same render. Each render clears what it made |
| Transform store 0x222a9d0, **run twice** (stage a) | Copies current to previous for dirty objects, clears the dirty bits (0x2230ac0), rolls LODs (0x2230c60), empties the moved list | Safe. The second finds nothing dirty; previous = current, so no object motion in the shown eye |
| The same, **left out of the first render** (stages b, c) | Dirty bits and list stay for the second render, which uploads the same transforms again. Sizes (0x22313e0), filling (0x2231060) and unmapping (0x2230d10) all happen inside one render | Safe on this evidence: for an update without a world the engine itself (0x223b870, other branch) runs 0x21fa020, 0x222b220, 0x2231280 and 0x2230c60 **without the store**. That branch ran live in every menu and video of r10. Repeating the upload within one update is reasoned, not something the engine does. Left over: the previous LOD isn't rolled between the calls |
| 0x2281030, 0x22f54e0, 0x21fbea0, 0x2230a50 | Free empty pages; return freed ids; clear flags; statistics | No problem found. A freed id can be reused by the next render, as always; the next render is now in the same update, on the same queue |
| 0x22e6640 | Swaps each object's visible-meshlet lists (+0xf8/+0x100, +0xe8/+0xf0) | The eyes share one history. Culling tests what wasn't visible before, so this costs time, not correctness [inference] |

## Per-eye state

| State | Where | Known |
|---|---|---|
| Previous camera | `RI+0x598`: +0x3c0, +0x440, valid flag +0x4a0 | Yes. The end call stores one eye's; store the other's ourselves |
| Persisted graph textures | List: pointer 0x3ae3a70, count 0x3ae3a78, capacity 0x3ae3a7c | Yes. Swap all three together |
| DLSS and RR history | Streamline viewport id 0x377f250 (1) | Yes. Use 2 for the right eye |
| SSAO, sun shadow and reflection filter (`SSAO::filterShadows`, 0x21e7a50) | `RI+0x438` (`m_pOldDeferredShadowBuffer`). Each render makes `RI+0x440`, then swaps the two | Stage d. Exchange the pointer. 0x2251c40 makes a new texture when it is null or of the wrong size, so ours starts null |
| Volumetric light (0x21b5a10, `temporal_blur`) | `[RI+0x110]+0x10`; +0x8 is this frame's. The camera it compares with: +0x40 to +0x6f | Stage d. Exchange both. A null texture makes it use +0x8 (0x21b5ec0), so ours starts null |
| Fog volume (0x21bac90) | `RI+0x1b8`: +0, +8 swapped with +0x20, +0x28 at its start; flag 0x378d9c0 | **Shared, a known gap.** The second eye blends with the first's fog of the same update, so fog may sit off by the eye distance and trail when moving. Where its textures are made isn't found, so a second set needs more work |
| Auto-exposure | `RI+0x188`, +0x10/+0x18 by parity of 0x39271d4, written by three frame packets (0x226b6e0, 0x23a96a0, 0x23a9750), never by a render | None needed: both eyes read the same value and write the same next one; the last counts. Equal brightness |
| Lens distortion | Two textures at `RI+0x188`+0x20, by parity | None needed |
| TAA / supersampling | `RI+0x168` (`SSAA::m_pPreviousFrame`, 0x2263ed0) | Not used with DLSS; without DLSS the pair is refused from stage b |
| Previous depth, reflection, transparent depth and visibility | Names in the kept-texture list | Yes, with that list |
| Vector blur | `RI+0x140` | Not resolved. Motion blur is off in the lab |
| A second SSAO filter (0x238b2f0, when 0x3ae36c8 is 1) | 0x3ae3720 | Not resolved: when it is used isn't known |
| Ray-tracing denoisers (0x2387b80 with `m_pColorHistory` 0x3ae39c8, 0x236c500, 0x233a030, 0x2388e80), NRD (0x229d380), GI (0x22a7520), specular (0x2293850) | - | Off: the pair is refused with ray tracing |

All static. This is Aberrant's way (`mods/resonant/src/pair.cpp`): exchange pointers, never copy, and let the engine make what is missing. Lab check at separation 0: an owner we missed shows up as a difference between the eyes.

## Both eyes in one picture (stage e)

Works in the game with hsbs (r17, [LAB.md](LAB.md)); sbs hasn't run. `src/picture.{h,cpp}` holds the order (host test `test/picture_test.cpp`), `src/picture_engine.cpp` the engine's functions (`test/engine_test.cpp`). `test/run` runs all tests.

- Each world render leaves its finished picture at `RI+0x448` (0x223bf80), a texture of the pool at 0x38a6f90, and gives it back at once. The next render would get the same one. So the pool's in-use byte is set after each render, under
  the pool's lock, and cleared by its own release (0x22271d0) after the end of the frame.
- **HUD in both eyes.** The HUD call paints the UI's views once (`ui::UIRenderer` slot 2, 0x24bee40, which empties a queue) and then lays them over the picture (slot 3, 0x24be580, "composeSceneAndUI", which uses nothing up). Slot 3
  runs a second time, on the other eye's picture. So do, since 0.1.7, the update's queued shapes under and over the UI (0x2208f70), among them the game's fade to black (LAB.md, "One black half at a fade"). The UI has no depth of its own: it sits at the plane of the screen.
- Before the end call (0x2239730) both pictures are drawn into the halves of a third pool texture with the engine's own copy (0x2367e50, copy.rfx). That one becomes `RI+0x448`, and the engine's end treats it as usual, HDR and gamma included.
- **hsbs**: the third texture has the normal width. **sbs**: twice that; the back buffer is made twice as wide at the start, and the end's one viewport is widened with it. The game keeps seeing its own width.
- Layout told to Quiver (`quiver_stereo_layout`) and window tag (`stereo-hsbs`): "mono" from the start, "hsbs" with the first update that has a pair, "mono" and no tag again with the update that switches 3D off or refuses it. Menus, videos and loading in between go into both halves and stay hsbs. The picture follows the same rule, so tag and picture always agree (`test/on3d_test.cpp`; not yet run in the game; the tag needs Hyprland, which the lab's container hasn't). With sbs every picture of the run is packed, also with 3D off.

**Compared with Aberrant** (`wip/aberrant`, `mods/resonant/src/pair.cpp`, which has composed a picture in its game). It has no third texture: it lets the engine's end run per eye, straight into half of the back buffer, and sets viewport and scissor
again after every bind. Ours draws two copies into a texture first and lets the end run once, because here the HUD call and the end stay single. It gets the device context from a function of its game; Alan Wake II inlines that, so we read the thread's
block ourselves, and got it wrong (r16). Taken over: the scissor is set with the viewport. Checked against the game's code after r16 [static]: the context's address, the bind structure (a pool texture's first pointer at +0xc8), and that the copy binds nothing.

**The wide hook for sbs** [static, `test/engine_test.cpp` with the real MinHook; not run in the game]. MinHook refused "set viewport" (0x20404b0, r15) because its decoder doesn't know VEX, and the function starts with `vxorps`. That function ends by
jumping to 0x2040900 (context, D3D12 viewport), where all viewports of the engine end up, which starts with `mov r11, rsp; sub rsp, 0xf8`. The hook is there. Because of the jump the return address is still that of the end's one call (0x2239c0e),
so exactly that viewport is doubled, with its scissor, and only while a wide picture is shown.

The copy squeezes correctly (r17). Open: whether Streamline accepts the wider back buffer (sbs), and which eye the pause menu's frozen background (`RI+0x430`) shows; both halves had one (the left; see "The pause menu's background"). The composition uses Northlight's own calls, so little of it can be shared; the halves come from `src/stereo_common/output.h`.

## Blurred panels: each eye its own background

**The fault** (seen by the user in 0.2.0, both eyes' screenshots: the picture inside a blurred panel is the left eye's in both). The page
is painted once per update, with the picture behind it at hand as a texture (HUD call 0x223aa00: slot 0 of the UI, 0x24bf200, gets the
shown eye's picture; slot 2 paints; slot 3 composites) [static]. A panel with a blur bakes that picture into the page.

**The fix** (`src/panels.cpp`). The library can't paint twice: its call empties a queue of frames (0x24bf810). What it hands to the
game's backend can be drawn twice: finished lists of drawing commands (0x24b47e0), which the backend only reads [static]. When the
page uses the picture behind it, those lists run a second time, into copies of every texture they draw into and with the right eye's
picture behind; the composite on the right eye's picture then finds these copies in the views. In between the backend's own fields
are put back (+0x20 to +0x5b: pipeline, stencil value, size, a pending resolve), so nothing takes a step twice: the constants come from the
arguments, and the map kept for a call is emptied at its end [static]. The shapes under the UI are drawn on the right eye's picture
before it serves as background, as the game does for the left.

The first paint with such a panel is seen while it happens, so its right eye is one update late. After 600 paints without one the copies
are given back and nothing runs twice. A page drawn with more than one sample, which the copies can't follow, ends it for the run with
a line in the log (as before: left eye's picture in both). `stereo.ui_panels = 0` is the old behaviour, live. `status` has `panels=`.

**Cost** [inferred, not measured here]: none without a panel. With one, the page's drawing again: 0.4 ms of 19.6 ms for the same thing in
Control Resonant at 3840x2160 (its notes); with half width also one more stretched picture.

**Tested** in the stand-in (`test/on3d_test.cpp`): panels right in each eye at full and half width, with a page that isn't repainted, drawn in
part, at another size, 3D off and on, and the panel gone; with the option off the same check fails. In the game: seen in the lab (LAB.md, "The user's setup, r12 to r17").

## Markers: HUD elements at the depth of what they stand for

**The fault** (0.2.0, both eyes' screenshots): icons on a newspaper lie at the screen while the paper is 4.6 to 6.2 % in front of it, so they
sit inside it. The page is one flat picture for both eyes.

**The rule** (`src/markers_logic.h`): what the page puts right on a place in the world gets that place's disparity, 1 % nearer; behind
something it lies just before that. Everything else stays at the screen. Being near a place isn't enough, since the game projects places
all the time, also behind menus. Right on it means: an element's middle or origin within 0.13 % of the width (on the 4K page evidence's icons lie 0.07 % beside their places), or a prompt's lower left corner; and what is drawn
right after it and touches it (the words, gaps up to 1.2 %; blank and full-page pieces between them don't count). A place is known once per pair, so the second eye finds it by position. The page's measures are from its style sheet [static].

- **Places.** One function projects them all, 0x1dce4a0, with the camera at 0x396ee30 [static]. `src/places.cpp` listens.
- **The circle** has no place. It takes the depth the left eye saw under its middle, and glides from one surface to the next in about 0.1 s.
  Where it is: the game cursor's own fields, after 0x1a2bfe0 [static].
- **The text over evidence** (0x19d93d0 places it: projects the evidence, writes the origin through 0x4581d0 [static]) is one flat piece at the
  evidence's depth, or before the nearest thing its box covers. It is there at once and doesn't slide. What it blurs is taken from where the
  box lies in each eye: the readings of the picture behind the page that end up in it get a moved copy.

**How** (`src/markers.cpp`, on top of the blurred panels' second run). The library batches rectangles, letters and pictures into one draw with
one transform, their vertices already in page coordinates [static, inferred]. So the draw's triangles are split into pieces that hang
together, and it is issued as runs of indices with a transform for each. To read vertices, the backend's maps (0x24b9c40, 0x24b9770) return memory
of ours, copied over at the unmap. While something moves, the page has to be painted whole: the library's own "all of the view has
changed" (cohtml 0x49cce0) before it collects changes (0x4945d0), and the packet's byte 0x8c [static]. It ends a second after the last marker.
Only in updates with a pair; without a marker nothing runs twice.

Options, live: `stereo.ui_markers`, `stereo.ui_circle`. `stereo.ui_dump = 1` writes a paint's pieces and places to the log; the first three with
the circle and the first three with the text are written unasked. `status`: `markers=`.

**Tested**: `test/markers_test.cpp`, and in the stand-in game a batched page with icon, text box, circle and hints, each in its place in both
eyes, with the options off as the failing case. In the game: seen in the lab (LAB.md, "The user's setup, r12 to r17"); the library's draws look as inferred. **The text over evidence never came up there.**

## Held views, the map and the case board

**The fault** (screenshots of 0.2.0): in the case board a clue at the lower edge lies 7.0 % in front of the screen, the board 1.8 %. The limiter didn't see
the clue: it covers 4.2 % of the picture, and near was what 5 % of it is nearer than. And 7.0 is under play's 7.5 anyway.

**What is shown** (`src/closeup.cpp`), the first that fits:

| | known by | limit | near is |
|---|---|---|---|
| map, case board | the panning camera's update runs, 0x1ada170 [static], and the picture's camera isn't the player's | `max_crossed` (3 %), quick | what 0.3 % of the picture is nearer than |
| cutscene | a timeline has the camera | `max_crossed`, quick | 5 % |
| something held | the game's cursor is out, or the picture's camera is over 0.35 m from the player's (0x18b3d90 writes that one, also while another is shown [static]) for 0.1 s | `max_crossed_held` (5 %), quick | 2 % |
| play | the rest | 2.5 times `max_crossed`, slow | 5 % |

**The board lies 0.15 % behind the screen** (`src/flat.h`). It is kept as a plane in the world, found as the depth most of the picture is at,
and the screen distance follows from the camera in each update: zooming and panning are followed exactly, not a few readings late. Boards seen before are
known at once when the view comes back. In such a view the limit only ever tightens, so a clue taken, carried and put down changes the depth
once. Entering, leaving and going from one board to the other count as cuts. With the board at the screen the clue of the screenshots would
still have 5.2 %; the limit takes it to 3.

Held things keep the user's screen distance: the text beside them ("Items") is at the screen and has to stay readable.

The depth reading now has 32 rows (18 before), the most the shared code does, so that the lowest is 1.6 % above the edge.

**Tested**: `test/flat_test.cpp`; `test/closeup_test.cpp` with a clue of 4 % at the lower edge (fails with near at 5 %), carrying, zooming, leaving, both signs of
a held view. In the game: seen in the lab (LAB.md, "The user's setup, r12 to r17"). Aiming doesn't count as held.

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
5. **Superseded by [raytracing.md](raytracing.md)**, which skips the second build whole instead. Was: Ray tracing with the scheme above (first with the `noclusters` option, if that works). Then path tracing with RR. Frame generation last.

## Corrections to the feasibility note

- 0x12bb580 is the setViewToWorld of the larger `rend::View` (it writes up to +0x768). **Never call it on an `m::View`** (0x2e0 bytes): it would write past the end. 0x12bb1d0 stays inside. Overlap calls neither: it uses
  `stereo_common/view.h`.
- 0x223bbe0 isn't the start of the frame's setup: it only takes GPU captures.
- The 24-byte signatures there are not unique (0x223b870's matches 138 places). Use those in `src/engine.cpp`: each matches once in `.text`.

## Effects that only the first render draws

Seen in r17 (and r14 in hindsight): the wavering distortion and the glow around a lamp are missing from the second render. All below is static, from disassembly. Three causes, the ones met in Control and CONTROL Resonant.
Which of them makes the distortion and which the glow is [inference]: the lists carry distortion and particles, the flares the glow.

**1. Command lists that a render empties.** `rend::GfxGraphEngine` (pointer at 0x3927248, also `RI+0xd8`) holds lists {pointer, u32 count, u32 capacity} of commands, filled by the game's messages:

| List | Holds | Filled by | Emptied by |
|---|---|---|---|
| +0x28 | all commands | 0x23b2dc0, 0x23b2ea0, 0x23b2f80, 0x23b3020 | 0x2348390, the declaration (from 0x225ab60) |
| +0x38 | those that draw into a render pass | 0x23b2dc0, 0x23b2ea0 | 0x23480f0, the recording (from 0x2234670 and its job twin 0x2252020) |
| +0x48 | particle draws | 0x23b2c80, 0x23b2d20 | 0x23480f0 |

Recording also adds to each particle draw's handle count (+0x938). The commands themselves are freed by frame number later (0x234b0a0), not in the render. The list at +0x68 (material changes) is stamped with the frame number and gives the same result twice.
*Fix:* `Effects` saves counts and pointers before the first render and puts them back before the second, after the jobs are joined, if the lists are empty and where they were. Commands that only carry a lasting texture a step on (dispatch, swap, draw on top) are left out
the second time (`stereo.effects_once`), or an effect would run at double speed. That filter is Aberrant's. What it can't read (shader-name kinds 6 and 7, resource type 3) counts as belonging to this render, so the step is repeated.

*Particle draws keep a list of their own* (command +0x330: {batch table, first entry, count, ...}), which the recording fills (0x22cab70, 0x22c6ec0, 0x22c7410) and the declaration's pass walks (0x2340a90, 0x2393310). Entries come from a per-thread scratch allocator (0x2392ed0), and only the command's destructor empties
the list (0x2340e60). Repeated without emptying it, the second eye's pass walks the first eye's entries, whose memory is in use again: **the crash of r21** (12 entries, the 7th garbage: 6 new ones and the first of 6 old ones). *Fix, since 0.1.4, live in overlap-sync r1 (the scene passed three times):* before the second render the list is emptied as the engine does it (three zeros and 0x1356a30, as in 0x22d0926).
[static, r21's registers; the model in `test/effects_test.cpp` fails without it; not run in the game]

**2. A history reset because both renders have the same frame number.** The flare pass (0x2364b10) keeps a ring of brightness samples per flare and empties it unless the flare was last seen in the update before (+0x8c against 0x39271d4). In the second render it was last seen in
*this* update: ring empty, brightness 0. *Fix:* the second render starts from the state the first one started from.

**3. A query polled just after it was drawn.** The render polls each occlusion query (inlined in 0x2258680, at 0x2258b60) and draws it at the end (0x22d08f0). The second render polls what the first has just drawn, whose begin hasn't run: 0 pixels, and the slot is given back. *Fix:*
a query is drawn by one render per update. When both eyes have it they take turns, and both flares use the result of the eye that saw more of the light in the last 16 updates, so a light that one eye can't see still has its flare, in both (Aberrant's rule). Aberrant hooks the poll for it, which is inlined here; instead,
what the first render draws is counted as drawn (query +0) only after the second one's poll. Cost: a light that disappears keeps its flare one update longer.

**4. Videos that take their step in the render.** 0x2259c80 calls 0x21c18f0 for the videos on screens in the world (location 1; the HUD's come later, from 0x223aa00). Those timed by Bink's own clock don't mind a second call, but those the game times itself (flag 8, 0x21c2c00; seeking, state 5) add the frame time
at each call and would play at double speed. *Fix:* the second render of an update skips the call; the picture is a texture that stays. The render's frame time (0x3927228) is set outside the world render (0x2268550), so nothing else that uses it sees a wrong step.

**Everything else that is used up once.** Searched: each list whose count the world render's call tree (2577 functions) clears, about 160 functions; each comparison with the frame numbers; the virtual calls on the engine's objects. The rest is built and used within one render, or already in the
table above. The search missed 0x2348390 (it clears the count through another register; found by reading), so it is **not proof** that nothing is left. Not looked at: the ray-tracing paths, off with 3D.

`test/effects_test.cpp` runs the real `effects.cpp` against a model of them, and shows each fault without the fix. The step filter's layouts come from the commands' execute functions; the test checks our reading of them, not the game.

## The close-up limit

Built in `src/closeup.cpp`, on from stage c, `stereo.max_crossed` percent of the width (default 3, 0 = off). [static; stand-in test `test/closeup_test.cpp`; in the game: seen in the lab (LAB.md, "The user's setup, r12 to r17")]
It lowers the separation of the whole picture when something comes too far out of the screen: quickly in cutscenes, slowly and 2.5 times looser in play. It needs two things from the game.

**Near depth.** The graph keeps last frame's linear depth under the name "lineardepthcopy" (FNV-1a 0xca970354dafdca24, declared at 0x225d43a, read back as "previouslineardepth"). In the kept list (0x3ae3a70 {pointer, u32 count}, the one `pair.h` swaps) entries are 0x70 bytes: +0 name hash,
+0x54 kind (0 = texture), +0x60 pooled texture, whose first word is the d3d texture. The engine has the same lookup itself (0x12ee3b0). In a d3d texture: width +0, height +4, flags +0x28, "no barriers" +0x50, ID3D12Resource +0x70 (0x20388d0, 0x203b7d0); the resource state is at +0x18 of the block that +0x40 points to, or
without one of the block at +0x30 (0x204b5ef). At Present the list is the shown eye's; `stereo_common/rows` copies 18 rows of it without waiting, ten times a second, and in every update while a new shot has no reading. The nearest 5 % count. It refuses another size than the render's or another format than R16 or R32
float; the log then says "no depth reading" and nothing is limited. That the values are metres is [inference], from the name and from Control.

**Cutscene signal.** `coregame::timelinecamera::update_cameras` (0x1e18ca0) runs for each player camera and blends the cameras that timelines have put on it. First argument: {inputs, outputs, active cameras, ?, index}; `active cameras + index * 0x10` = {pointer, u32 count}. **Count > 0 within the last 250 ms: a cutscene.**
Its neighbour `applyTimelineCameras` (0x1ae0cf0) sees only start and end marks. Unknown until a run: whether ordinary conversations use a timeline camera, and whether something in play does.

**Then**: before the pair, `Limiter::update` with the view's m00, position and direction and the engine's cut flag (0x38a4962, set before the world render) gives the separation for both eyes; a step (`snapped()`) starts both eyes' histories over, through `Pair::run`'s `fresh`.

## Frame generation

[static; `test/closeup_test.cpp` for the hook; not run in the game] Every setting reaches the renderer through 0x22368e0 (RI, settings, flags), which copies them to `RI+0x5d0`. DLSS's frame generation (+0x80) goes to 0x3b6ff40, or 0 if DLSS-G isn't available, and in the frame (0x2259c80, 0x2060130) to Streamline's
switch 0x377f2c8. FSR's (+0x84) is compared with 1 in the world render (0x226746a).

**What the refusal reads**, each traced from the setting to the variable [static], and compared with r18's settings file and its `flags` lines [live, one state only: everything off, DLSS on]:

| Setting (name from the writer of `renderer.ini`, 0x12c38e0) | In the settings | `RI+` | Read by the mod | Written at |
|---|---|---|---|---|
| m_ePTQuality | +0x60 | 0x630 | 0x38a494e | 0x22368e0 (0x3ae3d30), 0x2268550 |
| m_eRT...: any of them, or path tracing | +0x48.. | 0x618.. | 0x38a494f | 0x2268550 |
| m_DLSSRR | +0x7c, u8 | 0x64c | 0x377f29f: only with DLSS ready and ray or path tracing on | 0x22368e0 (0x3b6ff44), 0x2268550, 0x223b870 |
| m_eSSAAMethod, 2 = DLSS, 3 = FSR | +0x68 | 0x638 | 0x38a6fa8, 0 if the upscaler failed | 0x2237393 (0x38a6fa4), 0x22674b5 |
| m_eDLSSFGMode | +0x80 | 0x650 | itself, 0x3b6ff40, 0x377f2c8 | 0x2237588, 0x2061968 |
| m_eFSRFGMode | +0x84 | 0x654 | itself | |

**7db69d1 took +0x74 for FSR's frame generation; that is m_eHdrQuality.** With HDR on in the settings, as in r18 and with most HDR displays, it refused 3D in every update, and in sbs it would have switched HDR off. (The swapchain's flag at +0x4e is HDR's too.) The test used the same constant, so it passed.
Since 0.1.2 the refusal is `src/refusal.cpp`, the log line has every value it read, and `test/on3d_test.cpp` runs the whole mod with r18's settings in a stand-in that uses literal offsets: with the old offset it fails.

- **hsbs**: no 3D while either is on; the game's own full picture, no window tag. Read from the settings, so from the first frame (up to 2429920: DLSS's only, a frame late).
- **sbs**: the back buffer is twice as wide for the whole run, so frame generation has no picture it could use. `src/framegen.cpp` hooks 0x22368e0 and passes a copy of the settings with both at 0: at launch and when it is switched on later. One log line. The game's menu may go on showing it as on. Without the hook, sbs falls back to hsbs.
- Not covered: what a driver adds after present (NVIDIA Smooth Motion). Where DLSS-G isn't available the game puts FSR's swapchain around the real one even with frame generation off (0x204bd30); whether that one takes a wider buffer is unknown. With DLSS-G available it doesn't.

## Frame generation for both eyes

`src/fg.{h,cpp}`, `stereo.frame_gen`, **off by default until it has passed in the game**. After Aberrant's (`mods/resonant/src/fg.cpp` on `wip/aberrant-fg-pt`): the game's own DLSS frame generation, one Streamline
viewport per eye, each owning half of the back buffer. Status 2026-12-30: written, passes in the stand-in (`test/on3d_test.cpp`), **never run in the game**. Half side by side and stage e or f only; FSR's stays refused; `output = sbs` keeps both off as before.

**The game's side** [static, disassembly and decompiled code of the exe]:

| What | Where |
|---|---|
| Tags depth (type 0), motion (1) and the picture without HUD (2), in every world render | 0x205f2e0 (d3d texture, format), called by the graph's pass 0x223cb10. `slSetTag` (import 0x2615308): viewport, tags, count, list. No frame token |
| The copies for it, `{d3d texture*, w, h, ...}`, made where null or of another size | 0x377f2d8 without HUD, 0x377f2e8 depth, 0x377f2f0 motion, 0x377f2f8 distortion (tag 50, made and tagged in the graph's pass 0x223d930): one set per eye here, swapped around the right eye's render |
| **What is tagged as the picture without HUD** | 0x377f2e0, in the back buffer's format. The **end of the frame** (0x2239730) draws it from 0x377f2d8, once per update |
| Options, once per present | 0x2062590: state (pointer 0x3bb31b8), then options (0x3bb31d0), viewport handle 0x377f230. Both pointers are null until its first call. Structures of version 3: no dynamic mode |
| Nothing generated for an update without a world | the token of the last tagged frame (0x377f290) against the current one (0x377f268) |
| How many | 0x3b6ff40 from the settings, 0x377f2c8 in the frame; the smaller of that and what Streamline allows |
| Freeing a copy | 0x11cd9f0 (pointer to the pointer) |

**The one difference from Aberrant**: the end draws the tagged picture once, so swapping it with the rest would leave the right eye's never drawn. Instead both eyes' 0x377f2d8 go side by side into a texture of the pool, the end converts that,
and both viewports tag the result, each with its half's rectangle. NVIDIA's guide (2.7.30) asks for the same extent as the back buffer's, and the shipped `sl.dlss_g.dll` says it ignores a picture without HUD that doesn't match [strings].

**What each picture gets**: two eyes: the game's options for both viewports, in the same present; if Streamline refuses one, both are switched off before that present, and 3D is ruled out until `stereo.frame_gen` or `stereo.mode` is set again. One picture in both halves (menu, video, loading): off, the second viewport
keeps its memory. The game's own picture: its own frame generation as without the mod, the half's rectangle taken back, the second viewport off and its memory given back; the same when it is switched off in the game's settings. The second eye's copies are let go then too.

**Another thread**: with frame generation Streamline presents on a thread of its own while the game goes on. The close-up limit's depth reading looked through the game's texture list in that call; it now runs on the renderer's thread after the game's present.

**Another queue** (r12, 2026-12-31, live): with frame generation on, a third to a half of the depth readings were empty ("near 1000000 m" in 110 of 309 status lines; off for 30 s: 0 of 14; on again: 8 of 14; two runs without frame generation: 0 of 583). The copy went to the queue the swap chain was made with, which is then Streamline's own; it runs when that one gets to it, often after the game has cleared the texture for the next update (inferred). So in play the close-up limit never saw a near thing "without a break" and stayed off, in held views it swayed, and the circle fell behind the map. The copy now goes to the game's own direct queue, right behind the update: `*(0x38a6ce0) + 0x10` (static: 0x2047d40 returns that object for queue type 0, 1 and 2 are compute and copy; 0x2047d00 and 0x2047cc0 call Signal and Wait on +0x10).

**The circle on a board**: its depth came from a reading one or two updates old and was then eased, so zooming left it up to 1.2 % off the board for about 8 presented pictures (r12, measured). On a board the reading is now moved along by the board's distance, which is exact in every update, and the circle never lies deeper than the board.

**Quiver's "dynamic"** (`dlss.fg.frames = Dynamic`, `DXVK_NVAPI_DRS_NGX_DLSSG_MODE=dynamic`): with the game's own files it does nothing. That is driver setting 0x10308298 (NVIDIA's `NvApiDriverSettings.h`). The id is in none of `sl.interposer`, `sl.common`, `sl.dlss_g` (2.7.0),
`nvngx_dlssg` (310.1) or the driver's `_nvngx.dll` (620.85.02) [searched for the constant], and 2.7.0 knows only the modes off, on and auto [strings]. So the game's own setting decides: 2x, 3x or 4x. A **fixed** number from Quiver would act: `sl.dlss_g` reads 0x104d6667, the multi-frame count, for both viewports alike.
This is static reading; the log names the files really loaded ("frame generation: sl.dlss_g.dll: ..."), and `lab call fg` the count that is shown. Newer files put in the game's place would change the answer.

**Tested in the stand-in**, a game with the code above and a Streamline that keeps tags and options per viewport: both eyes generated from their own depth, motion and picture without HUD, each in its half, 2x and 4x; menus; another size; 3D off and on; the stage lowered; the option off and on; the game's setting off in the world
and in a menu; one eye refused; no texture for the composition; the start with everything on (flat logos, then 3D by itself); the depth reading on the right thread. Leaving out the composition, the swap, the rectangle or the menu's "off" each makes it fail.

**Open, only the game can tell**: whether 2.7.0 takes two viewports at all (one string in it says "supports just one viewport so only one swap-chain can be used"; the log prints the number it gives); whether an empty rectangle takes the half back; the pause at the first switch (1.1 s in Aberrant); the real gain, with the processor as the limit.
Lab: `lab/fg`, LAB.md.

## The pause menu's background

**How the game makes it** [static, the HUD call 0x223aa00; that the world stops: seen live for menus in general (LAB.md), for the pause menu inferred from its flat picture]: while the menu is open no world is rendered. Three fields of the renderer carry its background:
`RI+0x428` (u8) "take one", `+0x429` (u8) "show it", `+0x430` the texture ("Pause Menu Screenshot"). They are set by two of the renderer's commands (0x23a7ce0, 0x23a7c50); which system sends them wasn't looked up.
The HUD call copies the finished picture when asked, or when there is nothing to show or it has another size or format than the update's picture. It is taken after the shapes under the UI and before the UI. In every update with "show" it is drawn over the
whole picture, before the page gets that as its backdrop. With neither flag it is let go. Both draws are the plain program `copy.rfx`, not blurred or darkened: that is the page's doing. With HDR the copy is divided by 0x375016c and drawn times 0x375578c, two numbers from the settings (+0x658, +0x65c).

**Why it was flat**: the finished picture is the eye rendered last, the left one, and an update without a world has no second picture.

**Now** (`src/pause.cpp`, `stereo.ui_pause`): at the moment of the game's copy, the right eye's picture of the same pair is copied too. While the game shows its own, the update gets a right picture from the pool with that copy in it; HUD, panels and composition then work as in any update with two eyes, so the panels blur each eye's own.
Markers stay off, the menu is flat. If the world does render behind the menu, the right eye gets the still picture as well. Same factor with HDR. The game's textures are only read.

**When ours goes**: when the game's does, or is another texture; a new one is asked for; output size, format, render size or upscaler changed (the game keeps its own after a new DLSS mode, so the background is flat from then until the next pause); 3D or the option off. Then one picture for both, as before.

**Tested in the stand-in**: all of that, HDR with the brightness changed in the menu, half width, panels over it, a background taken without a pair, one that comes up without being asked for after a load. With the option off the test sees the old fault.

**In the game** (LAB.md, "The user's setup, r12 to r17"): the request comes in an update with a pair, and the flags stay up in the menus behind the pause menu. Open: which other screens use them. The log says for each background "each eye its own" or "one picture for both", and `pause=` in the state counts them.

## "Stall" while the window isn't in front

The game doesn't present while it has no focus (the user confirms it). `src/core/present.cpp` writes that as a stall after 5 s; Overlap now writes before it that the window isn't
in front and that this is no fault.
