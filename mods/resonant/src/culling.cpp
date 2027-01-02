#include "culling.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/config.h"
#include "core/log.h"
#include "game.h"

namespace aberrant {
namespace {

using namespace th;

// The mesh engine's cull: (engine, rend::View*, sets, chains, u64 count). Its shaders get the view as a constant block made from
// the matrices in rend::View. A set can bring its own view (shadow cascades): those aren't ours, and aren't shifted.
constexpr Target kCullMeshes{"cull meshes", 0x3127750,
                             "4c 89 4c 24 20 4c 89 44 24 18 48 89 54 24 10 48 89 4c 24 08 53 55 56 57 41 54 41 55 41 56 41 57 48 83 ec 68 "
                             "4d 8b e8 4c 8b e2 4c 8b b4 24 d0 00"};
// The particle engine's: (engine, u8 pass, rend::View*, chain, x). It also sets the view's constants one by one.
constexpr Target kCullParticles{"cull particles", 0x309eb00,
                                "4c 89 4c 24 20 4c 89 44 24 18 48 89 4c 24 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8d ac 24 88 ee ff ff b8 78 12"};
// Checked: the block is made again when the byte at +0x848 is 0, from the matrices at +0x494 and +0x514.
constexpr Target kViewBlock{"a view's constant block", 0x2f2a17c,
                            "48 8b f9 4c 8b 81 40 08 00 00 45 33 f6 4c 8d 3d ?? ?? ?? ?? 4d 85 c0 74 12 44 38 b1 48 08 00 00"};
constexpr Target kBlockWorld{"its world to view", 0x2f2a333, "48 8d 97 94 04 00 00"};
constexpr Target kBlockClip{"its view to clip", 0x2f2a4d6, "48 8d 97 14 05 00 00"};
constexpr Target kViewConstants{"set a view's constants", 0x2f28f00,
                                "48 89 5c 24 10 48 89 74 24 18 48 89 7c 24 20 41 56 48 83 ec 60 c5 f8 29 74 24 50 c5 78 29 44 24 40 48 8b f9"};
// Checked: where a set is told whether to test. It needs the setting, and the last cull to be the last update's: the second render
// of an update finds this update's, and never tests.
constexpr Target kMayTest{"occlusion culling's setting", 0x31259e7, "80 3d 22 34 00 03 00 74 04 b0 01 eb 02 32 c0"};
constexpr uintptr_t kOcclusionSetting = 0x6128e10;  // u8

constexpr size_t kWorldToView = 0x494, kViewToClip = 0x514, kBlockMade = 0x848;  // rend::View: f32 4x4, rows; u8

std::atomic<int> g_mode{1};
std::atomic<uint32_t> g_meshes{0}, g_particles{0}, g_untested{0}, g_strange{0};
std::atomic<float> g_shift{0};
bool g_mesh_hook = false, g_particle_hook = false, g_setting = false;
bool g_ours = false;  // a render with a camera of ours; the renderer's thread only

// x and y of a point's place in the picture are (p * m00 + z * m20) / z. The same places come out of (p + z * m20 / m00) * m00 / z:
// the shift moves from view-to-clip into world-to-view, and the distance stays. For the time of one call.
class Shifted {
 public:
  explicit Shifted(uint8_t* view) : view_(view) {
    memcpy(world_, view + kWorldToView, sizeof world_), memcpy(clip_, view + kViewToClip, sizeof clip_);
    if (clip_[3][3] != 0) return;  // parallel: the test does it right
    const float kx = clip_[2][0] / clip_[0][0], ky = clip_[2][1] / clip_[1][1];
    if (!(std::fabs(clip_[2][3]) > 0.99f && std::fabs(clip_[2][3]) < 1.01f && std::fabs(kx) < 0.5f && std::fabs(ky) < 0.5f) || clip_[0][1] ||
        clip_[1][0]) {
      if (!g_strange++) TH_LOG("culling: a projection it doesn't know: left alone");
      return;
    }
    if (!kx && !ky) return;
    float w[4][4], c[4][4];
    memcpy(w, world_, sizeof w), memcpy(c, clip_, sizeof c);
    for (auto& row : w) row[0] += kx * row[2], row[1] += ky * row[2];
    c[2][0] = c[2][1] = 0;
    put(w, c);
    on_ = true;
    g_shift = kx;
  }
  ~Shifted() {
    if (on_) put(world_, clip_);
  }
  Shifted(const Shifted&) = delete;
  bool on() const { return on_; }

