#include "rays.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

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
  for (const Target* t : {&kSceneBegin, &kSceneUpdate, &kSceneBuild}) ok &= target_ok(*t);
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

RaysAllowed rays_allowed() {
  if (!g_hooked) return {};
  // Path tracing sets the engine's ray tracing switch too.
  return {g_rt || g_pt, g_pt, g_rr};
}

std::string rays_json() {
  char b[320];
  snprintf(b, sizeof b,
           "{\"hooked\":%s,\"rt\":%s,\"pt\":%s,\"rr\":%s,\"done\":[%u,%u,%u],\"skipped\":[%u,%u,%u],\"second_alone\":%u,\"count\":%llu}",
           g_hooked ? "true" : "false", g_rt ? "true" : "false", g_pt ? "true" : "false", g_rr ? "true" : "false", g_first[0].load(),
           g_first[1].load(), g_first[2].load(), g_skipped[0].load(), g_skipped[1].load(), g_skipped[2].load(), g_alone.load(),
           (unsigned long long)g_count.load());
  return b;
}

}  // namespace aberrant
