# Threshold

Stereoscopic 3D, DLSS Multi Frame Generation and current-DLSS-model mod for Remedy's **Control**
(GOG Ultimate Edition, `gog:2049187585`, `Control_DX12.exe`, Northlight engine, **Direct3D 12**
under vkd3d-proton), packaged as a Quiver mod (`dist/quiver-mod.toml`) with a Quiver options
surface (`dist/quiver-options.toml`, surface `threshold`). Sibling of Torchbearer
(`~/code/torchbearer`, Alan Wake Remastered: same engine family, same core) and Pharos
(`~/code/ac-dlss`, AC Origins: DLSS-G / MFG and Reflex).

The repository also holds 3D mods for two newer Northlight games, each with its own version, package and options:

| Folder | Mod | Game | Notes |
|---|---|---|---|
| (root: `src/features/`, `dist/`) | Threshold | Control, `gog:2049187585` | `docs/`, `re/` |
| `mods/resonant/` | Aberrant | CONTROL Resonant, `steam:3669870`, `CONTROLResonant.exe` | its `README.md`, `feasibility.md`, `raytracing.md`, `LAB.md` |
| `mods/alan-wake-2/` | Overlap | Alan Wake II, `epic:dc9d2e595d0e4650b35d659f90d41059` | its `README.md`, `raytracing.md`, `LAB.md`, `STEP3.md`; `games/alan-wake-2/feasibility.md` |

Not built: `docs/multi-game.md` (the plan for several games in one repository, 2026-12-28, before `mods/` existed) and `games/quantum-break/` (feasibility of a Quantum Break mod).

Resonant and Alan Wake II are each one executable without the engine DLLs' exports: their addresses are RVAs in the exe, checked against the
known build and by signature. What follows is about Control unless it says otherwise.

## Layout

- `src/proxy.cpp`: `dxgi.dll` proxy (`dxgi=n,b`; `d3d_rmdwin10_f.dll` imports dxgi statically, so
  we load before the game's code). Forwards to the system dxgi (DXVK's) and hooks factories ->
  swapchains.
- `src/core/`, compiled into every mod; names no mod (`product.h`: `TH_ID`, `TH_NAME`, `TH_VERSION` come from each
  `quiver-mod.toml`). First copied from Torchbearer: log (`<id>.log`, here `threshold.log`, in `%QUIVER_LAB_RUN_DIR%` in the lab,
  else next to the exe), config (`threshold.ini`, ids `section.key`, polled every 250 ms, also fed
  by the Quiver SDK; `cfg_listen`), hooks (MinHook `hook_fn`, `hook_vtable`), lab channel
  (`lab_state`, `lab_verb`), Quiver SDK glue, Present/Resize listeners, `module_image(L"x.dll")`,
  `module_export`, `sig_match`.
- `src/stereo_common/`: 3D code for more than one game (eye views, options, depth reading `rows`, the close-up limit
  `comfort.h`). Control uses only `comfort.h` from it; the other mods list `${TH_STEREO_SOURCES}`.
- `mods/<game>/`: `CMakeLists.txt` (`northlight_mod()` of the root one), `src/`, `dist/`, `test/run` (offline tests),
  `lab/` (scripts for lab runs, with stand-in tests), notes. The two copied logic from each other: a fix in one's
  markers, close-up, effects, half-width or frame generation code may belong in the other.
