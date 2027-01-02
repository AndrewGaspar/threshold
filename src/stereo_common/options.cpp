#include "stereo_common/options.h"

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <string>

#include "core/config.h"
#include "core/log.h"

namespace th::stereo_common {
namespace {

unsigned g_supported = 0;
std::atomic<Mode> g_mode{Mode::off};
std::atomic<double> g_sep{Options{}.separation_mm}, g_conv{Options{}.convergence_m}, g_crossed{Options{}.max_crossed};
std::atomic<bool> g_swap{false}, g_output_fixed{false};
std::atomic<Output> g_output{Options{}.output};

void set_output(const std::string& v) {
  Output o = v == "sbs" ? Output::sbs : Output::hsbs;
  if (!v.empty() && v != output_name(o)) TH_LOG("stereo: output \"%s\" isn't available in this version: hsbs", v.c_str());
  if (o == g_output) return;
  if (g_output_fixed) TH_LOG("stereo: output %s takes effect at the next launch", output_name(o));
  else g_output = o;
}

Mode parse_mode(const std::string& v) {
  Mode m = Mode::off;
  for (Mode c : {Mode::off, Mode::left, Mode::right, Mode::sbs, Mode::automatic})
    if (v == mode_name(c)) m = c;
  if ((m == Mode::off && !v.empty() && v != "off") || (m != Mode::off && !(g_supported & mode_bit(m)))) {
    TH_LOG("stereo: mode \"%s\" isn't available in this version: off", v.c_str());
    return Mode::off;
  }
  return m;
}

// A number in [lo, hi]; `def` when the text isn't one.
double parse_num(const std::string& id, const std::string& v, double lo, double hi, double def) {
  char* end = nullptr;
  double x = strtod(v.c_str(), &end);
  if (end == v.c_str() || !std::isfinite(x)) x = def;
  double y = x < lo ? lo : x > hi ? hi : x;
  if (y != x) TH_LOG("stereo: %s = %s is out of range: %g", id.c_str(), v.c_str(), y);
  return y;
}

}  // namespace

const char* mode_name(Mode m) {
  switch (m) {
    case Mode::left: return "left";
    case Mode::right: return "right";
    case Mode::sbs: return "sbs";
    case Mode::automatic: return "auto";
    default: return "off";
  }
}

void options_register(unsigned modes_supported) {
  g_supported = modes_supported;
  cfg_listen("stereo.", [](const std::string& id, const std::string& v) {
    if (id == "stereo.mode") g_mode = parse_mode(v);
    else if (id == "stereo.separation") g_sep = parse_num(id, v, 0, 1000, Options{}.separation_mm);
    else if (id == "stereo.convergence") g_conv = parse_num(id, v, 0, 1000, Options{}.convergence_m);
    else if (id == "stereo.max_crossed") g_crossed = parse_num(id, v, 0, 10, Options{}.max_crossed);
    else if (id == "stereo.swap_eyes") g_swap = v == "1" || v == "true" || v == "on" || v == "yes";
    else if (id == "stereo.output") set_output(v);
  });
}

Options options() { return {g_mode.load(), g_sep.load(), g_conv.load(), g_swap.load(), g_output.load(), g_crossed.load()}; }

Output options_latch_output() {
  g_output_fixed = true;
  return g_output;
}

const char* output_name(Output o) { return o == Output::sbs ? "sbs" : "hsbs"; }

int mode_eye(Mode m) { return m == Mode::left ? -1 : m == Mode::right ? 1 : 0; }

double eye_offset_m(const Options& o, int eye) {
  double e = o.separation_mm / 1000.0 * eye;
  return o.swap ? -e : e;
}

}  // namespace th::stereo_common
