#pragma once

namespace aberrant {

// The hooks into CONTROLResonant.exe: renderFrame, end and present (docs: ../feasibility.md section 2).
// They feed the call-order trace and give renderFrame a camera moved to one eye ([stereo] mode =
// left | right). Nothing in the game's code is patched until trace.enabled or stereo.mode first asks
// for it, and never in a build other than the one the addresses come from.
void engine_report_build();  // log which build of the game this is
void engine_register();      // config listeners, lab verb, trace lines
void engine_start();         // the config is read: install the hooks if something is on

}  // namespace aberrant
