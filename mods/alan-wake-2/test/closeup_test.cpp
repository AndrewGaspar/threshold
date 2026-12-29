// Runs src/closeup.cpp and src/framegen.cpp with stand-ins for the game: its cameras, the list of kept textures, the
// view, the settings. The reading itself is tested in stereo_common. Real time passes, so it takes some seconds. Under
// Wine: test/run
#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "closeup.h"
#include "engine.h"
#include "framegen.h"

using namespace overlap;
using namespace th::stereo_common;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

template <typename T>
static void put(uint8_t* p, size_t off, T v) { memcpy(p + off, &v, sizeof v); }

static uint8_t kept[2 * kKeptSize], texture[0x100], pooled[8], ri[0x700];
static const uint8_t* kept_ptr = kept;
static uint32_t kept_count = 2;
static int fg_wanted, fg_mode;
static float near_z = 10;  // what the depth reading gives
static std::vector<uint64_t> asked;
static int cameras_ran, applied_dlss, applied_fsr, applied_other;
static uint64_t f_cameras(const uint8_t*, void* a, void* b, void* c, void* d) {
  CHECK(a == (void*)1 && b == (void*)2 && c == (void*)3 && d == (void*)4);
  return cameras_ran++, 0;
}
static void f_apply(void* r, const uint8_t* s, uint32_t flags) {
  CHECK(flags == 5);
  memcpy(static_cast<uint8_t*>(r) + kRiSettings, s, kSettingsSize);
  fg_wanted = applied_dlss = field<int32_t>(s, kSetDlssFg), applied_fsr = field<int32_t>(s, kSetFsrFg), applied_other = field<int32_t>(s, kSettingsSize - 4);
}
static uint64_t (*cameras)(const uint8_t*, void*, void*, void*, void*) = f_cameras;
static void (*apply)(void*, const uint8_t*, uint32_t) = f_apply;

namespace overlap {
template <> const uint8_t* global<const uint8_t*>(uintptr_t r) { return r == rva::kKeptTextures ? kept_ptr : nullptr; }
template <> uint32_t global<uint32_t>(uintptr_t r) { return r == rva::kKeptTextures + 8 ? kept_count : r == rva::kRenderW ? 1280 : r == rva::kRenderH ? 720 : 0; }
template <> int32_t global<int32_t>(uintptr_t r) { return r == rva::kFgWanted ? fg_wanted : r == rva::kFgMode ? fg_mode : 0; }
bool install(uintptr_t r, void* detour, void** original) {
  if (r == rva::kTimelineCameras) *original = (void*)cameras, cameras = (decltype(cameras))detour;
  else if (r == rva::kApplySettings) *original = (void*)apply, apply = (decltype(apply))detour;
  else return false;
  return true;
}
}  // namespace overlap
namespace th {
void logf(const char*, ...) {}
void* present_queue(IDXGISwapChain*) { return (void*)0x77; }
namespace stereo_common {
bool rows_request(const RowsTexture& l, const void* t, uint32_t w, uint32_t h, ID3D12CommandQueue* q, int rows, uint64_t tag) {
  CHECK(t == texture && w == 1280 && h == 720 && q == (void*)0x77 && rows == 18 && l.resource == 0x70);
  asked.push_back(tag);
  return true;
}
bool rows_result(std::vector<float>& out, int, uint64_t* tag) {  // two updates late
  if (asked.size() < 2) return false;
  *tag = asked[asked.size() - 2], out.assign(100, near_z);
  asked.erase(asked.begin(), asked.end() - 1);
  return true;
}
const char* rows_why() { return "why"; }
}  // namespace stereo_common
}  // namespace th

static uint8_t view[kViewSize];
static double x = 0;  // the camera
static uint8_t cams[4 * 0x10], entity[0x28];
static int steps;
static bool game_runs = true;
// `n` updates of about 10 ms; the last separation.
static double run(int n, const Options& o, bool cut = false) {
  double s = 0;
  for (int i = 0; i < n; i++) {
    if (game_runs) cameras(entity, (void*)1, (void*)2, (void*)3, (void*)4);
    put(view, size_t(kView.view_to_world) + 9 * 8, x);
    bool step;
    s = closeup_separation(o, view, cut && !i, &step);
    steps += step;
    closeup_present(nullptr);
    Sleep(10);
  }
  return s;
}

