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

The user's real install has `m_eDLSSQuality: 2` (the menu's DLSS on with RT effects on), so a real
session would hit this too. **Threshold refuses RR feature creation** (`src/features/dlss.cpp`, a hook
on the game's exported `NVSDK_NGX_D3D12_CreateFeature`, feature 13) unless `[dlss]
ray_reconstruction = 1`, which puts the game on its own Windows fallback path.

**Without the mod:** the Wine DLL override `nvngx_dlssd=d` also stops it. The disabled load order
covers NGX's full-path load of `/usr/lib/nvidia/wine/nvngx_dlssd.dll`, and NGX then reports
"Selected feature module (best choice) is disqualified. Feature is not available". The game takes the
same SR fallback, and the vanilla game with `m_eDLSSQuality: 2` stays up in-world (live, run r15,
`--no-mod`). Quiver ships it as the built-in fix `control-no-ray-reconstruction` (quiver
0.1.0.r696, `[launch] dll = { nvngx_dlssd = "d" }`), installed for the user's Control on 2026-11-22.
Threshold's own refusal stays in place for installs without that fix.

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

Control's own menu never offers a render resolution above the output, so at launch (DllMain, the
same pass that sets the intro and DLSS-model keys) `rsettings.cpp` sets a larger render resolution back
to the output size. It logs `renderer.ini: render resolution WxH is larger than the output WxH; set to
WxH`. `[game] clamp_render_resolution = 0` turns this off.

Verified live in lab run r17 (laptop `control`). The instance's file was set to 5760x3240 at 1920x1080.
Threshold logged the clamp, the file read 1920x1080 afterwards, and DLSS created its feature at
1920x1080. A render resolution at or below the output is left alone (static: the guard only acts when
either axis exceeds the output).

## DLSS mode (render resolution): `[dlss] render_scale`

Control stores no DLSS quality mode, only `m_iRenderResolution` next to `m_iOutputResolution` in
renderer.ini; `d3d::DLSS::resetDLSSFeature` derives the mode from the pair each frame (static,
`re/dlss.md` 1.3). Its menu lists, per output resolution, exactly what NGX's
`DLSSOptimalSettingsCallback` returns for each mode (static, `populateListsOfGoodRenderResolutions`
d3d 0x1ef40, read back by `getRenderResolutionForOutputResolution` 0x1f340).

`render_scale` = `game` (default: leave the file's value, so a choice made in Control's menu
survives) | `dlaa` | `quality` | `balanced` | `performance` | `ultra_performance`. At launch, in the
same DllMain pass as the clamp (and before it), `rsettings.cpp` writes render = output x ratio,
rounded to the nearest pixel, with NGX's ratios 1, 2/3, 0.58, 1/2, 1/3. It logs
`renderer.ini: render_scale <mode>: render resolution WxH -> WxH (output WxH)`. It leaves the file
alone when `m_eDLSSQuality` is 0 (DLSS off: a lower render resolution would then be plain upscaling).
Nearest-pixel rounding, not even numbers, because that is what NGX returns (3840x2160 Balanced is
2227x1253), and an exact match is what makes `resetDLSSFeature` pick the mode directly.

What it does not do:
- **It wins over Control's menu at every launch.** A render resolution picked in the menu lasts for
  that session only while `render_scale` is a mode.
- **Going back to `game` does not restore the earlier choice.** The size of the last mode stays (r22 ->
  r23 below) until it is changed in Control's menu; the earlier value isn't kept.
- **Borderless on another output size than the file's: no effect on that launch** (static, not yet
  seen live). `coregame::GameWindow`'s constructor (coregame 0xab880) loads renderer.ini, and with
  `m_eWindowMode` 1 and a monitor size that differs from `m_iOutputResolution` sets both output and
  render to the monitor's size, i.e. DLAA. This happens after a monitor or streaming-resolution
  change, or when stereo's `full` output starts or stops halving the monitor. The constructor itself
  doesn't save the file, so the next launch works only if the game saved its new output meanwhile.
- **Output size changed while running** (`WindowResizeEvent`, `DisplayChangedEvent`): the game keeps the
  render / output ratio, clamped to 0.25-2, rounded to the best aspect (static, coregame 0xab670).
- **First run** (no renderer.ini yet): nothing to edit; it applies from the next launch.

Verified live, laptop lab `control` at 1920x1080 (`m_eDLSSQuality: 2`, RR refused), feature created
at the main menu; the game picked the intended NGX mode by exact match each time:

| run | render_scale | threshold.log |
|---|---|---|
| r19 | balanced | `upscaler "DLSS Balanced K", render 1114x626 -> 1920x1080` |
| r20 | quality | `"DLSS Quality K", render 1280x720 -> 1920x1080` |
| r21 | performance | `"DLSS Performance K", render 960x540 -> 1920x1080` |
| r22 | ultra_performance | `"DLSS Ultra Perf K", render 640x360 -> 1920x1080` |
| r23 | game | no renderer.ini line; stayed at r22's 640x360 |
| r24 | dlaa | `"DLSS DLAA K", render 1920x1080 -> 1920x1080` |

Not yet checked: other output sizes (3840x2160 values are computed, not observed), and stereo.
Quiver's `dlss.sr.scale` tweak drives the option through `[provides."dlss.sr.scale"]` in
`dist/quiver-options.toml` (`app` and `custom` map to `@keep`). The option is `apply = "launch"`;
the live path is in `re/dlss.md` 5.1 (static only, not implemented).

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
| `render_scale` | game | the DLSS mode as the render resolution, written to renderer.ini at launch (above) |

## HUD metrics

`dlss.cpp` reports the upscaler to Quiver's Sight (`threshold.upscaler`, `threshold.res.internal`,
docs/fg.md section 11): `DLSS <mode> <preset>` (the preset the game hints for that mode; a DRS
override can replace it, and Quiver's own NGX-log row shows the one used) and the SR feature's render
size, at each SR feature creation. Once the game has released every SR feature (a `ReleaseFeature`
hook), the upscaler reads `off` and the resolution `native`. Live on rayblaster 2026-11-23: `DLSS DLAA F`
with the legacy model and `DLSS DLAA K` without, `1920×1080`. The `off` path is static only.
