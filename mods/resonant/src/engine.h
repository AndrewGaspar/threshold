#pragma once
#include <cstdint>

namespace aberrant {

// The hooks into CONTROLResonant.exe: renderFrame, end and present (docs: ../feasibility.md section 2).
// They feed the call-order trace, give renderFrame a camera moved to one eye ([stereo] mode =
// left | right) and hand the update to pair.h for both ([stereo] mode = sbs). Nothing in the game's
// code is patched until trace.enabled or stereo.mode first asks for it, and never in a build other
// than the one the addresses come from.
void engine_report_build();  // log which build of the game this is
void engine_register();      // config listeners, lab verb, trace lines
void engine_start();         // the config is read: install the hooks if something is on

// Whether the options carry a camera that can be moved; logs why not, once per reason.
bool eye_ready(const uint8_t* options);
// A copy of them with the camera moved off_m to the right. Stays valid for the rest of the update.
uint8_t* eye_copy(const uint8_t* options, double off_m, double convergence_m);

}  // namespace aberrant