- `src/features/`: Control's, one file (or folder) per feature; register in `features_register()`, hook in
  `features_start()`. `rsettings.cpp` edits the game's `renderer.ini` (JSON, in the **install
  folder** for GOG) from DllMain: intro videos, DLSS legacy model. `dlss.cpp`: refuses the game's
  broken Ray Reconstruction feature, logs presets/DLL version (docs/dlss.md). `fg/`: DLSS Frame
  Generation / MFG via the game's NGX, proxy back buffers, present thread (docs/fg.md). `stereo/`:
  same-frame stereo 3D (docs/stereo.md). `nav.cpp`: lab verbs `where`/`teleport`/`jump`/`restart`
  (docs/navigation.md; locations in the lab fixtures' `locations.txt`).
- `dist/`: `threshold.ini` (shipped defaults), `quiver-mod.toml`, `quiver-options.toml`. Change
  them together and lint: `quiver mods gog:2049187585 options lint build/mod`.
- `re/`: notes (`re/*.md`: `dlss.md`, `stereo.md`, `levels.md`), `re/exports/*.dem` (every
  engine DLL's exports, demangled: `mangled<TAB>demangled`; gitignored, made by `scripts/dump-exports`), `re/scripts/` (Ghidra query server
  `Serve.java` + client `ghq`), `re/bin/` (copies of the binaries, gitignored, hashes in
  `re/bin.sha256`), `re/ghidra/<dll>/` (one analysed project per DLL, gitignored).

## Reverse engineering

The engine is split into DLLs (`renderer_`, `d3d_`, `rl_`, `coregame_`, ... `_rmdwin10_f.dll`)
that **export thousands of C++ symbols**: grep `re/exports/*.dem` before opening Ghidra.
Addresses in notes and code are **RVAs per module** (image base 0x180000000 for the DLLs,
0x140000000 for the exe), written `renderer+0x123456`. Code resolves them with
`module_image(L"renderer_rmdwin10_f.dll").at(rva)` or by export name, and verifies a byte
signature first, logging and disabling the feature on a mismatch.

**Never open `re/ghidra/<dll>` directly from more than one process**: copy it
(`cp -r --reflink=auto re/ghidra/renderer re/ghidra-$NAME`) and run
`/opt/ghidra/support/analyzeHeadless re/ghidra-$NAME control -process renderer_rmdwin10_f.dll
-noanalysis -readOnly -scriptPath re/scripts -postScript Serve.java <reqdir>` against your copy.

## Build and run

```sh
scripts/fetch-deps                              # once per worktree: the DLSS and NVAPI SDKs (gitignored)
scripts/build                                   # Control: mingw-w64 -> build/mod/{dxgi.dll,threshold.ini,...}
scripts/build resonant | alan-wake-2 | all      # build/<game>/{mod,package}; all: Control too
scripts/build test; test/quiver_set/run; mods/<game>/test/run   # offline tests: host, Wine, no game (build first)
quiver lab launch control --wait frame          # the instance's mod_dir is build/mod
quiver lab logs control                         # run folder; threshold.log is there
quiver lab set control install:threshold.ini:[section]key=value --wait   # live config change
tools/lab/moddir OUT fg.enabled=1 ...           # a mod copy with start-only settings (launch --mod OUT)
tools/lab/continue control [--mod OUT]          # launch and drive the menus into the world (Continue)
tools/lab/core-check prepare; tools/lab/core-check run   # does Control still work with this branch's src/core? (laptop)
```

After a change in `src/core`, `src/stereo_common` or the root `CMakeLists.txt`, build `all` and run every mod's tests.
`core-check` starts the game: only when the instance and the graphics card are yours.

Lab instances of Control: `control` (main), `control-nav`, `control-stereo` (`quiver lab list`). Aberrant's are `aberrant` and
`aberrant-*`, Overlap's `overlap` and `overlap-*`, all on rayblaster, run with `mods/<game>/lab/` scripts by the rules in each `LAB.md`:
one instance of any of these games in the world at a time, a guard beside every run, a start only on an unused desktop (nothing played or streamed, screens asleep), stop at the first Xid.
Rehearsals with stand-ins find processes by name: run them in a PID namespace (`bwrap --unshare-pid --proc /proc`), or two at once disturb each other.
`mods/resonant/lab/guard-test` is no rehearsal: it runs containers on rayblaster.

**In-game lab work runs on rayblaster** (the user's desktop: RTX 5090 32 GB, 32 threads). It has
the GOG copy installed through Quiver for the lab; its Steam copy (steam:870780, the one
the user plays) is Steamworks; the lab refused it. (Resonant's Steam copy does run in the lab, with the user's licence: `mods/resonant/LAB.md`, Set up.) The Steam and GOG builds share
byte-identical engine DLLs, and the Steam `Control_DX12.exe` equals GOG's pre-patch `.bak` (only
store URLs differ), so every RVA/signature applies to both. rayblaster has no mingw: build here and
drive it with **`quiver --machine rayblaster lab …`** (quiver r710+): `--mod build/mod` /
`mod_dir=` upload the folder, and `shot`/`logs`/`fixture save` land under
`~/.cache/quiver/remote/rayblaster/lab/…` (path printed). For scripts that must run there
(tools/lab/continue, re/scripts), `tools/lab/rb-sync` copies build/mod, tools, re/scripts and the
lab fixtures to `~/threshold-lab`, and `tools/lab/rb CMD…` runs a command there over SSH. Keep lab
resolution modest (1920x1080 or less) unless a test needs more. rayblaster's default Proton is
GE-Proton11-12 (11-6 asserts in the lab's steam.exe). A new instance needs `quiver lab fixture
install <i> game-start` + `chmod -R u+w` on the prefix's `Documents/My Games/Control/Saves` (the
fixture carries the user's EULA acceptance and save). On rayblaster (32 GB VRAM) several Control instances can run at
once (check `quiver --machine rayblaster lab host` for free VRAM). Timing measurements (fps,
pacing, latency) only under the GPU lock (`quiver lab gpu -- …`, which throttles the other
instances for its duration), and say so next to the numbers.

Always pass `--source agent:<name>` (or `QUIVER_SOURCE`). Follow `quiver lab brief gog:2049187585`.
The lab instance `control` runs 1920x1080@60. Galaxy is offline in the lab; the game shows a
"could not restore your progress on locked achievements" box at start (Return dismisses it).
The EULA is the user's to accept (they did, in their own prefix; the lab is re-golded from it).
The GPU (RTX 5070 Laptop, 8 GB) is shared: check `quiver lab host`, and `quiver lab down`
instances you're done with. The person's play comes first.

**Run at most one Control instance in the world at a time** (DLSS + RT, ~3 GB VRAM each). On
2026-11-22, three at once filled VRAM (`NV_ERR_NO_MEMORY` from 17:11), skewed every measurement,
and wedged the host's NVIDIA driver at ~18:29 (Xwayland stuck, reboot needed). Parallel agents
share one instance in turn, or do static work while another holds the GPU (`quiver lab gpu` lock).

## Conventions

- Every claim in `docs/`/`re/` notes says how it was established (export, static, live, measured).
- Features must be inert when their config is off; a hook with the feature off is a pass-through.
- Commit verified milestones as you go (logical commits, pushed to origin); unverified work goes on `wip/*` branches.
