#pragma once
// Which mod this build of the core belongs to. The core is compiled into every mod (the root
// CMakeLists.txt defines these per target), and no file in src/core or src/proxy.cpp names one.
//   TH_ID       "threshold": <id>.ini, <id>.log, Quiver surface; the manifest's `id`
//   TH_NAME     "Threshold": the manifest's `name`
//   TH_VERSION  "0.1.0": the manifest's `version`
#if !defined(TH_ID) || !defined(TH_NAME) || !defined(TH_VERSION)
#error "TH_ID, TH_NAME and TH_VERSION come from the mod's quiver-mod.toml (th_product in CMakeLists.txt)"
#endif
#define TH_WIDE2(s) L##s
#define TH_WIDE(s) TH_WIDE2(s)
#define TH_ID_W TH_WIDE(TH_ID)

namespace th {

// What the proxy calls in the mod, in this order.
// DllMain, under the loader lock, before the game's code: plain file I/O at most, no log yet.
// (Control's are rsettings_early/rsettings_report: its target maps the names.)
#ifndef TH_GAME_EARLY
#define TH_GAME_EARLY game_early
#define TH_GAME_REPORT game_report
#endif
void TH_GAME_EARLY();
// The log is open, nothing else is: say what game_early() did and what the game's build is.
void TH_GAME_REPORT();
// Config listeners and lab verbs, before the config is read, so they see the initial values.
void features_register();
// The config is read: hooks into the game's code.
void features_start();

}  // namespace th
