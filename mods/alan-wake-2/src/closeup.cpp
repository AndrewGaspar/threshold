#include "closeup.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/log.h"
#include "core/present.h"
#include "engine.h"
#include "stereo_common/comfort.h"
#include "stereo_common/rows.h"

struct ID3D12CommandQueue;

namespace overlap {
namespace {

using namespace th::stereo_common;

// Runs for each player camera in every update of the game, on a game thread.
constexpr uint64_t kSignalMs = 250;  // a timeline had the camera this recently: a cutscene
std::atomic<uint64_t> g_held_at{0}, g_heard_at{0};
uint64_t (*o_cameras)(const uint8_t*, void*, void*, void*, void*);
uint64_t cameras_hook(const uint8_t* entity, void* a, void* b, void* c, void* d) {
  const uint8_t* active = field<const uint8_t*>(entity, kTimelineCameras);
  const uint64_t i = field<uint64_t>(entity, kTimelineIndex), now = GetTickCount64();
  if (active && field<uint32_t>(active, size_t(i) * 0x10 + 8)) g_held_at = now;
  g_heard_at = now;
  return o_cameras(entity, a, b, c, d);
}
bool recent(uint64_t at) { return at && GetTickCount64() - at < kSignalMs; }

constexpr int kRows = 18, kStep = 32;   // 18 x 60 samples at 1920 wide
constexpr double kNearFraction = 0.05;  // near over 5 % of the picture
constexpr double kPollMs = 100;         // between readings; every update while a new shot has none

stereo_comfort::Limiter g_limit;
uint64_t g_pair = 0, g_want = 0;  // g_want: the update whose depth Present reads
std::atomic<uint32_t> g_read{0}, g_missed{0}, g_limited{0}, g_steps{0}, g_cuts{0}, g_lag{0};
std::atomic<double> g_near{0}, g_mm{0}, g_asked{0};
std::atomic<const char*> g_miss_why{""};

// In some cutscenes the engine's cut flag is up on every other update for seconds, with 3D off too [live, overlap-sync r1].
// Each would throw the shot's depth reading away and restart our history. Only the first of such a series is a
// cut; a camera that jumps meanwhile is one by the limiter's own test.
constexpr double kCutGap = 0.25;  // s without the flag before it counts again
bool new_cut(bool flag, double dt) {
  static double since = 1e9;
  since += dt;
  const bool cut = flag && since >= kCutGap;
  if (flag) since = 0;
  return cut;
}

double seconds() {
  static LARGE_INTEGER freq{}, last{};
  LARGE_INTEGER now;
  if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
  QueryPerformanceCounter(&now);
  const double dt = last.QuadPart ? double(now.QuadPart - last.QuadPart) / double(freq.QuadPart) : 0;
  last = now;
  return dt;
}

// The d3d texture of the last eye's linear depth, in the list of textures the graph keeps (as 0x12ee3b0 looks it up).
const void* linear_depth() {
  auto* list = global<const uint8_t*>(rva::kKeptTextures);
  const uint32_t n = global<uint32_t>(rva::kKeptTextures + 8);
  if (!list || n > 256) return nullptr;
  for (uint32_t i = 0; i < n; i++, list += kKeptSize) {
    auto* pooled = field<const uint8_t*>(list, kKeptTexture);
    if (field<uint64_t>(list, 0) == kLinearDepthName && !field<uint32_t>(list, kKeptKind) && pooled) return field<const void*>(pooled, 0);
  }
  return nullptr;
}

}  // namespace

void closeup_prepare() {
  static const bool ok = install(rva::kTimelineCameras, reinterpret_cast<void*>(cameras_hook), reinterpret_cast<void**>(&o_cameras));
  static bool said = false;
  if (!ok && !said) said = true, TH_LOG("stereo: no cutscene signal: the close-up limit treats cutscenes like play (slow)");
}

double closeup_separation(const Options& o, const void* view, bool cut, bool* step) {
  *step = false;
  const bool on = o.max_crossed > 0;
  const double m00 = field<double>(view, kView.view_to_clip);
  double m[12];
  memcpy(m, static_cast<const uint8_t*>(view) + kView.view_to_world, sizeof m);
  stereo_comfort::Frame f;
  f.id = ++g_pair;
  f.dt = seconds();
  f.separation = o.separation_mm / 1000;
  f.screen = o.convergence_m;
  f.m00 = m00 > 0.05 && m00 < 50 ? m00 : 0;
  for (int k = 0; k < 3; k++) f.pos[k] = m[9 + k], f.fwd[k] = m[6 + k];
  f.cut = new_cut(cut, f.dt);
  f.cinematic = on && recent(g_held_at);
  g_limit.s.max_crossed = o.max_crossed / 100;
  if (on) {
    static std::vector<float> z;
    uint64_t tag = 0;
    if (rows_result(z, kStep, &tag)) {
      g_limit.measured(tag, stereo_comfort::near_depth(z, kNearFraction));
      g_read++;
      g_lag = uint32_t(f.id - tag);
    }
  }
  const double e = g_limit.update(f);
  if (on) {
    static double since = 1e9;  // ms
    since += f.dt * 1000;
    if (g_limit.waiting() || since >= kPollMs) g_want = f.id, since = 0;
    if (g_limit.snapped()) *step = true, g_steps++;
  }
  if (e < f.separation) g_limited++;
  g_near = g_limit.near_m(), g_mm = e * 1000, g_asked = g_limit.requested_disparity() * 100;
  g_cuts = uint32_t(g_limit.cuts());
  return e * 1000;
}

void closeup_present(IDXGISwapChain* sc) {
  const uint64_t want = g_want;
  if (!want) return;
  g_want = 0;
  const void* d = linear_depth();
  if (d && rows_request(kD3dTexture, d, global<uint32_t>(rva::kRenderW), global<uint32_t>(rva::kRenderH),
                        static_cast<ID3D12CommandQueue*>(th::present_queue(sc)), kRows, want))
    return;
  g_miss_why = d ? rows_why() : "no linear depth";
  if (!g_missed++) TH_LOG("stereo: the close-up limit has no depth reading: %s", g_miss_why.load());
}

std::string closeup_status() {
  char b[400];
  snprintf(b, sizeof b,
           "separation %.2f mm, near %.2f m, it asks for %.2f %%, cutscene %s (signal %s), readings %u (%u updates old), missed %u%s%s, "
           "limited in %u updates, steps %u, cuts %u",
           g_mm.load(), g_near.load(), g_asked.load(), recent(g_held_at) ? "yes" : "no", recent(g_heard_at) ? "alive" : "silent", g_read.load(),
           g_lag.load(), g_missed.load(), g_missed ? ": " : "", g_missed ? g_miss_why.load() : "", g_limited.load(), g_steps.load(), g_cuts.load());
  return b;
}

}  // namespace overlap
