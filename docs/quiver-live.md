# Quiver: live options and the stereo tag

> **Status:** the SDK half is tested outside the game (`test/quiver_set/run`, 2026-12-29); the announcement, the layout and our window tag are checked in the game in the lab (runs r82 to r84, 2026-12-29). An option change coming from Quiver itself has not reached a running game yet (part 3). "SDK"
> is read in `third_party/quiver_mod.h` (3.1), "code" in this repository. What quiverd and the lab do is the Quiver session's
> description (2026-12-29), not checked in its source.

## Options announced over the SDK

Quiver (r2774) sends a change to a running game only for options the mod announced: `{"t":"options","ids":[...]}`. The SDK
call is `quiver_handle_option` (SDK: up to 128 ids; the whole list is sent again after a reconnect, and only if Quiver
granted the `options` capability). `quiver_live({...})` in `src/core/quiver.cpp` wraps it and logs the list. The values arrive in
`on_values` -> `cfg_set` -> the feature's `cfg_listen`, as from threshold.ini.

Each feature announces its options at the end of its start, only if its hooks are in place (code):

| announced | when |
|---|---|
| `dlss.render_scale` | the engine functions for a live change match their signatures |
| `fg.active`, `count`, `count_min`, `count_max`, `target_hz`, `fps_limit`, `auto_cap`, `reflex`, `hudless`, `pace`, `camera` | the game started with `fg.enabled` |
| `stereo.mode`, `separation`, `convergence`, `max_crossed`, `swap_eyes`, `ui_markers`, `ui_reticle`, `ui_pause`, `per_eye`, `dlss_per_eye` | the game started with a side-by-side output |

Together these are exactly the 22 `apply = "live"` entries of `dist/quiver-options.toml`. Differences from the schema, which can't
express a condition:

- Without frame generation, or without a side-by-side output, at the start, the schema still says "live" for those groups. Nothing
  would change in the game, so they aren't announced and count as "from the next start".
- `stereo.mode` could seem live after a start without a side-by-side output: with `output = auto` it switched the output to `full`
  while the swapchain stayed normal, and reported and tagged `sbs` for a picture that wasn't (code). Now the output keeps what it started
  with; only `hsbs` can go to `none` and back.
- `stereo.hyprland_tag` is `restart` in the schema although the code also follows it live. Left so, and not announced.

## Who tags the window

Under Hyprland the game's window needs the tag `stereo-sbs` or `stereo-hsbs`. Threshold sets it (`stereo.hyprland_tag`, `core/hyprland.cpp`,
checked every second), and quiverd (r2774) sets the same one from the layout the mod reports, unless the window already has a
`stereo-...` tag it didn't set.

- **No double tag.** Hyprland keeps tags in a set; adding one twice does nothing, removing a missing one does nothing (its
  `TagKeeper.cpp`).
- **3D output goes away (`hsbs` -> `none`).** Our tag and the reported layout change in the same call (`update_tag`). Ours comes off within
  about a second, whoever set it first; quiverd also removes it if it counts it as its own. If quiverd's removal lands after a quick return
  to `hsbs`, our check puts the tag back within a second. If Hyprland doesn't answer our removal, it is now repeated (before, the tag stayed).
- **3D switched off with a fixed `hsbs` or `sbs` output.** Both halves still show the picture, so layout and tag stay. That is right.
- **The output changes between `sbs` and `hsbs`.** Not before the next start (above), so tag and layout can't disagree with the picture.
- **quiverd restarts.** Our tag then isn't its own, and it leaves the window alone; we still remove it.
- **`hyprland_tag = 0`.** quiverd still tags the window at the start, so with r2774 this no longer keeps the window untagged.

**Recommendation: keep ours, set at once; quiverd is the backup.** Waiting a second or two for quiverd's tag would show the packed picture
flat for that time with an older Quiver or none, and would leave a tag nobody removes if quiverd restarts. Setting it at once has no
drawback found, as both sides use the same word.

## Checks

A lab can't send an option change over the SDK, and quiverd doesn't tag lab windows (the Quiver session). So there are three parts:

### 1. Outside the game: an option change as Quiver sends it (passed 2026-12-29)

`test/quiver_set/run` builds the real `core/quiver.cpp`, `core/config.cpp` and SDK into a small program that also plays Quiver's end of the pipe,
and runs it under Wine. Passed: the ids are announced, and again after a reconnect, as is the layout; one value and a batch of three reach the
listeners and are acknowledged with nothing refused; an unchanged value isn't applied twice. The SDK's own `quiver_mod_test.c` is a
stand-in mod for testing Quiver's side, so it doesn't reach our handler.

### 2. In the lab (passed 2026-12-29: `sbs` r82, `plain` r83, `tag` r84; Quiver r2774, laptop)

`GO=1 tools/lab/quiver-check ARM`, one start per arm, on a prepared `control` that is down and yours. It needs a Quiver whose
`runs/r<N>/sdk.json` lists each connection's `options`, `caps`, `stereo` and `refused`. It puts manifest, settings and saves back at the end.

| arm | start | checks |
|---|---|---|
| `sbs` | side-by-side, frame generation | all 22 ids, `refused` 0, layout `hsbs`; render scale, frame generation and 3D follow the `option` verb (the function the SDK's values end in) |
| `plain` | neither, nested Hyprland | only `dlss.render_scale`; 3D switched on reports `mono` and sets no tag |
| `tag` | `hsbs`, nested Hyprland | the window's tag equals `stereo` in sdk.json: at the start, after `none`, `hsbs`, a refused `sbs`, and quick changes |

For a new instance first: `quiver lab create gog:2049187585 --name control`, `quiver lab fixture install control game-start`, `chmod -R u+w` on the
prefix's `Documents/My Games/Control/Saves`. A legal prompt is the user's: stop there.

### 3. In a real session (not run; only with the user's agreement, about two minutes once in the world)

One start through Quiver, under Hyprland, in 3D, with the game's DLSS on and the performance display visible.

1. In Tweaks, note the DLSS resolution setting, then set it to Performance. Quiver should say it applied live, not "from the next start".
2. In the game, the internal resolution on the display should drop to half the output's width and height within a few seconds.
3. In a terminal: `hyprctl clients -j | grep -o 'stereo-[a-z]*'`. Exactly one line, `stereo-hsbs` or `stereo-sbs`.
4. Put the setting back.

Not covered by any of these: our tag and quiverd's coming off together when the output goes to `none`, and a quiverd restart (reasoned above).
