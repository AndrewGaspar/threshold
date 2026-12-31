// Overlap: Alan Wake II in stereoscopic 3D.
//  1. stereo.mode = sbs: the world is rendered twice in every frame, once from each eye (pair.h, effects.h), and
//     both go side by side into one picture (picture.h). stereo.stage limits what the second render gets, for
//     finding faults.
//  2. stereo.mode = left | right: one render per frame, from a copy of the game's view moved to that eye.
//  3. trace.enabled = 1: which calls make up a frame, on which threads; the view; the renderer's
//     flags; whether the presents that reach our dxgi are the game's. Reads only.
// Nothing in the game is hooked until one of them is switched on. Once hooked, the hooks stay and
// pass straight through while all are off.
#include <windows.h>

#include <dxgi.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "closeup.h"
#include "core/config.h"
#include "core/hook.h"
#include "core/hyprland.h"
#include "core/log.h"
#include "core/present.h"
#include "core/product.h"
#include "core/quiver.h"
#include "effects.h"
#include "engine.h"
#include "fg.h"
#include "framegen.h"
#include "half.h"
#include "markers.h"
#include "pair.h"
#include "panels.h"
#include "pause.h"
#include "picture_engine.h"
#include "profile.h"
#include "rays.h"
#include "refusal.h"
#include "tape.h"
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

// ---- one eye's view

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

// ---- both eyes in one frame

Pair g_pair;
std::atomic<bool> g_pair_tried{false}, g_pair_ready{false}, g_effects_once{false};
constexpr int kShown = -1;  // the eye rendered last, which gets the HUD: the left one
std::atomic<char> g_stage{kDefaultStage};

Picture g_picture;
Output g_layout = Output::hsbs;           // fixed at the start
std::atomic<bool> g_wide{false};          // the back buffer is twice as wide: every update must be packed
std::string g_no_picture;                 // g_mu: why the last update wasn't packed although it should be
bool g_pack = false, g_packed = false;    // the renderer's thread: this update, and the last one
bool g_on = false;                        // the renderer's thread: 3D is on, from the first pair until it is refused
std::atomic<uint32_t> g_longest[2];  // ms, first and second call
std::string g_no_pair = "nothing drawn yet";  // g_mu: why the last frame had one render although a pair is wanted
std::string g_tripped;               // g_mu: why there is none until the setting is changed
void (*g_join)(void*, void*);
void (*g_roll)(void*);
void (*g_clear)(void*);
void (*o_store)(void*);

void store_hook(void* objects) {
  if (!g_pair.skip_store()) o_store(objects);
}

bool pair_wanted() { return options().mode == Mode::sbs; }

// Why there can be no 3D until something is changed; empty = nothing rules it out.
std::string refusal(const void* ri, char stage) {
  {
    std::lock_guard lk(g_mu);
    if (!g_tripped.empty()) return g_tripped;
  }
  if (!g_pair_tried) return "getting ready";
  if (!g_pair_ready) return "a function it needs wasn't recognised";
  if (stage == '0') return "stage 0";
  return settings_refusal(ri, stage);
}

void join_jobs(void* ri) {
  void* system = field<void*>(global_at<uint8_t>(rva::kJobSystem), 0);
  for (auto& j : kRiJobs)
    if (auto* owner = field<uint8_t*>(ri, j.owner)) g_join(system, owner + j.handle);
  g_join(system, global_at<uint8_t>(rva::kLodJob));
}

