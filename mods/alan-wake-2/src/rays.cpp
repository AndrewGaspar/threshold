#include "rays.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <iterator>
#include <mutex>

#include "core/log.h"
#include "engine.h"

namespace overlap {
namespace {

std::atomic<bool> g_rays{false}, g_paths{false}, g_clusters{false}, g_histories{true}, g_tried{false}, g_hooked{false};
// The builder's two calls come from passes of the render's graph, which may run on another thread. The render waits for them.
std::atomic<int> g_call{0};             // 0 = not a pair
std::atomic<uint64_t> g_built_in{0};    // the update whose scene is built, + 1
std::atomic<bool> g_left_out{false};    // this render's prepare was left out, so its queue is too
std::atomic<uint64_t> g_before{0};      // the builder's count of updates, before the pair
std::atomic<uint32_t> g_done{0}, g_skipped{0}, g_alone{0}, g_uneven{0};
std::mutex g_mu;
std::string g_fault;  // why it stays off until an option is set again

bool wanted() { return g_rays || g_paths; }

void (*o_prepare)(void*);
void prepare_hook(void* builder) {
  const int call = g_call;
  const bool out = call == 2 && g_built_in == global<uint64_t>(rva::kFrameCount) + 1;
  g_left_out = out;
  if (out) return;
  if (call == 2) g_alone++;
  o_prepare(builder);
}
void (*o_queue)(void*, void*);
void queue_hook(void* builder, void* fence) {
  if (g_left_out) {
    g_skipped++;
    return;
  }
  o_queue(builder, fence);
  g_done++;
  g_built_in = global<uint64_t>(rva::kFrameCount) + 1;
}

const void* builder_of(const void* ri) { return ri ? field<const void*>(ri, kRiTlasBuilder) : nullptr; }

}  // namespace

void rays_config(const std::string& id, const std::string& v) {
  const bool on = v == "1" || v == "true" || v == "on" || v == "yes";
  if (id == "stereo.ray_clusters") g_clusters = on;
  if (id == "stereo.ray_histories") g_histories = on || v.empty();
  if (id != "stereo.ray_tracing" && id != "stereo.path_tracing") return;
  (id == "stereo.ray_tracing" ? g_rays : g_paths) = on;
  std::lock_guard lk(g_mu);
  g_fault.clear();
}

void rays_prepare() {
  if (!wanted()) return;
  static std::once_flag once;
  std::call_once(once, [] {
    // Both or none: a prepare without its queue, or the other way round, would drop builds.
    const bool ok = function(rva::kRaysPrepare) && function(rva::kRaysQueue) &&
                    install(rva::kRaysPrepare, reinterpret_cast<void*>(prepare_hook), reinterpret_cast<void**>(&o_prepare)) &&
                    install(rva::kRaysQueue, reinterpret_cast<void*>(queue_hook), reinterpret_cast<void**>(&o_queue));
    g_hooked = ok, g_tried = true;
    TH_LOG("rays: one scene build for both eyes: %s", ok ? "ready" : "not possible: a function it needs wasn't recognised");
  });
}

std::string rays_refusal(const void* ri) {
  const bool paths = global<uint8_t>(rva::kPathTracing), recon = global<uint8_t>(rva::kRayRecon);
  if (!global<uint8_t>(rva::kRtScene) && !paths && !recon) return {};
  const std::string on = std::string(paths ? "path tracing" : global<uint8_t>(rva::kRtScene) ? "ray tracing" : "Ray Reconstruction") + " is on";
  if (!(paths ? g_paths : g_rays)) return on + ": turn it off in the game's display settings";
  if (!g_tried) return on + ": getting ready";
  if (!g_hooked) return on + ": the mod can't build one scene for both eyes. Turn it off in the game's display settings";
  if (!builder_of(ri)) return on + ", but its scene isn't there";
  if (global<uint8_t>(rva::kPathReference) || global<uint8_t>(rva::kLightReference) || (paths && global<uint8_t>(rva::kPathReservoirs)))
    return on + ", in a mode that keeps one picture for both eyes";
  if (paths && !recon) return on + " without Ray Reconstruction: turn that on in the game's display settings";
  if (const auto* caps = global<const uint8_t*>(rva::kDeviceCaps); !g_clusters && caps && caps[kCapsClusters])
    return on + ", with NVIDIA's cluster structures, which aren't tested in 3D";
  if (global<uint8_t>(rva::kNrd)) return on + ", with a denoiser that keeps one picture for both eyes: turn Ray Reconstruction on in the game's display settings";
  std::lock_guard lk(g_mu);
  return g_fault;
}

RaysCall::RaysCall(const void* ri, int call) : builder_(g_hooked ? builder_of(ri) : nullptr), call_(call) {
  g_left_out = false;
  if (builder_ && call == 1) g_before = field<uint64_t>(builder_, kTlasUpdates);
  g_call = call;
}
RaysCall::~RaysCall() {
  g_call = 0;
  if (!builder_ || call_ != 2) return;
  const uint64_t steps = field<uint64_t>(builder_, kTlasUpdates) - g_before;
  if (steps <= 1) return;
  g_uneven++;
  std::lock_guard lk(g_mu);
  if (g_fault.empty()) {
    g_fault = "ray tracing is on, and its scene was built " + std::to_string(steps) + " times in one update";
    TH_LOG("rays: %s: no 3D with it until stereo.ray_tracing or stereo.path_tracing is set again", g_fault.c_str());
  }
}

void rays_histories(void** where[kRayHistories]) {
  static_assert(std::size(rva::kRayTextures) == kRayHistories);
  const bool split = wanted() && g_hooked && g_histories;
  for (int i = 0; i < kRayHistories; i++) where[i] = split ? reinterpret_cast<void**>(global_at<uint8_t>(rva::kRayTextures[i])) : nullptr;
}

std::string rays_status() {
  if (!wanted() && !g_tried) return {};
  const auto* caps = global<const uint8_t*>(rva::kDeviceCaps);
  char b[240];
  snprintf(b, sizeof b, "{\"hooked\":%s,\"built\":%u,\"left_out\":%u,\"second_alone\":%u,\"uneven\":%u,\"clusters\":%u,\"nrd\":%u}",
           g_hooked ? "true" : "false", g_done.load(), g_skipped.load(), g_alone.load(), g_uneven.load(), caps ? caps[kCapsClusters] : 0u,
           global<uint8_t>(rva::kNrd));
  return b;
}

}  // namespace overlap
