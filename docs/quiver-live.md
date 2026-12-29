# Quiver: live options and the stereo tag

> **Status:** built, not run in the game. "SDK" is read in `third_party/quiver_mod.h` (3.1), "code" in this repository. What
> quiverd does is the Quiver session's description (2026-12-29); its source wasn't available here.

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

## Lab check (not run)

For a newly made `control` on the new Quiver version, on the machine that has it. No other game running, the usual reservations.

1. `quiver lab create gog:2049187585 --name control --display 1920x1080@60`, then `quiver lab fixture install control game-start` and
   `chmod -R u+w` on the prefix's `Documents/My Games/Control/Saves`. A legal prompt is the user's: stop there.
2. Mod folder: `tools/lab/moddir OUT stereo.mode=sbs stereo.output=hsbs fg.enabled=1`; `tools/lab/continue control --mod OUT`.

**Options**

3. threshold.log has three `quiver SDK: options applied live:` lines: 1 + 11 + 10 ids. The run's `sdk.json` or `bridge.log` shows what the lab
   received, if it records options.
4. Find out whether this version can send an option `set` to a lab instance (`quiver lab --help`, `quiver lab set --help`). `quiver lab set
   control install:threshold.ini:...` edits the file and does **not** test the SDK. If it can't, steps 5 and 6 wait for a real session, with the user's agreement:
   `quiver mods gog:2049187585 options set --live-only threshold dlss.render_scale=performance` (not saved).
5. In the world: `dlss.render_scale` to `performance`, `quality`, `game`. Each time the log says `config set by quiver: dlss.render_scale = ...`, then
   `render_scale: ...`; `quiver lab metrics control` shows `res.internal` 960x540, 1280x720, and the starting size again; Quiver says applied live, not
   "from the next start".
6. The same way `fg.active` 0 and 1 (`fg.state` off, on), `stereo.separation` 0 and 32.5 (screenshots: the halves equal, then different), and
   `stereo.mode` off and sbs. `game.skip_intro` must still say "from the next start".
7. Start again with `stereo.output=none fg.enabled=0`: only `dlss.render_scale` is announced, and the others say "from the next start". Lab verb
   `option stereo.mode sbs`: a normal picture, `stereo status` `"packed":false`; with `stereo.output=auto`, also the log line `takes effect at the next launch`.

**Tag** (needs Hyprland: an instance with `--display 1920x1080@60+hyprland`, name `control-hypr`; prepare it as in step 1)

8. First establish whether quiverd tags lab windows at all: start with `stereo.hyprland_tag=0` and `stereo.output=hsbs`, and read `quiver lab exec
   control-hypr -- hyprctl clients -j` (`tags`). If there is no tag, the shared cases need a real session under Hyprland; steps 9 to 11 then test ours alone.
9. `stereo.mode=sbs stereo.output=hsbs`, `hyprland_tag=1`: exactly one `stereo-hsbs`, within two seconds of the window; note when it appears and
   whether the log's `hyprland: ... tag stereo-hsbs -> ok` comes before or after quiverd's.
10. Edit `[stereo]output` to `none`: no `stereo-...` tag after two seconds, still none after ten; log `quiver SDK: stereo layout mono`. Back to
    `hsbs`: one tag again and still there after ten seconds. Repeat five times quickly, ending on `none`: no tag left.
11. `[stereo]mode` to `off` with `output = hsbs`: the tag stays and both halves are the same. `output` to `sbs`: `takes effect at the next launch`,
    and tag and layout stay `hsbs`.
12. A quiverd restart is the user's to agree to: then `output` to `none` must still leave no tag.