PairEngine pair_engine(void* ri) {
  PairEngine e;
  e.view = field<uint8_t*>(ri, kRiMainView);
  e.history_reset = global_at<uint8_t>(rva::kHistoryReset);
  e.mode_changed = global_at<uint8_t>(rva::kModeChanged);
  e.viewport = global_at<uint32_t>(rva::kSlViewport);
  e.kept = reinterpret_cast<KeptList*>(global_at<uint8_t>(rva::kKeptTextures));
  e.lighting[0] = reinterpret_cast<void**>(static_cast<uint8_t*>(ri) + kRiShadowHistory);
  if (auto* light = field<uint8_t*>(ri, kRiVolumetric)) {
    e.lighting[1] = reinterpret_cast<void**>(light + kVolumetricHistory);
    e.blur_camera = light + kVolumetricCamera;
  }
  rays_histories(e.lighting + 2);
  e.release = pool_release;
  e.clear_kept = [] { g_clear(global_at<uint8_t>(rva::kGraph)); };
  e.frame = global<uint64_t>(rva::kFrameCount);
  e.join_jobs = [ri] { join_jobs(ri); };
  e.roll_camera = [ri] { g_roll(field<void*>(ri, kRiMainView)); };
  return e;
}

// May this update's picture hold both eyes? Decided once, at the start of the update. It does from the first pair on
// (g_on); from then on an update without a pair (menu, video, loading) goes into both halves, so that the display
// stays in 3D. Until then, and once 3D is off or refused, the picture is the game's own: Quiver and the window tag are
// told "mono", and a display that isn't told would show two flat halves.
void decide_pack(void* ri) {
  g_pack = g_wide || (pair_wanted() && g_stage >= 'e' && (!framegen_on(ri) || fg_refusal(ri, g_stage).empty()));
  if (g_on && (!g_pack || !refusal(ri, g_stage).empty())) g_on = false;
  if (!g_pack) return;
  std::string why = picture_refusal(ri);
  g_pack = why.empty();
  if (!g_pack) g_on = false;
  std::lock_guard lk(g_mu);
  if (why != g_no_picture && !why.empty()) TH_LOG("stereo: the picture isn't put side by side: %s", why.c_str());
  g_no_picture = why;
}

// One frame with two renders; false if it can't be, and then nothing was done.
bool render_pair(void* ri, void* view, void* light, void* capture, Options o) {
  const char stage = g_stage;  // once per frame: a change can't fall between the two calls
  std::string why = refusal(ri, stage);
  if (!why.empty()) g_on = false;  // the frame function has just put new settings into force
  else if (!field<void*>(ri, kRiMainView)) why = "no main view yet";
  {
    std::lock_guard lk(g_mu);
    if (why != g_no_pair) {
      static int said = 0;
      if (said++ < 100) TH_LOG("stereo: %s: %s", why.empty() ? "3D is possible now" : "no 3D", why.empty() ? settings_read(ri).c_str() : why.c_str());
      g_no_pair = why;
    }
  }
  if (!why.empty()) return false;
  alignas(16) uint8_t before[kViewSize];
  memcpy(before, view, kViewSize);
  bool step = false;
  if (stage >= 'c') closeup_apply(o, view, global<uint8_t>(rva::kCameraCut), &step);
  if (g_pack && stage >= 'e' && view_check(view, kView)) markers_pair(o, view, step);
  static int logged = 0;  // the renderer's thread only; the last line before a crash says which call it was
  const bool log = logged < 3;
  int call = 0;
  bool slow = false;
  ProfPart both(Part::pair);
  if (log) TH_LOG("stereo: pair %d, stage %c", ++logged, stage);
  const bool both_effects = stage >= 'f';
  const Effects effects(both_effects ? field<uint8_t*>(global_at<uint8_t>(rva::kEffectEngine), 0) : nullptr);
  g_pair.run(pair_engine(ri), kShown, stage, step, [&](int eye, bool moved) {
    if (both_effects) flares_call(call + 1);
    if (call) effects.again(!g_effects_once);
    const void* v = moved ? eye_view(view, o, eye) : view;
    if (log) TH_LOG("stereo:   call %d, %s eye", call + 1, eye < 0 ? "left" : "right");
    ULONGLONG t = GetTickCount64();
    trace_enter('W');
    {
      const RaysCall rays(ri, call + 1);
      const FgEye fg(g_pack ? eye : 0, g_pack ? kShown : 0);
      ProfPart part(call ? Part::second : Part::first);
      o_world(ri, const_cast<void*>(v), light, capture);
    }
    trace_leave('W');
    uint32_t ms = uint32_t(GetTickCount64() - t);
    if (ms > g_longest[call]) g_longest[call] = ms;
    slow |= call == 1 && ms > 2000;
    if (v != view && eye == kShown) report_eye(ri, before, o, eye);
    if (g_pack) g_picture.keep(picture_engine(ri, g_layout), eye);
    call++;
  });
  if (g_pack && g_picture.other(picture_engine(ri, g_layout))) g_on = true;
  if (log) TH_LOG("stereo:   both done");
  if (slow) {
    TH_LOG("stereo: the second render took over 2 s: no 3D until stereo.mode is set again");
    std::lock_guard lk(g_mu);
    g_tripped = "the second render took over 2 s";  // the next update's decide_pack() switches 3D off
  }
  return true;
}