 private:
  void put(const float (&w)[4][4], const float (&c)[4][4]) {
    memcpy(view_ + kWorldToView, w, sizeof w), memcpy(view_ + kViewToClip, c, sizeof c);
    view_[kBlockMade] = 0;
  }
  uint8_t* view_;
  float world_[4][4], clip_[4][4];
  bool on_ = false;
};

using CullMeshes_t = void (*)(void*, uint8_t*, void*, void*, uint64_t);
using CullParticles_t = void (*)(void*, uint8_t, uint8_t*, void*, void*);
CullMeshes_t o_meshes;
CullParticles_t o_particles;

void hk_meshes(void* engine, uint8_t* view, void* sets, void* chains, uint64_t count) {
  const int mode = g_mode;
  if (!g_ours || !view || (mode != 1 && mode != 2)) return o_meshes(engine, view, sets, chains, count);
  Shifted s(view);
  if (s.on()) g_meshes++;
  o_meshes(engine, view, sets, chains, count);
}

void hk_particles(void* engine, uint8_t pass, uint8_t* view, void* chain, void* x) {
  if (!g_ours || !view || g_mode != 2) return o_particles(engine, pass, view, chain, x);
  bool on;
  {
    Shifted s(view);
    on = s.on();
    o_particles(engine, pass, view, chain, x);
  }
  if (!on) return;
  g_particles++;
  target_fn<void (*)(void*)>(kViewConstants)(view);  // it set the changed ones for whatever comes next
}

uint8_t* setting() { return reinterpret_cast<uint8_t*>(game_image().at(kOcclusionSetting)); }
uint8_t g_was = 0;
bool g_off = false;

}  // namespace

CullingRender::CullingRender(bool moved) {
  g_ours = moved;
  if (moved && g_mode == 3 && g_setting && *setting()) g_was = *setting(), *setting() = 0, g_off = true, g_untested++;
}
CullingRender::~CullingRender() {
  g_ours = false;
  if (g_off) *setting() = g_was, g_off = false;
}

void culling_register() {
  cfg_listen("debug.culling", [](const std::string&, const std::string& v) {
    const int m = v.empty() ? 1 : atoi(v.c_str());
    g_mode = m >= 0 && m <= 3 ? m : 1;
  });
}

void culling_install() {
  const bool block = target_ok(kViewBlock) && target_ok(kBlockWorld) && target_ok(kBlockClip);
  g_mesh_hook = block && target_hook(kCullMeshes, (void*)hk_meshes, (void**)&o_meshes);
  g_particle_hook = block && target_ok(kViewConstants) && target_hook(kCullParticles, (void*)hk_particles, (void**)&o_particles);
  g_setting = target_ok(kMayTest);
  if (!g_mesh_hook) TH_LOG("culling: not on this build: small parts of things may be missing in one eye");
}

std::string culling_json() {
  char b[220];
  snprintf(b, sizeof b,
           "{\"mode\":%d,\"hooked\":[%d,%d,%d],\"meshes\":%u,\"particles\":%u,\"untested\":%u,\"strange\":%u,\"shift\":%.5f}", g_mode.load(),
           g_mesh_hook, g_particle_hook, g_setting, g_meshes.load(), g_particles.load(), g_untested.load(), g_strange.load(),
           double(g_shift.load()));
  return b;
}

}  // namespace aberrant
