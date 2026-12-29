# DLSS Super Resolution in Control: models, presets and the Ray Reconstruction crash

All findings 2026-11-22, lab instance `control` (1920x1080, GE-Proton11-12, driver 620.70.06,
RTX 5070 Laptop). Static RE is in [`re/dlss.md`](../re/dlss.md).

## What the game does by itself

- It ships `nvngx_dlss.dll` **310.2.1** (export, file version). NGX loads it from the install
  folder (live: `nvngx.log`, "feature dlss snippet: …/Control/nvngx_dlss.dll version: 310.2.1").
- It asks for its preset itself (static, `re/dlss.md` 1.4): **CNN presets E/F** when
  `m_bDLSSLegacyModel` is true, **preset K** (DLSS 4 transformer) in all six modes when false.
  Live: Threshold logs the hints at feature creation, `preset hints (DLAA UQ Q B P UP): K K K K K K`
  with `m_bDLSSLegacyModel: false` (run r12).
- **The game's default is `m_bDLSSLegacyModel: true`** (live: the renderer.ini it writes on first run,
  and the user's own install). So out of the box Control runs the CNN model, not the transformer.

## The Ray Reconstruction crash (game bug, exposed by Proton)

`m_eDLSSQuality` is 0 off, 1 SR, **2 SR + Ray Reconstruction** (static, `re/dlss.md` 5). The game's
RR path is unfinished: both `doAntiAliasing` callers pass NULL normals and albedos (static). On
Windows the RR feature never gets created because the install has no `nvngx_dlssd.dll`, and the
game falls back to SR. Under Proton, NGX finds the driver's
`/usr/lib/nvidia/wine/nvngx_dlssd.dll` (310.9.0) as a fallback snippet (live: `nvngx.log`, "Found
dlssd driver fallback snippet"), RR is created, and the first in-world evaluation crashes:

| run | m_eDLSSQuality | legacy | mod | result |
|---|---|---|---|---|
| r8 | 2 | true | yes (no RR guard yet) | 0xC0000005 within 60 s of Continue |
| r9 | 2 | true | no | 0xC0000005 |
| r10 | 1 | true | no | in-world, alive |
| r11 | 2 | true | RR guard | alive, RR refused, SR created |
| r12 | 2 | false | RR guard | alive, preset K |

The user's real install has `m_eDLSSQuality: 2` (the game's own default where it finds RR; its menu's DLSS switch writes 0 and 1
only, live r66), so a real
session would hit this too. **Threshold applies 2 as 1** (`src/features/dlss.cpp`, a hook on the
renderer's "apply settings", renderer+0x1374b0) unless `[dlss] ray_reconstruction = 1`: plain Super Resolution with the game's own
ray-tracing filters. The game's menu and renderer.ini keep the 2. If that hook can't be made, or RR is tried anyway, its creation
is refused (`NVSDK_NGX_D3D12_CreateFeature`), as before.

Until this fix only the refusal existed. It keeps the game alive, but DLSS then runs after post-processing, on the tone-mapped
picture (LDR) instead of the scene (HDR). Removing the RR DLL gives HDR input, but the game leaves its ray-tracing filters off, and
surfaces speckle (re/dlss.md 1.6). Live, laptop lab, 1920x1080 output, same save, spot and camera; the input is from
threshold.log's `CreateFeature(SuperSampling=1)` line and the NGX overlay; "speckle" is the mean difference from a blurred
copy on one wall (0-255), about 0.9 being clean:

| run | build | RR DLL | render | `m_eDLSSQuality` | input | speckle |
|---|---|---|---|---|---|---|
| r62 | this fix, test commands added | found | 1920x1080, 1280x720 | 2 | HDR | 0.9, 0.9 |
| r62 | same | found | 1920x1080, 1280x720 | 1 | HDR | 0.9, 0.8 |
| r62 | same | found | 1920x1080, 1280x720 | 0 | (DLSS off) | 0.8, 0.7 |
| r62 | same | found | 2400x1350, fresh start | 2 | HDR | 0.9, picture normal |
| r62 | same, only the old refusal | found | 1920x1080, 1280x720 | 2 | **LDR** | 0.9, 0.9 |
| r61 | RR reported as unavailable | found | 1920x1080, 1280x720 | 2 | HDR | **2.6, 3.1** |
| r53 | no mod | `nvngx_dlssd=d` | 2400x1350 | 2 | HDR | **1.8** |
| r63 | this fix as shipped, stereo `hsbs` + 2x frame generation | found | 1280x720 per eye | 2 | HDR, both eyes | clean by eye |
| r64 | this fix as shipped | `nvngx_dlssd=d` | 1280x720 | 2 | HDR | 0.9 |

At normal sizes LDR input made no visible difference in matched stills (r62). Not compared in motion, in bright or high-contrast
scenes, or on an HDR display.

**Without the mod:** the Wine DLL override `nvngx_dlssd=d` also stops it. The disabled load order
covers NGX's full-path load of `/usr/lib/nvidia/wine/nvngx_dlssd.dll`, and NGX then reports
"Selected feature module (best choice) is disqualified. Feature is not available". The game takes the
same SR fallback, and the vanilla game with `m_eDLSSQuality: 2` stays up in-world (live, run r15,
`--no-mod`). Quiver ships it as the built-in fix `control-no-ray-reconstruction` (quiver
0.1.0.r696, `[launch] dll = { nvngx_dlssd = "d" }`), installed for the user's Control on 2026-11-22.
That fix alone
leaves the ray-tracing filters off (above); with Threshold they are on.

## Render resolution larger than the output (game writes it; Threshold clamps it)

The game has twice written an `m_iRenderResolution` in `renderer.ini` larger than its
`m_iOutputResolution`. Both cases were seen in the user's profile copies of the file; the trigger is
not known.
- **Laptop, 2026-11-23:** 4247x2389 at 1920x1080 (2.21x), written during the first launch on
  GE-Proton11-12-hypxr with full side-by-side. DLSS ran "DLAA" at 4247x2389 and VRAM filled
  (7.7/8.1 GB). The game showed a black world under the HUD and presents took over 5 s.
- **rayblaster, 2026-12-28:** 15360x4320 at 5120x1440 (3x), written by a short start at 21:22.
  On the next start both `CreateFeature(SuperSampling)` calls returned 0xbad00005, so DLSS was refused
  and frame generation got no input. The game rendered 66 MP and was killed for lack of memory 37 s in
  (kernel: anon-rss 21.8 GB plus 3.4 GB swap; VRAM peak 11.6 GB per Quiver).

It also keeps a size from another display: rayblaster's Steam file held render 5120x1440 with output 3840x1080 (2026-12-29).

What stays is what Control's own menu can set (`src/features/render_size.h`, used by the clamp and by "back on `game`" below):
anything up to the output, and above it only the menu's supersampling: the output times 1.25, 4/3 or 1.5, rounded, neither side
over 8192, and only if `m_ePostProcessQuality` isn't 1 (static, `addDLSSResolutionOptions`, re/dlss.md 5; 1.25x and 1.5x also live, r25).
At launch (DllMain, the same pass that sets the intro and DLSS-model keys), `rsettings.cpp` puts any other size that is above the output
on either axis back to the output size. It logs `renderer.ini: render resolution WxH is above the output WxH and not a size the menu
offers; set to WxH`. `[game] clamp_render_resolution = 0` turns this off. Host test: `tools/render-size-test.cpp`.

**Not told apart:** a leftover that is also a menu size for the new output. 5120x1440 at 3840x1080 is exactly 4/3, so
that Steam file's size stays, like a choice. Any `render_scale` other than `game` replaces it, as does a pick in the menu.

Verified live in lab run r17 (laptop `control`). The instance's file was set to 5760x3240 at 1920x1080.
Threshold logged the clamp, the file read 1920x1080 afterwards, and DLSS created its feature at
1920x1080 (the guard then acted on anything above the output; the exception for the menu's sizes is newer).

## DLSS mode (render resolution): `[dlss] render_scale`

Control stores no DLSS quality mode, only `m_iRenderResolution` next to `m_iOutputResolution` in
renderer.ini; `d3d::DLSS::resetDLSSFeature` derives the mode from the pair each frame (static,
`re/dlss.md` 1.3). Its menu lists, per output resolution, exactly what NGX's
`DLSSOptimalSettingsCallback` returns for each mode (static, `populateListsOfGoodRenderResolutions`
d3d 0x1ef40, read back by `getRenderResolutionForOutputResolution` 0x1f340).

`render_scale` = `game` (default) | `dlaa` | `quality` | `balanced` | `performance` | `ultra_performance`:
render = output x NGX's ratio (1, 2/3, 0.58, 1/2, 1/3), rounded to the nearest pixel, not to even
numbers: an exact match is what makes `resetDLSSFeature` pick the mode directly. Code:
`src/features/render_scale.cpp`.

- **At launch** (DllMain, before the clamp): the size is written into renderer.ini before the game reads it.
- **Live**: on the game thread, in a hook on the exported `GameWindow::dispatchPreRenderingBeginCalls`,
  through the game's own `setUserRendererSettings`, as its Graphics menu does (re/dlss.md 5.1). It runs when
  the option changes and when the output size changed (held for 0.5 s, at most 5 times in 30 s). This is
  what corrects a **borderless start on another display size**: `GameWindow`'s constructor (coregame
  0xab880) drops the file's pair there and sets render = output = the monitor (static; seen in r27, r29).
  If an export or signature doesn't match, the live part disables itself with a log line and the
  launch part still works.
- **Control's menu wins** until the option or the output size changes, launches included. The game itself sets
  Quality when Windowed is chosen in its menu with DLSS on (static, coregame 0x1c8ef0; seen in r29): that
  counts as a menu choice.
- **Back on `game`**, the player's own last choice returns: exact at the output size it was made for, else
  the same mode or ratio. A "DLAA+Supersampling" size comes back at the same output size; at another one it
  is capped at the output (DLAA). It is kept in `threshold-render-scale.ini` next to renderer.ini while a mode is in force; if that
  file can't be written, the size can't be restored after a restart (logged).
- **`game`** from the start: no hook, no edit.
- **DLSS off** (`m_eDLSSQuality` 0): it waits until DLSS is on.
- While the Galaxy message box is up at start the game thread doesn't run: a change applies once it is
  dismissed (r28).

Launch path, verified live, laptop lab `control` at 1920x1080 (`m_eDLSSQuality: 2`, RR refused), feature created
at the main menu; the game picked the intended NGX mode by exact match each time:

| run | render_scale | threshold.log |
|---|---|---|
| r19 | balanced | `upscaler "DLSS Balanced K", render 1114x626 -> 1920x1080` |
| r20 | quality | `"DLSS Quality K", render 1280x720 -> 1920x1080` |
| r21 | performance | `"DLSS Performance K", render 960x540 -> 1920x1080` |
| r22 | ultra_performance | `"DLSS Ultra Perf K", render 640x360 -> 1920x1080` |
| r23 | game | no renderer.ini line; stayed at r22's 640x360 |
| r24 | dlaa | `"DLSS DLAA K", render 1920x1080 -> 1920x1080` |

Live path, laptop lab `control`, sizes from `render_scale:` and `upscaler` lines in threshold.log and, in
the world, from the NGX overlay in screenshots:

| run | what | result |
|---|---|---|
| r25 | in the world, mono, 1920x1080: performance, quality, ultra_performance, balanced, game | each applied without a restart; `game` put 1920x1080 back |
| r25 | Control's menu: shows the mod's 960x540; a VSync change kept it; 1280x720 picked there | the pick stayed, also after `game` |
| r26 | relaunch, option still `performance` | the picked 1280x720 kept |
| r27, r29 | display 1920x1080 -> 1280x720 -> 1920x1080 between launches | starts at native, then `performance (new output size)`: 640x360, 960x540 |
| r29 | in the menu: 1366x768 windowed, then 1920x1080 fullscreen | 683x384, 960x540 |
| r30 | stereo `hsbs`, in the world, all five modes | both eyes' features and overlays at the same size each time; 0 failed |
| r31 | stereo `hsbs` with 2x frame generation | both eyes' DLSS-G features re-created at the new render size, generation resumed |
| r32-r34 | 3840x1080 display, stereo `full`, off, `full` (main menu) | 960x540 -> 1920x1080 per eye; 1920x540 -> 3840x1080; and back |
| r35 | 5120x1440 (main menu) | Quality 3413x960, Balanced 2970x835, Performance 2560x720, Ultra Perf 1707x480, each the intended NGX mode |
| r36 | 3840x2160 `hsbs` after 5120x1440 (main menu) | Quality 2560x1440, Performance 1920x1080, Balanced 2227x1253, Ultra Perf 1280x720, each the intended mode |
| r37 | in the world, mono, 1920x1080 output, file at 2400x1350 (1.25x): quality, performance, game, quality, game through the lab verb `option` | the clamp left 2400x1350 alone; 1280x720, 960x540 and 2400x1350 again, each applied live. At 2400x1350 the picture was wrong, see below |

The lab verb `option ID VALUE` sets a value with the call the Quiver SDK callback uses (`cfg_set`). The
lab's SDK channel carries no option values, so a real SDK `set` can't be tested there. At home Quiver sends
one only for options a mod declares with `quiver_handle_option`; Threshold declares none, so a change on
Quiver's Options page reaches the running game as an edit of threshold.ini, the path of r25-r36 (read in
Quiver's source, `deliver_live`).

(The wrong picture in r37 was Threshold's old way of refusing Ray Reconstruction, fixed since: see "The Ray Reconstruction
crash" above, run r62.)

r55, stereo `hsbs`, in the world, quality 2 with `nvngx_dlssd=d`: `option` to quality, performance and
back to `game` gave 1280x720, 960x540 and 1920x1080 in both eyes' overlays; `output.resolution` stayed 1920x1080
(one eye's size).

Not checked: 5120x1440 and 3840x2160 in the world, a monitor mode change while the game runs (only
its own menu's resolution change), HDR, HypXRland, and a change sent through
Quiver's SDK. At a changed display size the first frames after the start render at native size.
Quiver's `dlss.sr.scale` tweak drives the option through `[provides."dlss.sr.scale"]` in
`dist/quiver-options.toml` (`app` and `custom` map to `@keep`). The option is
`apply = "live"`.

## Latest models: Threshold + Quiver Tweaks

Quiver's `dlss.sr.model` tweak sets dxvk-nvapi's DRS override
(`DXVK_NVAPI_DRS_NGX_DLSS_SR_OVERRIDE=on`, `…_RENDER_PRESET_SELECTION=render_preset_X`). The
override can only pick presets present in the DLL the game loads, and 310.2.1 predates the DLSS 4.5
presets M and L. Threshold ships the SDK's **`nvngx_dlss.dll` 310.9.16**. Live (run r13, with the
tweak's variables set in the instance):

- `nvngx_dlss_310_9_16.log`: "Reading NGX_OVERRIDE_RENDER_PRESET_SELECTION from DRS, value = 13",
  then "(DLAA|Quality|Balanced|Perf|UltraPerf|UltraQuality) Using DRS Overridden Preset M".
- The DLSS indicator (`DXVK_NVAPI_SET_NGX_DEBUG_OPTIONS=DLSSIndicator=1024`) in game:
  "Render Preset: M", "DLSS v310.9.16".

So for current models: keep Threshold enabled (DLL + RR guard + `legacy_model = 0` for K without any
tweak), and choose M or L with Quiver's DLSS Super Resolution model tweak.

## Options

| `[dlss]` | default | |
|---|---|---|
| `legacy_model` | 0 | written to renderer.ini before the game reads it; 0 = the game asks for K |
| `ray_reconstruction` | 0 | 1 lets the game create RR (crashes with the game's NULL inputs) |
| `render_scale` | game | the DLSS mode as the render resolution, live and at launch (above) |

## HUD metrics

`dlss.cpp` reports the upscaler to Quiver's Sight (`threshold.upscaler`, `threshold.res.internal`,
docs/fg.md section 11): `DLSS <mode> <preset>` (the preset the game hints for that mode; a DRS
override can replace it, and Quiver's own NGX-log row shows the one used) and the SR feature's render
size, at each SR feature creation or return to an earlier size. `threshold.output.resolution` (the
catalog's name and role; `res.internal` claims `render.resolution`) is what DLSS upscales to (when
supersampling, the render size: DLSS runs as DLAA there and the game scales down afterwards). In stereo 3D
both are **one eye's**: `sbs`/`full` shows it 1:1, `hsbs` squeezes it to half the screen's width.

**DLSS off** is read from the settings the renderer is given (the apply-settings hook, renderer+0x1374b0): with
`m_eDLSSQuality` 0 the upscaler reads `off`, `res.internal` the applied render size and `output.resolution` the applied output size.
Without DLSS the game still renders at `m_iRenderResolution` and scales the result to the output (static: 0x11b187 takes the
render size whatever the DLSS flag; with the flag clear 0x137efd sizes post-processing by it too), so `native` would be wrong
below 100 %. Released features are not a usable sign. The game does release its own (static: frame begin calls `clearFeatures`, 0x11b6c7;
live, mono r61 and r62: the last release came about 10 ms after the change), but in stereo r66 the menu's switch gave no `off`:
Threshold's right-eye feature was only released at the next stereo frame, after the menu closed 17 s after DLSS was on again. If
the apply hook can't be made, the last release still reports `off`, with `native` and the swapchain's size as the game asked for it.

Live on rayblaster 2026-11-23: `DLSS DLAA F`
with the legacy model and `DLSS DLAA K` without, `1920×1080`.

The `off` path live (laptop `control`, output 1920x1080, `quiver lab metrics control` and threshold.log, wip/v16):

| run | what | HUD |
|---|---|---|
| r69 | `hsbs`, 2x frame generation: DLSS off in the pause menu at 1280x720, then the world | `off`, `1280×720`, `1920×1080` in both |
| r70 | started with DLSS off, from the first dialog into the world | `off`, `1280×720`, `1920×1080` |
| r70 | render resolution to 1366x768 with DLSS off | `off`, `1366×768`, `1920×1080`, paused and in the world |
| r70 | DLSS on again | `DLSS Quality K`, `1280×720`, paused and in the world (the menu went back to its DLSS size itself) |
| r70 | the same off and on with 3D switched off live | the same values |
| r70 | `hsbs`, 1680x1050 windowed: off and on within one pause, the right eye's feature still alive (r66's case) | `off`, `1680×1050`; then `DLSS DLAA K` |

| r71 | launched in mono, 2x frame generation: off and on, paused and in the world; quarry flare, pause, resume | `off`, `1280×720`; then `DLSS Quality K` |

In a process started with DLSS off, the first switch-on freezes the picture for about 10 s, and keys pressed then can be lost. The game does this
without the mod too: 9.7 s unmodded (r72), 10.4 s with v16 (r73), from the key press to the menu's new tick, one run each, screenshots
polled about every 0.55 s; the second switch-on took 0.9 s in both. The stall log's stack is in nvngx_dlss.dll (r70), so probably NGX loading.