// ---- hooks

uint64_t frame_hook(void* ri, void* params, void* view, void* captures) {
  ProfPart part(Part::frame);
  markers_no_pair();  // until there is one
  decide_pack(ri);
  if (const bool half = g_on && g_pack && g_layout == Output::hsbs; half_differs(half)) {
    if (field<void*>(ri, kRiMainView)) g_pair.single(pair_engine(ri));  // both eyes' histories have the old size
    half_switch(ri, half);
  }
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
  // The world render returns nothing its caller uses.
  if (view && o.mode == Mode::sbs && render_pair(ri, view, light, capture, o)) return 0;
  ProfPart part(Part::mono);
  flares_call(0);
  if (field<void*>(ri, kRiMainView) && build().known) g_pair.single(pair_engine(ri));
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
  ProfPart part(Part::hud);
  trace_enter('H');
  if (g_pack) picture_ui_also(pause_hud_begin(ri, g_picture.other(picture_engine(ri, g_layout)), g_on && pair_wanted()));
  else pause_hud_begin(ri, nullptr, false);
  uint64_t r = o_hud(ri);
  picture_ui_also(nullptr);
  if (Texture* right = pause_hud_end()) g_picture.lend(picture_engine(ri, g_layout), kShown, right);
  trace_leave('H');
  return r;
}

// Tell the display (window tag) and Quiver's overlay how the picture is laid out. The window is left alone until the
// first picture with both halves; Quiver hears "mono" at the start (features_start).
void announce(bool packed) {
  const char* name = output_name(g_layout);
  TH_LOG("stereo: the picture %s%s", packed ? "is side by side: " : "is the game's own again", packed ? name : "");
  th::hypr_set_window_tag(packed ? std::string("stereo-") + name : "");
  th::quiver_stereo_layout(packed ? name : "mono");
}

uint64_t end_hook(void* ri) {
  ProfPart part(Part::end);
  trace_enter('E');
  bool packed = false;
  if (g_pack && (g_on || g_wide)) {
    packed = g_picture.compose(picture_engine(ri, g_layout), g_layout);
    if (packed && g_wide) picture_wide_end(2);
  }
  if (const int screen = half_screen()) picture_wide_end(float(screen) / float(global<int32_t>(rva::kOutputW)));  // also for a picture we couldn't compose
  fg_end_begin(picture_engine(ri, g_layout), packed);
  uint64_t r = o_end(ri);
  fg_end_done(picture_engine(ri, g_layout));
  flares_call(0);
  picture_wide_end(0);
  half_done();
  if (g_pack) {
    g_picture.done(picture_engine(ri, g_layout));
  }
  if (packed != g_packed) announce(packed);
  g_packed = packed;
  trace_leave('E');
  return r;
}

// The swapchain of the last present that reached us. With frame generation Streamline makes those, also the rendered
// pictures', on a thread of its own while the game goes on. What reads the game's memory waits for the game's present.
std::atomic<IDXGISwapChain*> g_last_sc{nullptr};
std::atomic<DWORD> g_presenting{0};  // the renderer's thread, during its present

uint64_t engine_present(void* obj) {
  g_presenting = GetCurrentThreadId();
  const uint64_t r = o_present(obj);
  g_presenting = 0;
  if (IDXGISwapChain* sc = g_last_sc) closeup_present(sc);  // does nothing if it was called during the present
  return r;
}

