#pragma once
#include "stereo_common/output.h"

// The [stereo] options every game's 3D shares, with Threshold's names, units and meanings
// (src/features/stereo/stereo.cpp at b56cb61, dist/quiver-options.toml):
//   stereo.mode         off | left | right (every frame from one eye) | sbs | auto. Default off here
//                       (Threshold's is auto).
//   stereo.separation   each eye's offset from the game camera in millimetres (default 32.5)
//   stereo.convergence  distance of the screen plane in metres, 0 = parallel (default 4)
//   stereo.max_crossed  how far things may come out of the screen, in percent of the picture's width,
//                       0 = no limit (default 3; comfort.h)
//   stereo.swap_eyes    0 | 1
//   stereo.output       hsbs | sbs (output.h). Default hsbs here (Threshold's is auto). Read once:
//                       a change applies at the next launch.
namespace th::stereo_common {

enum class Mode { off, left, right, sbs, automatic };
constexpr unsigned mode_bit(Mode m) { return 1u << unsigned(m); }

struct Options {
  Mode mode = Mode::off;
  double separation_mm = 32.5;
  double convergence_m = 4;
  bool swap = false;
  Output output = Output::hsbs;
  double max_crossed = 3;
};

// Listen to the config (from features_register). `modes_supported` = mode_bit()s the game has; any
// other value counts as off and is logged. A listener the game registers afterwards sees the new values.
void options_register(unsigned modes_supported);
// The current values. No lock: safe on the render thread; read it once per frame.
Options options();

// Fix stereo.output for this run (from features_start, before the swapchain exists) and return it.
Output options_latch_output();

// The eye of a one-eye mode: -1 left, +1 right, 0 for the rest.
int mode_eye(Mode m);
// An eye's camera offset in metres (positive = right), swap_eyes applied.
double eye_offset_m(const Options& o, int eye);
const char* mode_name(Mode m);

}  // namespace th::stereo_common
