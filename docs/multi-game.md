# One project, four games

How this repository should hold mods for Control (shipping), Alan Wake II, CONTROL Resonant and
Quantum Break, and what the new ones could be called. This is a proposal: no code has moved.

How claims were established: **code** = read in this repository, Torchbearer (`fea1c7a`) or Pharos
(`7e110eb`) on 2026-12-28 at Threshold `b56cb61`; **measured** = a command run that day;
**web** = the linked page or a search result; **given** = from the task's brief, not checked here;
**judgement** = opinion.

## Recommendation

Keep one repository, this one, with a shared `src/core` and one target, package, option surface and
version per game. Copy nothing. Keep Control's code where it is until a second game builds, then move it.

Pharos already works this way: one core and seven packages (Pharos plus `aegis`, `bifrost`, `fanous`,
`gaslight`, `lumiere`, `sternlight`), each with a CMake target, `dist/ports/<name>.toml` and
`dist/options/<name>.toml` (code).

| Option | For | Against |
|---|---|---|
| **One repo, shared core, a target per game** | A core fix reaches every game in one commit; shared notes on the engine; Pharos's proven pattern | A core change can break the shipped mod, so each one must rebuild and check Control; the repo's name is one game's |
| Separate core repo, per-game repos | Clean history per game | Every core fix is a commit there plus a version bump in each game; the core has no users outside this family |
| Per-game repos with copied core (today) | Nothing to set up | The copies drift (below) |

The core includes nothing from `src/features`, so it can still become its own repository later.

### How far the copies have drifted

Changed lines (added + removed) against Threshold's `src/core`, after normalising the namespace and mod
name. Every file shows 4 for the namespace lines, so 4 means "the same" (measured with `diff`).

| File | Torchbearer | Pharos |
|---|---|---|
| `config.cpp`, `hook.cpp`, `lab.cpp`, `log.cpp` | 4 each | 518, 87, 119, 76 |
| `quiver.cpp` | 42 | 307 |
| `module.cpp` | 52 | absent |
| `hyprland.cpp` | 60 | 546 |
| `present.cpp` | 70 | absent |

- Torchbearer's core is the same code, about a month behind. It lacks the fix for finding the game's
  window under newer Hyprland (`b56cb61`) and the Odyssey 3D's `sr` mode (`3709f41`), so its automatic
  3D probably fails on those desktops (inference; not run). This is the cost of copying.
- Pharos's core is a different code base by now (D3D11, more services). Don't try to merge it. Borrow
  its build and options patterns.
- Torchbearer stays in its own repository. Whether it takes this core later is a separate decision.

## What is game-independent now

**Shared as it is, apart from the mod's name** (code):

- `src/core/{hook,lab,module,hyprland,config,log,present,quiver}.*`. Only comments mention Control.
- The name `threshold` is fixed in the code at `log.cpp:27,29` (log file), `config.cpp:123` (ini),
  `quiver.cpp:54` (surface) and `present.cpp:107` (stall log).
- `src/dxgi.def`, and `src/proxy.cpp` except its banner (line 45) and the two `rsettings_*` calls.
- `third_party/`, `cmake/`, `tools/lab/{rb,rb-shot}`, `re/scripts/{Serve,Query,DecompAt,XrefDecomp}.java`, `ghq`.

**Shared once a second game needs it** (code; D3D12):

- `src/features/fg/{common.h,nvapi_min.h,hdr,reflex,trace,metrics}`: none names an engine symbol.
  `hdr` assumes Control's scRGB swapchain. `latency.cpp` includes `fg/engine.h`, so it needs a small cut first.
- `src/features/stereo/stereo.cpp`: the output choice (auto, full, half) and the packing arithmetic are
  general, but sit among Control's hooks.

**Control's own** (code):

- `src/features/stereo/{engine.h,stereo,eyestate,gpu,window,ui}`: engine exports, RVAs and vtable slots.
  `gpu.cpp` copies through the engine's own textures, so it isn't a general D3D12 helper.
- `src/features/fg/{fg,engine}.cpp`: the NGX entry points that `d3d_rmdwin10_f.dll` exports.
- `src/features/{dlss,nav,rsettings}.*`, all of `dist/`, `tools/lab/{continue,rb-sync}`, `tools/fg/launch`,
  most of `re/scripts/*.sh`, and today's `docs/` and `re/*.md`.

What the new games change (given):

- **Alan Wake II and Resonant** are single D3D12 executables without engine exports, using Streamline.
  They need a signature scanner over the exe (`sig_match` only checks a known address), and the proxy and
  frame-generation work must fit Streamline. `fg.cpp` won't carry over as it is.
