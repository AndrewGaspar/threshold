#include "engine.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#include "core/config.h"
#include "core/hook.h"
#include "core/lab.h"
#include "core/log.h"
#include "core/module.h"
#include "core/quiver.h"
#include "closeup.h"
#include "culling.h"
#include "feedback.h"
#include "game.h"
#include "fg.h"
#include "flames.h"
#include "half.h"
#include "live.h"
#include "markers.h"
#include "nav.h"
#include "pair.h"
#include "rays.h"
#include "record.h"
#include "stereo_common/calltrace.h"
#include "stereo_common/options.h"
#include "stereo_common/view.h"

namespace aberrant {
namespace {

using namespace th;
using namespace th::stereo_common;

// --- the build the addresses come from --------------------------------------------------------------
// (game.h) The three header fields identify it without reading 100 MB at start-up.
constexpr DWORD kTimestamp = 0x6b0f5932, kImageSize = 0x65c3000, kChecksum = 0x619a6e2;

const IMAGE_NT_HEADERS64& nt() {
  uintptr_t b = game_image().base;
  return *reinterpret_cast<const IMAGE_NT_HEADERS64*>(b + reinterpret_cast<const IMAGE_DOS_HEADER*>(b)->e_lfanew);
}
bool known_build() {
  const auto& h = nt();
  return h.FileHeader.TimeDateStamp == kTimestamp && h.OptionalHeader.SizeOfImage == kImageSize &&
         h.OptionalHeader.CheckSum == kChecksum;
}

// --- hooked here --------------------------------------------------------------------------------------
// rend::RendererInterface::renderFrame(const RenderFrameOptions&, const FrameCapture&, const DebuggerRequests&)
constexpr Target kRenderFrame{
    "renderFrame", 0x3012a20,
    "4c 89 4c 24 20 4c 89 44 24 18 48 89 54 24 10 48 89 4c 24 08 53 56 57 41 54 41 55 41 56 41 57 b8 d0 15 00 00 "
    "e8 ?? ?? ?? ?? 48 2b e0 c5 f8 29 b4 24 c0 15 00 00"};
// Called by renderFrame when the graph has run: blit to the back buffer, store the previous camera.
constexpr Target kEnd{"end of render", 0x3012070,
                      "48 8b c4 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 18 ff ff ff 48 81 ec a8 01 00 00 "
                      "c5 f8 29 70 a8 c5 f8 29 78 98 48 8b f1 48 8b 49 58 48 85 c9 74 ?? e8"};
constexpr Target kPresent{"present", 0x30173e0,
                          "40 53 48 83 ec 20 48 8b d9 48 8b 49 48 e8 ?? ?? ?? ?? e8 ?? ?? ?? ?? 48 8b 4b 48 "
                          "48 83 c4 20 5b e9"};

// --- hooks -------------------------------------------------------------------------------------------
using RenderFrame_t = uintptr_t (*)(void* self, const uint8_t* options, void* capture, void* debugger);
using Self_t = uintptr_t (*)(void* self);
RenderFrame_t o_render;
Self_t o_end, o_present;

std::atomic<uint64_t> g_biased{0}, g_refused{0};
std::mutex g_why_mu;
std::string g_why;  // the last refusal

void refuse(const std::string& why) {
  g_refused++;
  bool fresh;
  {
    std::lock_guard lk(g_why_mu);
    fresh = why != g_why;
    g_why = why;
  }
  static std::atomic<int> said{0};
  if (fresh && said.fetch_add(1) < 20) TH_LOG("stereo: this view is left alone: %s", why.c_str());
}

// The options with the camera moved to the wanted eye, or the game's own.
const uint8_t* eye_options(const uint8_t* options) {
  Options o = th::stereo_common::options();
  int eye = mode_eye(o.mode);
  if (!eye || !options[kOptWorld] || !eye_ready(options)) return options;
  return eye_copy(options, eye_offset_m(o, eye), o.convergence_m);
}

bool g_moved = false;  // this single render has one eye's camera ([stereo] mode = left | right)

// One renderFrame, as the trace sees it.
uintptr_t render_once(const Frame& f) {
  trace_enter('F', f.options[kOptWorld] != 0, f.options[kOptHud] != 0);
  uintptr_t r;
  {
    FgPictures own(pair_eye());
    CullingRender culling(pair_eye() || g_moved);
    r = o_render(f.self, f.options, f.capture, f.debugger);
  }
  trace_leave('F');
  return r;
}

uintptr_t hk_render(void* self, const uint8_t* options, void* capture, void* debugger) {
  if (trace_active()) {
    trace_cut(global<uint8_t>(kCutFlag) != 0);
    if (options[kOptWorld]) trace_view(options + kOptView, kView);  // the game's camera, before any move
  }
  if (options[kOptWorld]) nav_view(options + kOptView);
  uintptr_t r;
  Frame f{self, options, capture, debugger};
  if (pair_render(f, render_once, &r)) return r;
  f.options = eye_options(options);
  g_moved = f.options != options;
  r = render_once(f);
  g_moved = false;
  return r;
}

uintptr_t hk_end(void* self) {
  trace_enter('E');
  uintptr_t r = pair_end(self, o_end);
  trace_leave('E');
  return r;
}

// Pictures that came late, in 3D or not: `stereo` in the lab and the log show them. A load has them too.
constexpr DWORD kLateMs = 300;
std::atomic<uint64_t> g_presents{0};
std::atomic<uint32_t> g_late{0}, g_late_ms{0};
void note_gap() {
  static ULONGLONG last = 0;
  const ULONGLONG now = GetTickCount64(), gap = last ? now - last : 0;
  last = now;
  if (g_presents++ && gap >= kLateMs) {
    g_late++, g_late_ms = uint32_t(gap);
    if (g_late <= 200)
      TH_LOG("present: %u ms after the last picture, 3D %s, pairs %llu", unsigned(gap), mode_name(options().mode),
             (unsigned long long)pair_count());
  }
}

uintptr_t hk_present(void* self) {
  note_gap();
  trace_enter('P');
  uintptr_t r = o_present(self);
  trace_leave('P');
  closeup_presented();
  feedback_presented();
  flames_presented();
  pair_presented();
  live_presented(self);
  half_settle(self, pair_half_width());
  trace_update_end();
  return r;
}

enum class State { idle, on, refused };
std::atomic<State> g_state{State::idle};
std::mutex g_install_mu;
bool g_started = false, g_pair_tried = false, g_pair_ok = false, g_fg_tried = false, g_half_tried = false, g_markers_tried = false, g_ends = false;

// Install the hooks the first time something needs them; the pair's own ones when sbs does.
void update() {
  std::lock_guard lk(g_install_mu);
  if (!g_started || g_state == State::refused) return;
  Mode m = options().mode;
  bool pair = m == Mode::sbs;
  if (!trace_active() && !mode_eye(m) && !pair && !live_wanted()) return;
  if (!known_build()) {
    TH_LOG("engine: unknown build of the game: 3D and the trace stay off");
    g_state = State::refused;
    return;
  }
  if (g_state == State::idle) {
    hook_batch_begin();
    bool render = target_hook(kRenderFrame, (void*)hk_render, (void**)&o_render);
    g_ends = target_hook(kEnd, (void*)hk_end, (void**)&o_end);
    g_ends &= target_hook(kPresent, (void*)hk_present, (void**)&o_present);
    culling_install();
    hook_batch_end();
    g_state = render ? State::on : State::refused;
    TH_LOG("engine: 3D %s; trace %s", render ? "available" : "off (renderFrame)",
           render && g_ends ? "complete" : "incomplete");
  }
  if (pair && !g_pair_tried && g_state == State::on) {
    g_pair_tried = true;
    bool ok = false;
    if (g_ends) {
      hook_batch_begin();
      ok = pair_install();
      hook_batch_end();
      if (ok) pair_hooked();
    }
    TH_LOG("engine: both eyes per update %s", ok ? "available" : "off (a hook is missing)");
    g_pair_ok = ok;
  }
  if (pair && g_pair_ok && fg_wanted() && !g_fg_tried) {
    g_fg_tried = true;
    hook_batch_begin();
    const bool ok = fg_install();
    hook_batch_end();
    TH_LOG("engine: frame generation for both eyes %s", ok ? "available" : "off (a hook is missing)");
  }
  if (pair && g_pair_ok && half_wanted() && !g_half_tried) {
    g_half_tried = true;
    hook_batch_begin();
    const bool ok = half_install();
    hook_batch_end();
    TH_LOG("engine: half width per eye %s", ok ? "available" : "off (a hook is missing)");
  }
  if (pair && g_pair_ok && markers_wanted() && !g_markers_tried) {
    g_markers_tried = true;
    hook_batch_begin();
    const bool ok = markers_install();
    hook_batch_end();
    TH_LOG("engine: markers and reticle at their depth %s", ok ? "available" : "off (a hook is missing)");
  }
  if (g_pair_ok) rays_install();
}

const char* state_name() {
  switch (g_state.load()) {
    case State::on: return "hooked";
    case State::refused: return "refused";
    default: return "not hooked";
  }
}

void trace_lines(std::vector<std::string>& kv) {
  if (!known_build()) return;
  char b[256];
  auto add = [&](const char* f, auto... a) {
    snprintf(b, sizeof b, f, a...);
    kv.push_back(b);
  };
  add("engine.render_thread_id=%u", global<uint32_t>(kRenderThread));
  add("engine.size=render %ux%u output %ux%u", global<uint32_t>(kRenderSize), global<uint32_t>(kRenderSize + 4),
      global<uint32_t>(kOutputSize), global<uint32_t>(kOutputSize + 4));
  uint8_t f[8];
  memcpy(f, reinterpret_cast<const void*>(game_image().at(kSlFlags)), sizeof f);
  add("engine.streamline=dlss %u reflex %u pcl %u dlssg %u rr %u rr_in_use %u viewport %u", f[0], f[1], f[2], f[3], f[6],
      f[7], global<uint32_t>(kSlViewport));
  Options o = options();
  add("stereo=%s, moved %llu, left alone %llu", mode_name(o.mode), (unsigned long long)g_biased.load(),
      (unsigned long long)g_refused.load());
  pair_trace(kv);
}

std::string verb_stereo(const std::vector<std::string>&, bool&) {
  Options o = options();
  std::string why;
  {
    std::lock_guard lk(g_why_mu);
    why = g_why;
  }
  char b[400];
  snprintf(b, sizeof b,
           "{\"engine\":\"%s\",\"known_build\":%s,\"mode\":\"%s\",\"separation_mm\":%g,\"convergence_m\":%g,"
           "\"swap\":%s,\"offset_m\":%g,\"moved\":%llu,\"left_alone\":%llu,\"presents\":%llu,\"late\":%u,\"late_ms\":%u,\"why\":",
           state_name(), known_build() ? "true" : "false", mode_name(o.mode), o.separation_mm, o.convergence_m,
           o.swap ? "true" : "false", eye_offset_m(o, mode_eye(o.mode)), (unsigned long long)g_biased.load(),
           (unsigned long long)g_refused.load(), (unsigned long long)g_presents.load(), g_late.load(), g_late_ms.load());
  return b + json_str(why) + ",\"pair\":" + pair_json() + "}";
}

}  // namespace

bool target_ok(const Target& t) {
  if (sig_match(reinterpret_cast<const void*>(game_image().at(t.rva)), t.sig)) return true;
  TH_LOG("engine: %s at +%#llx: the bytes don't match (another mod's hook?): not hooked", t.name,
         (unsigned long long)t.rva);
  return false;
}
bool target_hook(const Target& t, void* detour, void** original) {
  return target_ok(t) && hook_fn(reinterpret_cast<void*>(game_image().at(t.rva)), detour, original, t.name);
}

bool eye_ready(const uint8_t* options) {
  const uint8_t* view = options + kOptView;
  uintptr_t vt;
  memcpy(&vt, view, sizeof vt);
  std::string why;
  if (vt == game_image().at(kViewVtable) && view_check(view, kView, &why)) return true;
  refuse(why.empty() ? "not an m::View" : why);
  return false;
}

// The engine keeps a global pointer to the view it was given (0x6172600), so the copies live in static
// storage and take turns.
uint8_t* eye_copy(const uint8_t* options, double off_m, double convergence_m) {
  alignas(32) static uint8_t copies[4][(kOptionsSize + 31) & ~size_t(31)];
  static std::atomic<unsigned> turn{0};
  uint8_t* c = copies[turn.fetch_add(1) % 4];
  memcpy(c, options, kOptionsSize);
  if (off_m) {
    view_bias(c + kOptView, kView, off_m, convergence_m);
    g_biased++;
  }
  return c;
}

void engine_report_build() {
  const auto& h = nt();
  TH_LOG("game build: timestamp %#lx, image size %#lx, checksum %#lx: %s", h.FileHeader.TimeDateStamp,
         h.OptionalHeader.SizeOfImage, h.OptionalHeader.CheckSum,
         known_build() ? "known (Steam build 27132321)" : "UNKNOWN, no hooks will be installed");
}

void engine_register() {
  pair_register();
  culling_register();
  fg_register();
  record_register();
  live_register();
  markers_register();
  auto changed = [](const std::string&, const std::string&) { update(); };
  cfg_listen("stereo.", changed);
  cfg_listen("trace.", changed);
  cfg_listen("debug.renderer", changed);
  cfg_listen("debug.max_fps", changed);
  trace_extra(trace_lines);
  lab_verb("stereo", verb_stereo);
}

void engine_start() {
  quiver_stereo_layout("mono");  // before any hook: the pair says when that changes
  {
    std::lock_guard lk(g_install_mu);
    g_started = true;
  }
  update();
  pair_start();
  if (known_build()) nav_start();
  // stereo.output is read at launch. The list matches dist/quiver-options.toml (test/run compares them).
  if (known_build())
    quiver_live({"stereo.mode", "stereo.separation", "stereo.convergence", "stereo.max_crossed", "stereo.swap_eyes",
                 "stereo.ray_tracing", "stereo.frame_gen", "stereo.half_width", "stereo.ui_markers", "stereo.ui_reticle",
                 "stereo.ui_hidden", "stereo.ui_fade", "stereo.feedback", "stereo.stage", "stereo.effects_once", "trace.enabled", "trace.interval_ms"});
  if (g_state == State::idle) TH_LOG("engine: nothing is on: no hooks installed");
}

}  // namespace aberrant
