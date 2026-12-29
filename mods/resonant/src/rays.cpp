#include "rays.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

#include "core/config.h"
#include "core/hook.h"
#include "core/log.h"
#include "game.h"
#include "pair.h"

namespace aberrant {
namespace {

using namespace th;

// The scene builder, *(renderer + 0x310). Each render calls these in this order. They count renders: a mesh's
// structure is built in one, its compacted size read back exactly two later (0x304a970), its memory freed one after that.
// The wait and submission (0x3042ad0) stays: its lists are empty after the first eye, and the fence it waits for is passed.
//   (builder): gives back the instances that the last render dropped
constexpr Target kSceneBegin{"ray scene: begin", 0x3040040,
                             "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 48 89 7c 24 20 41 56 48 83 ec 20 48 8b f1 48 8b 99 00 03 00 00"};
//   (builder): empties the lists of builds and compactions, uses up the marks of what changed, fills them again
constexpr Target kSceneUpdate{"ray scene: update", 0x30411a0,
                              "48 8b c4 53 56 57 41 54 41 55 41 56 41 57 48 81 ec 00 01 00 00 c5 f8 29 70 b8 c5 f8 29 78 a8 4c 8b f1"};
//   (builder, fence to wait for, camera position): counts the render, starts the jobs that record the builds
constexpr Target kSceneBuild{"ray scene: build", 0x3042820,
                             "48 89 5c 24 20 4c 89 44 24 18 48 89 54 24 10 55 56 57 41 54 41 55 41 56 41 57 48 81 ec 80 00 00 00 48 8b e9 48 8b 81 50 05 00 00"};
constexpr size_t kRenderCount = 0x550;  // u64, in the builder

// Textures of the engine's pool, kept in globals from one frame to the next: every such global there is (each has an exit
// function that gives it back to the pool), but the one of a pass that is off (0x6112088). A pass makes the one it misses, and a
// new one when the size changed; the engine drops them with the passes' objects (0x304f210, 0x300a2e2).
constexpr uintptr_t kKept[] = {
    0x611fcc0, 0x611fcc8,  // direct light, in-house denoiser: diffuse, and its second one
    0x611fd00, 0x611fd08,  //   specular
    0x611fd58, 0x6120240,  //   moments, gradients
    0x61196e0, 0x61196e8,  // reflections: input, output
    0x6119b10,             // indirect diffuse
};
//   (texture): back to the pool
constexpr Target kGiveBack{"give back a texture", 0x2ff9600,
                           "48 85 c9 0f 84 7f 00 00 00 48 89 5c 24 10 48 89 6c 24 18 48 89 74 24 20 57 41 56 41 57 48 83 ec 20 48 8b f1 4c 8b 3d"};
void* g_other[std::size(kKept)]{};  // the eye's that isn't rendering
void* g_left[std::size(kKept)]{};   // what the last pair left in the globals
bool g_own = false;                 // in this pair
std::atomic<uint32_t> g_given_back{0};

enum { kBegin, kUpdate, kBuild, kSteps };
std::atomic<bool> g_rt{false}, g_pt{false}, g_rr{false}, g_hooked{false};
std::atomic<uint64_t> g_built_in{0};  // the update whose first eye built the scene, + 1
std::atomic<uint32_t> g_first[kSteps]{}, g_skipped[kSteps]{}, g_alone{0};
std::atomic<uint64_t> g_count{0};

// The second eye of an update whose first eye built. If that one didn't, the second does the engine's work as usual.
bool skip(int step) {
  const int eye = pair_eye();
  if (eye != 2) {
    g_first[step]++;
    return false;
  }
  if (g_built_in != global<uint64_t>(kUpdateNumber) + 1) {
    g_alone++;
    return false;
  }
  g_skipped[step]++;
  return true;
}

void (*o_begin)(void*);
void hk_begin(void* self) {
  if (!skip(kBegin)) o_begin(self);
}
void (*o_update)(void*);
void hk_update(void* self) {
  if (!skip(kUpdate)) o_update(self);
}
void (*o_build)(void*, void*, const float*);
void hk_build(void* self, void* fence, const float* camera) {
  if (skip(kBuild)) return;
  o_build(self, fence, camera);
  uint64_t n;
  memcpy(&n, static_cast<uint8_t*>(self) + kRenderCount, sizeof n);
  g_count = n;
  if (pair_eye() == 1) g_built_in = global<uint64_t>(kUpdateNumber) + 1;
}

}  // namespace

void rays_register() {
  cfg_listen("debug.rays3d", [](const std::string&, const std::string& v) {
    bool rt = false, pt = false, rr = false;
    for (size_t at = 0; at <= v.size() && !v.empty();) {
      size_t end = std::min(v.find(',', at), v.size());
      const std::string w = v.substr(at, end - at);
      if (w == "rt") rt = true;
      else if (w == "pt") pt = true;
      else if (w == "rr") rr = true;
      else {
        TH_LOG("rays: \"%s\" isn't known (rt, pt, rr): ray tracing stays refused in 3D", w.c_str());
        rt = pt = rr = false;
        break;
      }
      at = end + 1;
    }
    g_rt = rt, g_pt = pt, g_rr = rr;
    if (rt || pt || rr) TH_LOG("rays: UNTESTED, may hang the graphics card: 3D allowed with%s%s%s", rt ? " ray tracing" : "", pt ? " path tracing" : "", rr ? " Ray Reconstruction" : "");
  });
}

void rays_install() {
  static bool tried = false;
  if (tried || !(g_rt || g_pt || g_rr)) return;
  tried = true;
  bool ok = true;
  for (const Target* t : {&kSceneBegin, &kSceneUpdate, &kSceneBuild, &kGiveBack}) ok &= target_ok(*t);
  if (ok) {
    hook_batch_begin();
    ok = target_hook(kSceneBegin, (void*)hk_begin, (void**)&o_begin);
    ok &= target_hook(kSceneUpdate, (void*)hk_update, (void**)&o_update);
    ok &= target_hook(kSceneBuild, (void*)hk_build, (void**)&o_build);
    hook_batch_end();
  }
  g_hooked = ok;
  TH_LOG("rays: one scene build for both eyes %s", ok ? "available" : "off (a hook is missing): ray tracing stays refused in 3D");
}

// The engine dropped its own (settings changed): the other eye's are of the same old kind.
void rays_pair_begin() {
  g_own = g_hooked && (g_rt || g_pt || g_rr);
  for (size_t i = 0; i < std::size(kKept); i++) {
    if (g_other[i] && (!g_own || (g_left[i] && !global<void*>(kKept[i])))) {
      target_fn<void (*)(void*)>(kGiveBack)(std::exchange(g_other[i], nullptr));
      g_given_back++;
    }
    g_left[i] = nullptr;
  }
}
void rays_swap() {
  if (!g_own) return;
  for (size_t i = 0; i < std::size(kKept); i++) {
    void* mine = global<void*>(kKept[i]);
    set_global(kKept[i], g_other[i]);
    g_other[i] = mine;
  }
}
void rays_pair_end() {
  if (!g_own) return;
  for (size_t i = 0; i < std::size(kKept); i++) g_left[i] = global<void*>(kKept[i]);
}

RaysAllowed rays_allowed() {
  if (!g_hooked) return {};
  // Path tracing sets the engine's ray tracing switch too.
  return {g_rt || g_pt, g_pt, g_rr};
}

std::string rays_json() {
  char b[320];
  snprintf(b, sizeof b,
           "{\"hooked\":%s,\"rt\":%s,\"pt\":%s,\"rr\":%s,\"done\":[%u,%u,%u],\"skipped\":[%u,%u,%u],\"second_alone\":%u,\"given_back\":%u,\"count\":%llu}",
           g_hooked ? "true" : "false", g_rt ? "true" : "false", g_pt ? "true" : "false", g_rr ? "true" : "false", g_first[0].load(),
           g_first[1].load(), g_first[2].load(), g_skipped[0].load(), g_skipped[1].load(), g_skipped[2].load(), g_alone.load(), g_given_back.load(),
           (unsigned long long)g_count.load());
  return b;
}

}  // namespace aberrant
