// Offline scenarios for src/features/stereo/comfort.h (the close-up limit): the separation it settles on and
// how often it asks for a history reset, without the game.
//   g++ -std=c++20 -O1 -Isrc/features/stereo tools/stereo-comfort-sim.cpp -o /tmp/sim && /tmp/sim
// 60 updates/s, 32.5 mm, screen at 4 m, limit 3 %, depth readbacks 2 frames late. "swings" counts reversals
// of direction larger than 0.5 mm; the first 2 s of play are left out of range and swings.
#include <cstdio>
#include <functional>

#include "comfort.h"
#ifdef OLD_HEADER
#include OLD_HEADER
#endif

struct In {
  double z = 3, m00 = 1.57, x = 0;
  bool cut = false, cine = false, unreadable = false;
  double dt = 1.0 / 60;
};
using Scene = std::function<In(double t, int i)>;

template <class L, class F>
void run(const char* tag, double secs, double from, const Scene& scene) {
  L lim;
  std::vector<In> in;
  double lo = 1, hi = 0, last = 0, ext = 0, t = 0;
  int resets = 0, cuts = 0, swings = 0, dir = 0;
  for (int i = 0; t < secs; i++) {
    in.push_back(scene(t, i));
    const In& c = in.back();
    F f;
    f.id = uint64_t(i) + 1;
    f.dt = c.dt;
    t += c.dt;
    f.separation = 0.0325, f.screen = 4, f.m00 = c.m00, f.pos[0] = c.x, f.cut = c.cut;
    if constexpr (requires { f.cinematic; }) f.cinematic = c.cine;
    if (i >= 2 && !in[size_t(i) - 2].unreadable) lim.measured(uint64_t(i) - 1, in[size_t(i) - 2].z);
    double e = lim.update(f) * 1000;
    if (t < from) {
      last = ext = e;
      continue;
    }
    cuts += c.cut;
    resets += lim.snapped() && !c.cut;  // on an engine cut history is reset anyway
    lo = std::min(lo == 1 ? e : lo, e), hi = std::max(hi, e);
    if (dir >= 0 && e < ext - 0.5) swings += dir > 0, dir = -1, ext = e;
    else if (dir <= 0 && e > ext + 0.5) swings += dir < 0, dir = 1, ext = e;
    else if (dir > 0) ext = std::max(ext, e);
    else if (dir < 0) ext = std::min(ext, e);
    last = e;
  }
  printf("  %-6s %4.1f to %4.1f mm, end %4.1f, swings %2d, engine cuts %2d, extra resets %2d\n", tag, lo, hi, last, swings, cuts, resets);
}

void scenario(const char* name, double secs, const Scene& s, double from = 2) {
  printf("%s\n", name);
#ifdef OLD_HEADER
  run<old_comfort::Limiter, old_comfort::Frame>("before", secs, from, s);
#endif
  run<stereo_comfort::Limiter, stereo_comfort::Frame>("after", secs, from, s);
}

int main() {
  auto every = [](double t, double period, double len) { return std::fmod(t, period) < len; };
  for (double len : {0.1, 0.2, 0.3}) {
    char n[80];
    snprintf(n, sizeof n, "thrown object at 0.5 m for %.1f s, every 2 s", len);
    scenario(n, 30, [=](double t, int) { return In{.z = t > 3 && every(t, 2, len) ? 0.5 : 2.5}; });
  }
  scenario("thrown objects at 0.5 m for 0.3 s, every 0.7 s", 30,
           [=](double t, int) { return In{.z = t > 3 && every(t, 0.7, 0.3) ? 0.5 : 2.5}; });
  scenario("held object floating at 0.8 m (+-0.1, 0.7 Hz) for 2 s, thrown, every 5 s", 40, [=](double t, int) {
    return In{.z = t > 3 && every(t, 5, 2) ? 0.8 + 0.1 * std::sin(t * 4.4) : 2.5};
  });
  scenario("walking along a wall, 0.7-1.1 m with gaps to 3 m (0.4 s every 2.5 s)", 40, [=](double t, int) {
    return In{.z = t < 3 || every(t, 2.5, 0.4) ? 3 : 0.9 + 0.2 * std::sin(t * 1.9) * std::cos(t * 7)};
  });
  for (double hz : {1.0, 0.5, 0.25}) {
    char n[80];
    snprintf(n, sizeof n, "sway 0.8-1.2 m at %.2f Hz", hz);
    scenario(n, 40, [=](double t, int) { return In{.z = 1 + 0.2 * std::sin(t * 6.2832 * hz)}; }, 8);
  }
  scenario("aiming 1.5 s every 8 s: her back at 0.88 m, m00 1.86", 40, [=](double t, int) {
    bool aim = t > 3 && every(t, 8, 1.5);
    return In{.z = aim ? 0.88 : 2.4, .m00 = aim ? 1.86 : 1.43};
  });
  scenario("standing against something at 0.35 m for 4 s, every 15 s", 45,
           [=](double t, int) { return In{.z = t > 3 && every(t, 15, 4) ? 0.35 : 2.4}; });
  scenario("engine cut in play (teleport), 2.5 m", 10, [](double t, int i) { return In{.z = 2.5, .x = t > 5 ? 50. : 0, .cut = i == 300}; });
  auto srs = [](double t, int i, bool flag) {  // A 2.2 s, B 2.8 s, m00 3.1, faces at 1.0 / 1.4 m
    double u = std::fmod(t, 5);
    static bool b = false;
    bool now = u >= 2.2, cut = i > 0 && now != b;
    b = now;
    return In{.z = now ? 1.4 : 1.0, .m00 = 3.1, .x = now ? 3. : 0, .cut = cut && flag, .cine = true};
  };
  scenario("shot/reverse shot, engine cuts every 2.2/2.8 s, m00 3.1", 30, [=](double t, int i) { return srs(t, i, true); });
  scenario("the same, cuts the engine does not report", 30, [=](double t, int i) { return srs(t, i, false); });
  scenario("cuts every 2.5 s to shots never seen before, near 0.6-3 m, m00 2-4", 30, [](double t, int i) {
    static int n0 = 0;
    int n = int(t / 2.5);
    bool cut = i > 0 && n != n0;
    n0 = n;
    return In{.z = 0.6 + (n * 7 % 5) * 0.6, .m00 = 2 + (n * 3 % 5) * 0.5, .x = n * 5., .cut = cut, .cine = true};
  });
  scenario("slow push-in 3 to 0.6 m over 8 s, m00 2 to 4 (cinematic)", 14, [](double t, int) {
    double k = std::clamp((t - 3) / 8, 0., 1.);
    return In{.z = 3 - 2.4 * k, .m00 = 2 + 2 * k, .cine = true};
  });
  scenario("cinematic cuts with unreadable depth", 20, [](double t, int i) {
    return In{.x = double(int(t / 2.5)), .cut = i > 0 && i % 150 == 0, .cine = true, .unreadable = true};
  });
  scenario("conversation ends with a cut one frame before control returns", 14, [](double, int i) {
    return In{.z = i < 300 ? 1. : 2.5, .m00 = i < 300 ? 3.1 : 1.57, .x = i < 300 ? 0. : 3, .cut = i == 300, .cine = i <= 300};
  });
}
