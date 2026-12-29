// Overlap: Alan Wake II in stereoscopic 3D, first two steps.
//  1. trace.enabled = 1: which calls make up a frame, on which threads; the view; the renderer's
//     flags; whether the presents that reach our dxgi are the game's. Reads only.
//  2. stereo.mode = left | right: the world is rendered from a copy of the game's view moved to that
//     eye. One render per frame, one eye at a time.
// Nothing in the game is hooked until one of the two is switched on. Once hooked, the hooks stay and
// pass straight through while both are off.
#include <windows.h>

#include <dxgi.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "core/config.h"
#include "core/hook.h"
#include "core/log.h"
#include "core/present.h"
#include "core/product.h"
#include "engine.h"
#include "stereo_common/calltrace.h"
#include "stereo_common/options.h"

namespace overlap {
namespace {

using namespace th::stereo_common;

// The four arguments cover every hooked function; rax is passed on although no caller uses it.
using Fn1 = uint64_t (*)(void*);
using Fn4 = uint64_t (*)(void*, void*, void*, void*);
Fn4 o_frame, o_world;
Fn1 o_hud, o_end, o_present;

// What the hooks saw last, for the reporter thread and the log.
struct Seen {
  uint32_t temporal = 0, temporal_step = 0;
  uint64_t frame = 0;
  uint32_t static_builds = 0, compactions = 0, skinned_builds = 0;
  uint64_t tlas_updates = 0, tlas_step = 0;
  bool tlas = false;
  uint64_t engine_presents = 0;
  void* game_sc = nullptr;     // the IDXGISwapChain the game calls
  std::string game_sc_module;  // whose Present that is
  uint64_t core_presents = 0;
  void* core_sc = nullptr;  // the swapchain whose Present our dxgi hooks saw
  DWORD core_thread = 0;
  std::string eye = "game camera";
};
std::mutex g_mu;
Seen g_seen;

// ---- step 2: the eye's view

// The engine keeps the view's address in a global during the call, and work it queued could read it
// later, so copies outlive the call by several frames.
constexpr unsigned kCopies = 16;
struct alignas(64) ViewCopy {
  uint8_t b[(kViewSize + 63) & ~size_t(63)];
};
ViewCopy g_copies[kCopies];
std::atomic<unsigned> g_next{0};

const double* row(const void* view, int matrix, int i, int cols) {
  return reinterpret_cast<const double*>(static_cast<const uint8_t*>(view) + matrix) + i * cols;
}

void set_eye(const std::string& s) {
  static ULONGLONG logged = 0;  // under g_mu; at most a line a second, should the numbers wobble
  {
    std::lock_guard lk(g_mu);
    if (g_seen.eye == s) return;
    ULONGLONG now = GetTickCount64();
    if (logged && now - logged < 1000) return;  // still different next frame: logged then
    logged = now;
    g_seen.eye = s;
  }
  TH_LOG("stereo: rendering %s", s.c_str());
}

// The view to render with: the game's own, or a moved copy.
const void* eye_view(const void* game, const Options& o, int eye) {
  std::string why;
  if (!view_check(game, kView, &why)) {
    set_eye("the game camera: its view failed the check (" + why + ")");
    return game;
  }
  void* copy = g_copies[g_next.fetch_add(1) % kCopies].b;
  memcpy(copy, game, kViewSize);
  view_bias(copy, kView, eye_offset_m(o, eye), o.convergence_m);
  return copy;
}

// The renderer's main view after the call, against the game's: did the moved camera arrive?
void report_eye(const void* ri, const uint8_t* game, const Options& o, int eye) {
  const void* main = field<const void*>(ri, kRiMainView);
  if (!main) return;
  const double *r = row(game, kView.view_to_world, 0, 3), *p = row(game, kView.view_to_world, 3, 3);
  const double* q = row(main, kView.view_to_world, 3, 3);
  double along = 0, len = 0;
  for (int i = 0; i < 3; i++) along += (q[i] - p[i]) * r[i], len += (q[i] - p[i]) * (q[i] - p[i]);
  len = std::sqrt(len);
  char b[256];
  // Rounded to 0.1 mm: the line is logged when it changes.
  snprintf(b, sizeof b, "%s eye: asked %+.4f m, renderer's main view moved %+.4f m along right, %.4f m in all; convergence %g m",
           eye < 0 ? "left" : "right", eye_offset_m(o, eye), along, len, o.convergence_m);
  set_eye(b);
}

// ---- hooks

uint64_t frame_hook(void* ri, void* params, void* view, void* captures) {
  if (!trace_active()) return o_frame(ri, params, view, captures);
  uint32_t temporal = global<uint32_t>(rva::kTemporalFrame);
  trace_cut(global<uint8_t>(rva::kCameraCut));
  trace_enter('F', field<uint8_t>(params, kParamsWorld), field<uint8_t>(params, kParamsHud));
  uint64_t r = o_frame(ri, params, view, captures);
  trace_leave('F');
  const void* tlas = field<const void*>(ri, kRiTlasBuilder);
  std::lock_guard lk(g_mu);
  Seen& s = g_seen;
  s.temporal_step = temporal - s.temporal;
  s.temporal = temporal;
  s.frame = global<uint64_t>(rva::kFrameCount);
  s.tlas = tlas != nullptr;
  if (tlas) {
    s.static_builds = field<uint32_t>(tlas, kTlasStaticBuilds);
    s.compactions = field<uint32_t>(tlas, kTlasCompactions);
    s.skinned_builds = field<uint32_t>(tlas, kTlasSkinnedBuilds);
    uint64_t n = field<uint64_t>(tlas, kTlasUpdates);
    s.tlas_step = n - s.tlas_updates;
    s.tlas_updates = n;
  }
  return r;
}

uint64_t world_hook(void* ri, void* view, void* light, void* capture) {
  const Options o = options();
  const int eye = mode_eye(o.mode);
  if (view) trace_view(view, kView);  // the game's own, before any move
  if (!view || !eye) {
    if (view) set_eye("the game camera");
    trace_enter('W');
    uint64_t r = o_world(ri, view, light, capture);
    trace_leave('W');
    return r;
  }
  // The game may change its view while the world renders: compare against what it was.
  alignas(16) uint8_t before[kViewSize];
  memcpy(before, view, kViewSize);
  const void* v = eye_view(view, o, eye);
  trace_enter('W');
  uint64_t r = o_world(ri, const_cast<void*>(v), light, capture);
  trace_leave('W');
  if (v != view) report_eye(ri, before, o, eye);
  return r;
}

uint64_t hud_hook(void* ri) {
  trace_enter('H');
  uint64_t r = o_hud(ri);
  trace_leave('H');
  return r;
}

uint64_t end_hook(void* ri) {
  trace_enter('E');
  uint64_t r = o_end(ri);
  trace_leave('E');
  return r;
}

uint64_t present_hook(void* obj) {
  if (!trace_active()) return o_present(obj);
  void* impl = obj ? field<void*>(obj, 0) : nullptr;
  void* sc = impl ? field<void*>(impl, 8) : nullptr;
  {
    std::lock_guard lk(g_mu);
    g_seen.engine_presents++;
    if (sc && sc != g_seen.game_sc) {
      g_seen.game_sc = sc;
      g_seen.game_sc_module = module_of(field<void*>(field<void*>(sc, 0), 8 * sizeof(void*)));  // IDXGISwapChain::Present
    }
  }
  trace_enter('P');
  uint64_t r = o_present(obj);
  trace_leave('P');
  trace_update_end();
  return r;
}

// ---- the reporter's lines (its own thread, once a second)

void extra(std::vector<std::string>& kv) {
  Seen s;
  {
    std::lock_guard lk(g_mu);
    s = g_seen;
  }
  static uint64_t p_engine, p_core;
  char b[512];
  auto add = [&](auto... a) {
    snprintf(b, sizeof b, a...);
    kv.push_back(b);
  };
  add("frame=temporal %u (step %u), counter %llu", s.temporal, s.temporal_step, (unsigned long long)s.frame);
  add("eye=%s", s.eye.c_str());
  if (s.tlas)
    add("rt.builds=static %u, compactions %u, skinned %u, updates %llu (step %llu)", s.static_builds, s.compactions,
        s.skinned_builds, (unsigned long long)s.tlas_updates, (unsigned long long)s.tlas_step);
  add("presents=engine %llu, reached our dxgi %llu (last second %llu, %llu), on thread %lu",
      (unsigned long long)s.engine_presents, (unsigned long long)s.core_presents,
      (unsigned long long)(s.engine_presents - p_engine), (unsigned long long)(s.core_presents - p_core), s.core_thread);
  p_engine = s.engine_presents, p_core = s.core_presents;
  add("swapchain=game %p Present in %s; ours %p%s", s.game_sc, s.game_sc_module.c_str(), s.core_sc,
      s.game_sc && s.game_sc == s.core_sc ? " (the same)" : "");
  add("flags=pt %u, rt %u, fg %d, dlss %u, rr %u, aa %d, sl viewport %u, render %dx%d, output %dx%d",
      global<uint8_t>(rva::kPathTracing), global<uint8_t>(rva::kRtScene), global<int32_t>(rva::kFgMode),
      global<uint8_t>(rva::kDlssReady), global<uint8_t>(rva::kRayRecon), global<int32_t>(rva::kAaMode),
      global<uint32_t>(rva::kSlViewport), global<int32_t>(rva::kRenderW), global<int32_t>(rva::kRenderH),
      global<int32_t>(rva::kOutputW), global<int32_t>(rva::kOutputH));
  static std::string last;  // logged when it changes, not only in the summary
  if (last != b) TH_LOG("overlap: %s", b);
  last = b;
}

// ---- switching on

std::atomic<bool> g_started{false};
std::once_flag g_once;

void hook_engine() {
  std::call_once(g_once, [] {
    struct {
      uintptr_t rva;
      void* detour;
      void** original;
    } const hooks[] = {
        {rva::kFrame, reinterpret_cast<void*>(frame_hook), reinterpret_cast<void**>(&o_frame)},
        {rva::kWorld, reinterpret_cast<void*>(world_hook), reinterpret_cast<void**>(&o_world)},
        {rva::kHud, reinterpret_cast<void*>(hud_hook), reinterpret_cast<void**>(&o_hud)},
        {rva::kEnd, reinterpret_cast<void*>(end_hook), reinterpret_cast<void**>(&o_end)},
        {rva::kPresent, reinterpret_cast<void*>(present_hook), reinterpret_cast<void**>(&o_present)},
    };
    int ok = 0;
    th::hook_batch_begin();
    for (auto& h : hooks) ok += install(h.rva, h.detour, h.original);
    th::hook_batch_end();
    TH_LOG("overlap: %d of 5 engine hooks installed", ok);
  });
}

void hook_if_wanted() {
  if (g_started && (trace_active() || options().mode != Mode::off)) hook_engine();
}

}  // namespace
}  // namespace overlap

namespace th {

using namespace stereo_common;

void game_early() {}

void game_report() { overlap::log_build(); }

void features_register() {
  trace_register();
  trace_extra(overlap::extra);
  options_register(mode_bit(Mode::off) | mode_bit(Mode::left) | mode_bit(Mode::right));
  // After the two above, so their new values are in place.
  cfg_listen("trace.", [](const std::string&, const std::string&) { overlap::hook_if_wanted(); });
  cfg_listen("stereo.", [](const std::string&, const std::string&) { overlap::hook_if_wanted(); });
  present_on([](IDXGISwapChain* sc, uint64_t) {
    if (!trace_active()) return;
    trace_mark('D');
    std::lock_guard lk(overlap::g_mu);
    overlap::g_seen.core_presents++;
    overlap::g_seen.core_sc = sc;
    overlap::g_seen.core_thread = GetCurrentThreadId();
  });
}

void features_start() {
  overlap::g_started = true;
  overlap::hook_if_wanted();
  if (!trace_active() && options().mode == Mode::off)
    TH_LOG("overlap: trace and stereo are off: no engine hook installed");
}

}  // namespace th