- **Quantum Break** is D3D11 with split engine DLLs. `module_image`/`module_export` suit it; nothing under
  `fg/` or `stereo/gpu` does. Which DLL to proxy is a question for its own note.

Don't design a common "engine interface" now: the three new games' render paths aren't known yet. A piece
moves to shared code when a second game uses it.

## Target tree

Directories are named after the **game**, so nothing waits for a mod name and a rename touches one manifest.

```
CMakeLists.txt            common options, then add_subdirectory(mods/<game>)
cmake/                    toolchain, northlight_mod() function
src/core/                 shared by all; no game or mod name in it
src/proxy/dxgi/           shared dxgi proxy (another proxy goes beside it if a game needs one)
src/d3d12/                rings, barriers, HDR, Reflex, present trace (when a second game uses them)
mods/control/
  CMakeLists.txt          northlight_mod(threshold GAME control PROXY dxgi SOURCES ...)
  src/                    today's src/features
  dist/                   threshold.ini, quiver-mod.toml, quiver-options.toml
  tools/                  continue, fg launch, stereo batteries
mods/alan-wake-2/         the same shape
mods/resonant/
mods/quantum-break/
tools/                    shared: rb, rb-shot, moddir
docs/                     multi-game.md; docs/<game>/ for new games
re/                       scripts/ shared; re/<game>.md or re/<game>/ for new games
```

Control's `docs/*.md`, `re/*.md` and the gitignored `re/{bin,ghidra,exports}` stay put: code comments,
notes and local Ghidra projects refer to those paths, and moving them gains little.

### How each part works per game

- **Product identity.** `src/core/product.h` declares `id`, `name` and `version`. The build defines them
  per target. The `th` namespace and `TH_LOG` stay as the project's prefix; renaming them is only churn.
- **Version.** The manifest's `version =` line is the only source, as in Pharos's `port_version()`.
  Today it is written twice, in `CMakeLists.txt` and `dist/quiver-mod.toml`.
- **Game entry points.** Each mod provides `game_early()` (Control: `rsettings_early`, from DllMain),
  `features_register()` and `features_start()`; the last two exist already.
- **Build.** The core is compiled into each target because it carries the mod's identity.
  `scripts/build` keeps building Control; `scripts/build <game>` and `scripts/build all` are added.
- **Output.** Control keeps `build/mod` and `build/package`. The others use `build/<game>/{mod,package}`.
- **Quiver manifest and options.** One package and one surface per game, named after the mod. Write the
  second game's options by hand. Adopt Pharos's shared `catalogue.toml` when keys such as
  `stereo.separation` exist in two shipped surfaces.
- **Lab instances.** Named after the game (`control`, `aw2`, `resonant`, `quantum-break`), each with its
  own `mod_dir`. Control's `control`, `control-nav` and `control-stereo` point at `build*/mod` (measured),
  which is why that path stays. `tools/lab/rb-sync` gets the game as an argument, defaulting to Control.
  Quiver's lab refuses Steamworks games by default (Quiver's skill notes), yet rayblaster has an instance
  of Steam's Resonant with 13 runs (`lab list`, measured). Read its setup before planning Quantum Break's
  lab, which is also a Steam copy.
- **Release tags.** `<mod>-v<version>`, such as `threshold-v0.2.0`. The repository has no tags or releases
  yet (measured), so nothing needs migrating. A tag covers one package.
- **Public repository.** Every mod's ignore rules must cover binaries, export dumps, decompiled code and
  shader blobs before its first commit.
- **Repository name.** Keep `threshold`. The README becomes a short index of the mods. If it is ever
  renamed, the package id stays `threshold`.

## Migration

**What must never change for Control:** package id `threshold`, surface `threshold`, option keys,
`threshold.ini`, `threshold.log`, the proxy `dxgi.dll`, both entries in `games`, and the payload's four files.
The installed copy is a versioned Quiver layer, so nothing here reaches it until someone adds a version.

**The check after every step.** Build before and after with the same `SOURCE_DATE_EPOCH` (the log banner
holds the build time), strip both DLLs and compare hashes. Two clean builds of `b56cb61` gave identical
stripped DLLs (measured), so a pure move should too. Link order must be kept; if a step does change the
binary, compare exports and run the lab. Also compare `build/package` file by file and lint the options.

1. **Give the core its identity.** Add `product.h` and replace the five fixed names in `src/core`
   and the banner in `proxy.cpp`; read the version from the manifest. No files move. The binary changes,
   so check it with one lab launch: log name, ini reload, Quiver connection, stereo tag.
