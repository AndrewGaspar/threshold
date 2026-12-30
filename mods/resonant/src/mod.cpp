// Aberrant: stereoscopic 3D for CONTROL Resonant. What the shared proxy calls (core/product.h).
#include "core/product.h"
#include "core/present.h"
#include "engine.h"
#include "live.h"
#include "probe.h"
#include "stereo_common/calltrace.h"
#include "stereo_common/options.h"

namespace th {

using namespace stereo_common;

void game_early() {}

void game_report() { aberrant::engine_report_build(); }

void features_register() {
  options_register(mode_bit(Mode::left) | mode_bit(Mode::right) | mode_bit(Mode::sbs));
  trace_register();
  aberrant::engine_register();  // after the shared options, so it sees their new values
  // D: a Present of the native swapchain, underneath Streamline's (frame generation adds its own, and makes all of them on another
  // thread while the renderer goes on: nothing here may touch the engine's memory or what the renderer's thread uses).
  present_on([](IDXGISwapChain* sc, uint64_t) {
    trace_mark('D');
    aberrant::live_native_present();
    aberrant::probe_present(sc);
  });
}

void features_start() { aberrant::engine_start(); }

}  // namespace th
