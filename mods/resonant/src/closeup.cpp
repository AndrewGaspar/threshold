#include "closeup.h"

#include <windows.h>
#include <d3d12.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/log.h"
#include "game.h"
#include "markers.h"
#include "stereo_common/comfort.h"
#include "stereo_common/rows.h"

namespace aberrant {
namespace {

using namespace th;

// coregame's timeline_cinematics_control system: runs in every update of the game and leaves in its first
// argument whether a cinematic is on (+0), the HUD hidden (+1) and the player's controls taken away (+2).
constexpr Target kCinematics{"cinematics control", 0x18c5f20,
                             "4c 8b dc 55 56 57 41 54 41 56 41 57 48 81 ec 88 00 00 00 0f b6 69 03 4c 8b f1 c6 41 03 00 "
                             "4c 8b e2 66 c7 41 01 00 00 41 8b 80 38 03 00 00"};
constexpr uint64_t kSignalMs = 500;  // without a word from it this long: play
std::atomic<uint64_t> g_cinematic_at{0};
std::atomic<int> g_cinematic{0}, g_heard{0};  // bits: 1 a cinematic, 2 no controls, 4 HUD hidden (status only)

uintptr_t (*o_cinematics)(uint8_t*, void*, void*, void*);
uintptr_t hk_cinematics(uint8_t* env, void* a, void* b, void* c) {
  uintptr_t r = o_cinematics(env, a, b, c);
  const int now = (env[0] ? 1 : 0) | (env[2] ? 2 : 0) | (env[1] ? 4 : 0);
  g_cinematic = now;
  g_heard |= now;
  g_cinematic_at = GetTickCount64();
  return r;
}
bool cinematic() { return (g_cinematic & 3) && GetTickCount64() - g_cinematic_at < kSignalMs; }

constexpr int kRows = 18, kStep = 32;   // 18 x 60 samples at 1920x1080
constexpr int kFiner = 4, kFineStep = 4;  // for the markers: four times the rows, eight times the columns, every pair
markers::Grid g_grid;
constexpr double kNearFraction = 0.05;  // near over 5 % of the picture
constexpr double kPollMs = 100;         // between readings; every pair while a new shot has none

// The renderer's thread only, but for the atomics of the status.
stereo_comfort::Limiter g_limit;
uint64_t g_pair = 0, g_want = 0;  // g_want: the pair whose depth is read after its present
std::atomic<uint32_t> g_read{0}, g_missed{0}, g_limited{0}, g_steps{0}, g_cuts{0}, g_lag{0};
std::atomic<double> g_near{0}, g_mm{0}, g_asked{0};
std::atomic<const char*> g_miss_why{""};

double seconds() {
  static LARGE_INTEGER freq{}, last{};
  LARGE_INTEGER now;
  if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
  QueryPerformanceCounter(&now);
  double dt = last.QuadPart ? double(now.QuadPart - last.QuadPart) / double(freq.QuadPart) : 0;
  last = now;
  return dt;
}

// The d3d texture of the last eye's linear depth, in the list of textures the graph keeps.
const void* linear_depth() {
  struct {
    const uint8_t* list;
    uint32_t count, capacity;
  } kept = global<decltype(kept)>(kGraphKept);
  if (!kept.list || kept.count > 256) return nullptr;
  for (uint32_t i = 0; i < kept.count; i++) {
    const uint8_t* e = kept.list + i * kKeptSize;
    uint64_t name;
    uint32_t type;
    void *const* texture;
    memcpy(&name, e + kKeptName, 8), memcpy(&type, e + kKeptType, 4), memcpy(&texture, e + kKeptTexture, 8);
    if (name == kLinearDepthName && type == 1 && texture) return *texture;
  }
  return nullptr;
}

}  // namespace

void closeup_install() {
  if (!target_hook(kCinematics, (void*)hk_cinematics, (void**)&o_cinematics))
    TH_LOG("stereo: no cutscene signal: the close-up limit treats cutscenes like play (slow)");
}

int closeup_signal() { return g_cinematic; }

double closeup_separation(const stereo_common::Options& o, const uint8_t* view, bool cut, bool* step) {
  *step = false;
  const bool on = o.max_crossed > 0;
  double m00, m[12];
  memcpy(&m00, view + kView.view_to_clip, sizeof m00);
  memcpy(m, view + kView.view_to_world, sizeof m);
  stereo_comfort::Frame f;
  f.id = ++g_pair;
  f.dt = seconds();
  f.separation = o.separation_mm / 1000;
  f.screen = o.convergence_m;
  f.m00 = m00 > 0.05 && m00 < 50 ? m00 : 0;
  for (int k = 0; k < 3; k++) f.pos[k] = m[9 + k], f.fwd[k] = m[6 + k];
  f.cut = cut;
  f.cinematic = on && cinematic();
  g_limit.s.max_crossed = o.max_crossed / 100;
  if (on || markers_reading()) {
    static std::vector<float> z;
    uint64_t tag = 0;
    if (stereo_common::rows_result(g_grid.z, kFineStep, &tag)) {
      g_grid.rows = kRows * kFiner, g_grid.cols = int(g_grid.z.size()) / g_grid.rows, g_grid.pair = tag;
      z.clear();
      for (int r = kFiner / 2; r < g_grid.rows; r += kFiner)
        for (int c = 0; c < g_grid.cols; c += kStep / kFineStep) z.push_back(g_grid.at(r, c));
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
  if (markers_reading()) g_want = f.id;
  if (e < f.separation) g_limited++;
  g_near = g_limit.near_m(), g_mm = e * 1000, g_asked = g_limit.requested_disparity() * 100;
  g_cuts = uint32_t(g_limit.cuts());
  return e * 1000;
}

const markers::Grid& closeup_grid() { return g_grid; }

// Not in the swapchain's Present: with frame generation Streamline calls that on a thread of its own, at any time in the next
// update, when the engine makes its list anew and the numbers read here may be in use.
void closeup_presented() {
  const uint64_t want = g_want;
  if (!want) return;
  g_want = 0;
  const void* d = linear_depth();
  if (d && stereo_common::rows_request(kD3dTexture, d, global<uint32_t>(kRenderSize), global<uint32_t>(kRenderSize + 4),
                        engine_queue(), kRows * kFiner, want))
    return;
  g_miss_why = d ? stereo_common::rows_why() : "no linear depth";
  if (!g_missed++) TH_LOG("stereo: the close-up limit has no depth reading: %s", g_miss_why.load());
}

std::string closeup_json() {
  char b[400];
  snprintf(b, sizeof b,
           "{\"separation_mm\":%.2f,\"near_m\":%.2f,\"asked_percent\":%.2f,\"cinematic\":%s,\"signal\":%d,\"signals_seen\":%d,"
           "\"signal_alive\":%s,\"readings\":%u,\"missed\":%u,\"missed_why\":\"%s\",\"lag\":%u,\"limited\":%u,\"steps\":%u,\"cuts\":%u}",
           g_mm.load(), g_near.load(), g_asked.load(), cinematic() ? "true" : "false", g_cinematic.load(), g_heard.load(),
           GetTickCount64() - g_cinematic_at < kSignalMs ? "true" : "false", g_read.load(), g_missed.load(),
           g_miss_why.load(), g_lag.load(), g_limited.load(), g_steps.load(), g_cuts.load());
  return b;
}

}  // namespace aberrant
