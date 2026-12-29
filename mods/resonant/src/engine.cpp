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
#include "stereo_common/calltrace.h"
#include "stereo_common/options.h"
#include "stereo_common/view.h"

namespace aberrant {
namespace {

using namespace th;
using namespace th::stereo_common;

// --- the build the addresses come from --------------------------------------------------------------
// steam:3669870, buildid 27132321, sha256 b8993da5edbc77d379a90e2c557d55b0dcf926d40a5086aaee9a9023af770180.
// The three header fields identify it without reading 100 MB at start-up.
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

// --- addresses (RVAs; each function's bytes are checked before it is hooked) -------------------------
struct Target {
  const char* name;
  uintptr_t rva;
  const char* sig;
};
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

constexpr uintptr_t kViewVtable = 0x49d6460;      // m::View
constexpr uintptr_t kCutFlag = 0x6172561;         // u8: camera cut, temporal history is reset
constexpr uintptr_t kRenderThread = 0x5cfa230;    // u32: the engine's id of its renderer thread
constexpr uintptr_t kOutputSize = 0x6172540, kRenderSize = 0x6172548;  // u32 x2
constexpr uintptr_t kSlFlags = 0x5cd49f0;         // u8 x8: DLSS, Reflex, PCL, DLSS-G, ?, ?, RR, RR in use
constexpr uintptr_t kSlViewport = 0x5cd49d0;      // u32: the one Streamline viewport

// RenderFrameOptions: 0x2e8 bytes, copied by value into the renderer thread's packet.
constexpr size_t kOptionsSize = 0x2e8;
constexpr size_t kOptWorld = 8, kOptHud = 9, kOptView = 0x10;
// m::View inside it.
constexpr MViewLayout kView{0x08, 0x68, 0xc8, 0x148, 0x1c8, 0x248, 0x2d0};
static_assert(kOptView + kView.size <= kOptionsSize);

template <typename T>
T global(uintptr_t rva) {
  T v;
  memcpy(&v, reinterpret_cast<const void*>(game_image().at(rva)), sizeof v);
  return v;
}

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

// The options with the camera moved to the wanted eye, or the game's own. The engine keeps a global
// pointer to the view it was given (0x6172600), so the copies live in static storage and take turns.
const uint8_t* eye_options(const uint8_t* options) {
  Options o = th::stereo_common::options();
  int eye = mode_eye(o.mode);
  if (!eye || !options[kOptWorld]) return options;
  const uint8_t* view = options + kOptView;
  uintptr_t vt;
  memcpy(&vt, view, sizeof vt);
  if (vt != game_image().at(kViewVtable)) {
    refuse("not an m::View");
    return options;
  }
  std::string why;
  if (!view_check(view, kView, &why)) {
    refuse(why);
    return options;
  }
  alignas(32) static uint8_t copies[4][(kOptionsSize + 31) & ~size_t(31)];
  static std::atomic<unsigned> turn{0};
  uint8_t* c = copies[turn.fetch_add(1) % 4];
  memcpy(c, options, kOptionsSize);
  view_bias(c + kOptView, kView, eye_offset_m(o, eye), o.convergence_m);
  g_biased++;
  return c;
}

uintptr_t hk_render(void* self, const uint8_t* options, void* capture, void* debugger) {
  bool world = options[kOptWorld] != 0;
  if (trace_active()) {
    trace_enter('F', world, options[kOptHud] != 0);
    trace_cut(global<uint8_t>(kCutFlag) != 0);
    if (world) trace_view(options + kOptView, kView);  // the game's camera, before any move
  }
  uintptr_t r = o_render(self, eye_options(options), capture, debugger);
  trace_leave('F');
  return r;
}

uintptr_t hk_end(void* self) {
  trace_enter('E');
  uintptr_t r = o_end(self);
  trace_leave('E');
  return r;
}

uintptr_t hk_present(void* self) {
  trace_enter('P');
  uintptr_t r = o_present(self);
  trace_leave('P');
  trace_update_end();
  return r;
}

enum class State { idle, on, refused };
std::atomic<State> g_state{State::idle};
std::mutex g_install_mu;
bool g_started = false;

bool install(const Target& t, void* detour, void** original) {
  void* p = reinterpret_cast<void*>(game_image().at(t.rva));
  if (!sig_match(p, t.sig)) {
    TH_LOG("engine: %s at +%#llx: the bytes don't match (another mod's hook?): not hooked", t.name,
           (unsigned long long)t.rva);
    return false;
  }
  return hook_fn(p, detour, original, t.name);
}

// Install the hooks the first time something needs them.
void update() {
  std::lock_guard lk(g_install_mu);
  if (!g_started || g_state != State::idle) return;
  if (!trace_active() && !mode_eye(options().mode)) return;
  if (!known_build()) {
    TH_LOG("engine: unknown build of the game: 3D and the trace stay off");
    g_state = State::refused;
    return;
  }
  hook_batch_begin();
  bool render = install(kRenderFrame, (void*)hk_render, (void**)&o_render);
  bool end = install(kEnd, (void*)hk_end, (void**)&o_end);
  bool present = install(kPresent, (void*)hk_present, (void**)&o_present);
  hook_batch_end();
  g_state = render ? State::on : State::refused;
  TH_LOG("engine: 3D %s; trace %s", render ? "available" : "off (renderFrame)",
         render && end && present ? "complete" : "incomplete");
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
           "\"swap\":%s,\"offset_m\":%g,\"moved\":%llu,\"left_alone\":%llu,\"why\":",
           state_name(), known_build() ? "true" : "false", mode_name(o.mode), o.separation_mm, o.convergence_m,
           o.swap ? "true" : "false", eye_offset_m(o, mode_eye(o.mode)), (unsigned long long)g_biased.load(),
           (unsigned long long)g_refused.load());
  return b + json_str(why) + "}";
}

}  // namespace

void engine_report_build() {
  const auto& h = nt();
  TH_LOG("game build: timestamp %#lx, image size %#lx, checksum %#lx: %s", h.FileHeader.TimeDateStamp,
         h.OptionalHeader.SizeOfImage, h.OptionalHeader.CheckSum,
         known_build() ? "known (Steam build 27132321)" : "UNKNOWN, no hooks will be installed");
}

void engine_register() {
  auto changed = [](const std::string&, const std::string&) { update(); };
  cfg_listen("stereo.", changed);
  cfg_listen("trace.", changed);
  trace_extra(trace_lines);
  lab_verb("stereo", verb_stereo);
}

void engine_start() {
  {
    std::lock_guard lk(g_install_mu);
    g_started = true;
  }
  update();
  if (g_state == State::idle) TH_LOG("engine: nothing is on: no hooks installed");
}

}  // namespace aberrant