uint64_t present_hook(void* obj) {
  ProfPart part(Part::present);
  if (!trace_active()) return engine_present(obj);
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
  uint64_t r = engine_present(obj);
  trace_leave('P');
  trace_update_end();
  return r;
}

// The game doesn't draw while its window isn't in front. The core's log calls that a stall: say what it is, before it does.
std::atomic<uint64_t> g_shown_at{0};  // GetTickCount64
DWORD WINAPI watch_focus(void*) {
  for (bool said = false;; Sleep(250)) {
    if (!g_shown_at) continue;
    const bool still = GetTickCount64() - g_shown_at > 1500;
    DWORD who = 0;
    if (still && !said && (!GetWindowThreadProcessId(GetForegroundWindow(), &who) || who != GetCurrentProcessId()))
      said = true, TH_LOG("overlap: the game's window isn't in front, so the game doesn't draw. That is no fault, whatever \"stall\" lines follow");
    else if (!still && said) said = false, TH_LOG("overlap: the game draws again");
  }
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
  if (pair_wanted()) {
    std::string why;
    {
      std::lock_guard lk(g_mu);
      why = g_no_pair;
    }
    add("pair=stage %c, pairs %llu, longest %u + %u ms, history restarts %u, resets repeated %u, transform stores skipped %u, kept lists dropped %u%s%s",
        g_stage.load(), (unsigned long long)g_pair.pairs.load(), g_longest[0].load(), g_longest[1].load(),
        g_pair.restarts.load(), g_pair.resets_repeated.load(), g_pair.stores_skipped.load(), g_pair.lists_dropped.load(), why.empty() ? "" : "; now no 3D: ",
        why.c_str());
  }
  if (pair_wanted() && g_stage >= 'c') kv.push_back("closeup=" + closeup_status());
  if (uint32_t n = framegen_refused()) add("frame generation=kept off %u times", n);
  if (std::string f = fg_status(); !f.empty()) kv.push_back("fg=" + f);
  if (std::string r = rays_status(); !r.empty()) kv.push_back("rays=" + r);
  if (std::string h = half_status(); !h.empty()) kv.push_back("half=" + h);
  if (pair_wanted() && g_stage >= 'e') kv.push_back("panels=" + panels_status()), kv.push_back("markers=" + markers_status()), kv.push_back("pause=" + pause_status());
  if (pair_wanted() && g_stage >= 'f') kv.push_back("effects=" + effects_status());
  if (g_wide || (pair_wanted() && g_stage >= 'e')) {
    std::string why;
    {
      std::lock_guard lk(g_mu);
      why = g_no_picture;
    }
    add("picture=%s%s, both eyes %llu, one eye twice %llu, failed %llu%s%s", output_name(g_layout), g_wide ? " (wide)" : "",
        g_picture.pairs.load(), g_picture.monos.load(), g_picture.failed.load(), why.empty() ? "" : "; now: ", why.c_str());
  }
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

std::atomic<bool> g_started{false}, g_latched{false};  // latched: the layout is known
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

// Only when both eyes are first wanted: one eye and the trace don't need it.
void prepare_pair() {
  static std::once_flag once;
  std::call_once(once, [] {
    th::present_log_faults();
    g_join = reinterpret_cast<decltype(g_join)>(function(rva::kJoinJob));
    g_roll = reinterpret_cast<decltype(g_roll)>(function(rva::kRollCamera));
    g_clear = reinterpret_cast<decltype(g_clear)>(function(rva::kClearKept));
    g_pair_ready = g_join && g_roll && g_clear &&
                   install(rva::kStorePrevious, reinterpret_cast<void*>(store_hook), reinterpret_cast<void**>(&o_store));
    g_pair_tried = true;
    TH_LOG("overlap: both eyes in one frame: %s", g_pair_ready ? "ready" : "not possible with this game");
  });
}

void pair_config(const std::string& id, const std::string& v) {
  fg_config(id, v);
  rays_config(id, v);
  half_config(id, v);
  panels_config(id, v);
  closeup_config(id, v);
  markers_config(id, v);
  pause_config(id, v);
  if (id == "stereo.mode") {
    g_longest[0] = g_longest[1] = 0;
    std::lock_guard lk(g_mu);
    g_tripped.clear();
  } else if (id == "stereo.stage") {
    const bool ok = v.size() == 1 && (v[0] == '0' || (v[0] >= 'a' && v[0] <= kLastStage));
    if (!ok && !v.empty()) TH_LOG("stereo: stage \"%s\" doesn't exist: %c", v.c_str(), kDefaultStage);
    g_stage = ok ? v[0] : kDefaultStage;
  } else if (id == "stereo.effects_once") {
    g_effects_once = v == "1" || v == "true" || v == "on" || v == "yes";
  }
}

void hook_if_wanted() {
  if (!g_started) return;
  if (trace_active() || options().mode != Mode::off) hook_engine();
  if (pair_wanted()) {
    prepare_pair();
    rays_prepare();
    if (g_stage >= 'c') closeup_prepare();
    if (g_stage >= 'e') picture_prepare(), panels_prepare(), pause_prepare(), markers_prepare(), fg_prepare();
    if (g_stage >= 'e' && g_latched && g_layout == Output::hsbs) half_prepare();  // full side by side has a hook of its own on the settings
    if (g_stage >= 'f' && !effects_prepare()) TH_LOG("stereo: distortion, glow and particles stay in one eye");
    if (g_stage >= 'f' && !flares_prepare()) TH_LOG("stereo: the lens flares stay in one eye");
    if (g_stage >= 'f' && !videos_prepare()) TH_LOG("stereo: videos in the world may play too fast");
  }
}

// Full side by side needs a back buffer twice as wide, which can only be asked for before it exists. From
// then on every picture of the run is packed, also with 3D off.
void widen_if_wanted() {
  g_layout = options_latch_output();
  if (g_layout != Output::sbs) return;
  std::string why;
  if (!pair_wanted() || g_stage < 'e' || !o_frame || !o_hud || !o_end || !picture_prepare_wide() || !framegen_keep_off())
    why = "needs mode = sbs, and the build of the game the mod knows, when the game starts";
  else if (th::hypr_display_stereo_now() == 2)
    why = "isn't possible: this display's 3D mode takes half side by side only";
  if (!why.empty()) {
    TH_LOG("stereo: output = sbs %s: hsbs in this run", why.c_str());
    g_layout = Output::hsbs;
    return;
  }
  th::present_set_width_scale(output_width_scale(g_layout));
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
  overlap::tape_register();
  options_register(mode_bit(Mode::off) | mode_bit(Mode::left) | mode_bit(Mode::right) | mode_bit(Mode::sbs));
  // After the two above, so their new values are in place.
  cfg_listen("trace.", [](const std::string&, const std::string&) { overlap::hook_if_wanted(); });
  cfg_listen("stereo.", [](const std::string& id, const std::string& v) {
    overlap::pair_config(id, v);
    overlap::hook_if_wanted();
  });
  present_on([](IDXGISwapChain* sc, uint64_t) {
    if (overlap::g_layout == Output::sbs) overlap::g_wide = present_width_scale(sc) == 2;
    overlap::g_last_sc = sc, overlap::g_shown_at = GetTickCount64();
    if (overlap::g_presenting == GetCurrentThreadId()) overlap::closeup_present(sc);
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
  quiver_stereo_layout("mono");
  CloseHandle(CreateThread(nullptr, 0, overlap::watch_focus, nullptr, 0, nullptr));
  overlap::hook_if_wanted();
  overlap::widen_if_wanted();
  overlap::g_latched = true;
  overlap::hook_if_wanted();
  if (!trace_active() && options().mode == Mode::off)
    TH_LOG("overlap: trace and stereo are off: no engine hook installed");
}

}  // namespace th