2. **Free the proxy of Control.** `proxy.cpp` calls `game_early()` and `game_report()` in place of `rsettings_*`.
3. **Put the target in a CMake function.** `northlight_mod()` builds Control from the same paths. The DLL
   and package must be identical.
4. **Add the first new game** as `mods/<game>/`: core, proxy and logging only, `EXCLUDE_FROM_ALL`. This
   proves the split while Control's files haven't moved.
5. **Move Control** with `git mv` to `mods/control/{src,dist,tools}` in one commit with no edits beyond
   paths. Land open `wip/*` work first: only `wip/dlss-render-scale` still differs from `main` in `src/`
   (measured). Update `CLAUDE.md`, `README.md`, `scripts/build` and `rb-sync` in the same commit.
6. **Lift shared D3D12 code** one file at a time, each when a second game uses it, with a Control lab run.

Steps 1 to 3 are small and useful alone. Do step 1 first; stop after step 4 if a new game proves infeasible.

## Names

**Spoilers below** for Alan Wake II and CONTROL Resonant, marked where they occur.

Collision checks: web searches, GitHub repository searches for each name with each game, `~/code`, and
the Quiver source and manifests. Nexus Mods refused automated reading (HTTP 403), so search its page for
each game by hand before publishing a name. "None found" means in these places only.

### Alan Wake II

1. **Overlap**: the game's own word for where reality and the Dark Place meet, and what two eyes' images do.
   - Real: Saga opens Overlaps by ritual ([wiki](https://alanwake.fandom.com/wiki/Overlap), search extract;
     [Destructoid](https://www.destructoid.com/alan-wake-2-return-2-the-heart-walkthrough/)), and the exe has
     the string `Finish First Overlap`. Mild spoiler: met in the early Saga chapters.
   - Collisions: no mod found. `~/code/overlap` exists, an empty directory from 12 December of unknown origin.
     It doesn't matter with one repository. The word is common, so searches need the game's name.
2. **Angel Lamp** (added): Alan's lamp, which moves light and changes the place around him
   ([PC Gamer](https://www.pcgamer.com/au/this-real-world-angel-lamp-from-alan-wake-2-actually-works-to-make-you-feel-like-youre-stuck-in-a-horror-novel-of-your-own-creation/)).
   No spoiler, no collision found, and a match for Torchbearer. But it is two words.
3. **Spiral**: **ending spoiler**. "It's not a loop, it's a spiral" is Alan's line in the mid-credits scene
   ([Escapist](https://www.escapistmagazine.com/alan-wake-2-ending-explained/)). No mod found, but generic,
   and it says nothing about what the mod does.

### CONTROL Resonant

1. **Aberrant** (added): Dylan's shape-shifting weapon and only one
   ([Beebom](https://beebom.com/how-to-upgrade-aberrant-in-control-resonant/)); the exe has `AberrantEnergy…`
   strings. No spoiler, and it echoes lens aberration. No mod of that name found, though
   `forestwandfringe/control-resonant-modkit` advertises "Aberrant forms". Weakness: the word also means "faulty".
2. **Overtone**: fits resonance, but **not confirmed as a term in the game**. The one page found, on "Overtone
   Mountain", calls the game a Playdate title, so it probably describes another game. No mod found; the
   Overtone music environment on GitHub is well known (about 6,200 stars) but unrelated.
3. **Hedron**: **ending spoiler**. It is the source of Jesse's guiding resonance in Control, and the final
   boss of Resonant ([allthings.how](https://allthings.how/control-resonant-ending-explained-dylan-s-final-fight-with-the-hedron/)).
   No mod found; several unrelated projects share the name.

### Quantum Break

1. **Chronon**: the particle that gives things time; without it, time stops
   ([Prima](https://primagames.com/eguides/quantum-break-eguide/quantum-break/fictional-science-of-quantum-break),
   search extract). The exe has `Chronon Source Indicator` strings. It is part of the premise, not a spoiler.
   No Quantum Break mod found. `hogsy/chronon` reimplements Anachronox's engine (76 stars), and Airbnb has a
   data platform of the same name.
2. **Junction** (added): the scenes where Paul Serene sees two futures and picks one
   ([Gamepressure](https://www.gamepressure.com/quantumbreak/decisions-and-endings/z788dc)). Two views of one
   moment suits stereo, and nothing collides, but the word is plain.
3. **Fracture**: the break in time that starts the story. Real and no spoiler, but the most crowded word
   (mesh-fracture tools and `fractureiser`, the Minecraft mod malware), and it suggests something broken.
