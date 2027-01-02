# Moving the player in CONTROL Resonant (lab only)

`src/nav.cpp`. The verbs exist only with a lab channel (`QUIVER_LAB`); without one nothing is hooked. Addresses are RVAs in
`CONTROLResonant.exe`, build 27132321. Tags: [S] disassembly, [Str] string, [H] a name proved by its hash (below), [G] guess.
**Run in the game once (r34, 2027-01-02): works, in 2D and 3D; `travel ID` not tried.**

```sh
quiver lab where I                          # place, facing, camera, jumping, streaming
quiver lab teleport I X Y Z [YAW [PITCH]]   # anywhere in the loaded world; answers when streaming is done
quiver lab call I teleport back             # where the last move started
quiver lab call I jump list [PART]          # the designers' jump points in the loaded world
quiver lab call I jump NAME                 # or the only one with that in its name
quiver lab call I travel list               # fast travel points and the jump point each leads to
quiver lab call I travel ID                 # the game's fast travel, with its loading; answers at once
```

Metres, Y up, yaw 0 faces +Z and 90 faces +X, as in docs/navigation.md [G: carried over from Control; `where` shows both the
player's facing and the camera's, so the first run settles it]. The camera is known only while 3D or the trace is on. Then
`quiver lab turn I YAW [PITCH]` should work too: it reads `camera.yaw` and `camera.pitch` and moves the mouse. A `teleport` with a
pitch asks for the same. Places by name go into the `locations.txt` of the game's fixture folder, once there are any.

## How the game does it

The engine is an entity component system now. Its systems carry their whole signature in a string (`ecs::system::getName<...>`)
[Str], and components and environments are looked up by the 32-bit FNV-1a of their type name: `coregame::component::Teleported`
is 0xc55ae319, `coregame::env::PendingJumpPoint` 0x481fcb8, `coregame::global::FixedUpdateState` 0x7c05fac7 [H]. So a function
that uses one can be found, and what it takes is known.

| what | RVA | how sure |
|---|---|---|
| `coregame::jumppoint::applyPendingJumpPointVariable`, the system that carries out a jump (11 arguments, in the order of its signature) | `0x1ae99f0` | high [S][Str] |
| jump by name with a stop until streaming is done `(string_view*, PendingJumpPoint*, FixedUpdateState*, flags)` | `0x1ae9580` | high [S], the Lua function `nl_game_jump_to` (`0x1a9c5e0`) calls it |
| jump to a transform `(transform*, PendingJumpPoint*)`; the game's level transitions use it | `0x1ae9520` | high [S] |
| the player query: first chunk `(query, out)`, next chunk `(out, world, iterator)` | `0x1aee810`, `0x1aeeca0` | high [S] |
| the jump point query, the same way | `0x1aeea80`, `0x1aef010` | high [S] |
| `heron::fast_travel::handle_request` | `0x267b9d0` | high [S][Str] |
| travel point by id, and its data (the jump point's name at +8) | `0x275e780`, `0x1e187f0` | high [S]: 24-byte entries {id, zone, ...} at +0x10 and their number (u32) at +0x18, as the function that empties the list (`0x275fae0`) and the handler use them; every id is also checked with the game's own lookup |

- **`PendingJumpPoint`** [S]: at +0 either a transform or a name, +0x50 which (1 transform, 0 name), +0x70 there is one, +0x80 how
  long the picture takes to come back, +0x88 how the wait looks, +0x89 waiting for streaming. A transform is a quaternion, then
  x, y, z and the scale.
- **Nobody falls** [S]: with the wait on, bit 0 of `FixedUpdateState` +0x18 is set, and cleared when the engine's own streaming test
  (`0x1bcf790`; it covers entity batches, meshes, hierarchy LODs and physics [Str]) says that it is done. Only the jump by name turns the wait
  on. So the mod asks for a jump by name first and then puts the transform in the name's place, in the same update.
- **What streams in follows the player** [Str]: `streaming::updateStreamingPositions` reads the active avatar's world transform,
  which the jump writes. So any place in the loaded world should do, not only jump points.
- **The camera** [Str][S]: the jump marks the player `Teleported` and `AlignPlayerCamera`; the tail camera has systems for both.
- A jump by name finds only points that are loaded. The mod looks them up first: the game would go on trying for ever.
- **Fast travel** [S]: `FastTravelRequest` is {id at +0, wanted at +8}. The handler posts a level transition to the point's jump point,
  through an autosave when there is a header to save.

The mod does its work inside the jump system's own call, on the thread the game runs it on. The system's signature declares write
access to everything the mod changes, so the scheduler keeps others away.

**Not used, but there** [S]: the game's scripts are Luau, with 190 functions of the engine's (`nl_teleport`, `nl_player`,
`nl_query_with_tags`, `nl_bundle_load`, `nl_game_restart_checkpoint`...), registered at `0x1a9dc60`. Running scripts of our own would
give the lab nearly everything else.

## Checked

- `test/run` cases `nav` and `nav-off`: the stand-in has the game's first bytes at each address, continued by ours. It checks
  the calls, the walk over chunks, the wait, the camera's angles and the answers; and that without a lab nothing is patched. It can't check that the
  reading of the game is right.

## First start in the game (r34, 2027-01-02) [M]

On a lab copy of a save, one place above ground and one below:
- `where` follows the player: 1.2 s of walking changed it by 7 m. Yaw is as in Control: facing 90 is +X, and the camera's yaw agrees with the player's facing after walking.
- `teleport` 7 m away and `teleport back`: on the spot to the centimetre, answers in 0.3 s (2D).
- `jump NAME` to a loaded point some 325 m away: there, on the floor, the surroundings complete in the first picture; the camera turned behind the player within 3 s.
- `teleport back` over the same 325 m in 3D: whole in both halves, nobody fell. `streaming` was true right after and false 3 s later, so the answer can come before streaming is done.
- `jump list` gives the loaded points; `travel list` gives ids, in its first rows without a jump point. `travel ID` wasn't tried: it changes the level and may save.
- The facing isn't kept by the camera at once after a teleport; look again after 3 s.