int main() {
  put(view, size_t(kView.view_to_clip), 1.5), put(view, size_t(kView.view_to_world) + 8 * 8, 1.0);
  put(pooled, 0, texture);
  put<uint64_t>(kept, 0, 1), put(kept, kKeptTexture, pooled);
  put(kept + kKeptSize, 0, kLinearDepthName), put(kept + kKeptSize, kKeptTexture, pooled);
  put(entity, kTimelineCameras, cams), put<uint64_t>(entity, kTimelineIndex, 2);
  auto timeline = [&](uint32_t n) { put(cams, 2 * 0x10 + 8, n); };
  put<uint32_t>(cams, 1 * 0x10 + 8, 7);  // another player's
  closeup_prepare(), closeup_prepare();
  CHECK(cameras != f_cameras);

  Options o;  // 32.5 mm, 4 m, 3 %
  auto percent = [&](double mm, double z) { return mm / 1000 * 1.5 * (1 / z - 1 / 4.0) * 100; };
  CHECK(run(60, o) == 32.5);
  CHECK(steps == 0 && !asked.empty() && cameras_ran == 60);
  // Play: a near thing that stays is followed slowly, up to 2.5 times the limit.
  near_z = 0.4f;
  CHECK(run(20, o) == 32.5);
  double s = run(300, o);
  CHECK(std::fabs(percent(s, 0.4) - 7.5) < 0.2 && steps == 0);
  near_z = 10;
  run(60, o, true);
  // A cutscene: at the cut one step to a careful value, then to what the measured depth allows.
  timeline(1), x = 50, near_z = 0.5f, steps = 0;
  s = run(1, o);
  CHECK(steps == 1 && s < 32.5);
  s = run(80, o);
  CHECK(steps == 1 && std::fabs(percent(s, 0.5) - 3) < 0.1);
  // The engine's cut flag up on every other update while the shot comes nearer: no more than the first is a step.
  near_z = 1.5f, run(120, o), steps = 0;
  for (int i = 0; i < 40; i++) near_z *= 0.97f, s = run(2, o, true);
  CHECK(steps <= 1);
  s = run(60, o);
  CHECK(std::fabs(percent(s, near_z) - 3) < 0.1);
  run(40, o), near_z = 0.5f;
  s = run(120, o);
  CHECK(std::fabs(percent(s, 0.5) - 3) < 0.1);
  // Off: untouched, and nothing is read back.
  Options none = o;
  none.max_crossed = 0;
  asked.clear();
  CHECK(run(5, none) == 32.5 && asked.empty());
  // The timeline lets go: play again, also when the game stops calling.
  run(60, o);
  CHECK(closeup_status().find("cutscene yes") != std::string::npos);
  timeline(0), run(35, o);
  CHECK(closeup_status().find("cutscene no (signal alive)") != std::string::npos);
  timeline(1), run(5, o), game_runs = false, run(35, o);
  CHECK(closeup_status().find("cutscene no (signal silent)") != std::string::npos);
  // No depth texture: said, not used.
  kept_count = 1, asked.clear();
  run(30, o);
  CHECK(asked.empty() && closeup_status().find("no linear depth") != std::string::npos);
  kept_ptr = nullptr, run(15, o);

  // Frame generation.
  uint8_t set[kSettingsSize] = {};
  auto with = [&](int dlss, int fsr) { put(set, kSetDlssFg, dlss), put(set, kSetFsrFg, fsr), put(set, kSettingsSize - 4, 9), apply(ri, set, 5); };
  // Literal offsets, from the game's own code: with the constants alone a wrong one goes unseen (7db69d1 took HDR for FSR's).
  CHECK(kSetDlssFg == 0x80 && kSetFsrFg == 0x84);
  put(set, 0x74, 1);  // HDR
  with(0, 0); CHECK(!framegen_on(ri));
  with(2, 0); CHECK(framegen_on(ri) && applied_dlss == 2);
  with(0, 1); CHECK(framegen_on(ri) && applied_fsr == 1);
  with(0, 0); fg_mode = 1; CHECK(framegen_on(ri));
  fg_mode = 0;
  CHECK(framegen_keep_off() && !framegen_refused());
  with(0, 0); CHECK(!framegen_refused() && applied_other == 9);
  with(3, 0); CHECK(!framegen_on(ri) && !applied_dlss && applied_other == 9);
  with(0, 1); CHECK(!framegen_on(ri) && !applied_fsr);
  CHECK(framegen_refused() == 2 && field<int32_t>(set, kSetFsrFg) == 1);  // the game's own copy stays as it was
  CHECK(field<int32_t>(ri, 0x5d0 + 0x74) == 1);                              // and HDR on

  printf(fails ? "%d checks FAILED\n" : "PASSED\n", fails);
  return fails != 0;
}
