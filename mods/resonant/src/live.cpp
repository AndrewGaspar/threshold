#include "live.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "core/config.h"
#include "core/lab.h"
#include "core/log.h"
#include "game.h"
#include "half.h"

namespace aberrant {
namespace {

using namespace th;

struct Field {
  const char* name;
  size_t at;  // in the renderer
  char kind;  // i: u32, b: u8, x: two u32, "WxH"
};
// By the values the function reads there and what it does with them (feasibility.md section 16).
constexpr Field kFields[] = {
    {"reflections", 0x5f8, 'i'}, {"transparent", 0x5fc, 'i'}, {"diffuse", 0x600, 'i'}, {"direct", 0x604, 'i'},
    {"direct_denoise", 0x608, 'i'}, {"debris", 0x60c, 'i'},   {"pt", 0x610, 'i'},      {"pt_denoise", 0x614, 'i'},
    {"upscaler", 0x618, 'i'},    {"fg", 0x61c, 'i'},          {"rr", 0x634, 'b'},      {"output", 0x654, 'x'},
    {"window", 0x65c, 'x'},      {"render", 0x664, 'x'},
};

std::mutex g_mu;
std::string g_want;
bool g_changed = false;
std::atomic<bool> g_on{false}, g_apply_ok{false};
uint8_t g_launch[kSettingsSize];
bool g_have_launch = false;
std::string g_now;  // applied
uint64_t g_frames = 0, g_since_ms = 0, g_native_since = 0;
int g_report = 0;
std::atomic<uint64_t> g_native{0};

bool set_field(uint8_t* block, const std::string& name, const std::string& value) {
  for (const Field& f : kFields) {
    if (name != f.name) continue;
    uint8_t* p = block + (f.at - kSelfSettings);
    if (f.kind == 'x') {
      uint32_t wh[2];
      if (sscanf(value.c_str(), "%ux%u", &wh[0], &wh[1]) != 2 || wh[0] < 64 || wh[1] < 64 || wh[0] > 7680 || wh[1] > 4320) return false;
      memcpy(p, wh, 8);
      return true;
    }
    char* end = nullptr;
    unsigned long v = strtoul(value.c_str(), &end, 10);
    if (value.empty() || *end || v > 6) return false;
    if (f.kind == 'b') p[0] = v != 0;
    else { uint32_t u = uint32_t(v); memcpy(p, &u, 4); }
    return true;
  }
  return false;
}

std::string list(const uint8_t* block) {
  std::string s;
  for (const Field& f : kFields) {
    uint32_t v[2] = {};
    memcpy(v, block + (f.at - kSelfSettings), f.kind == 'x' ? 8 : f.kind == 'b' ? 1 : 4);
    char b[64];
    if (f.kind == 'x') snprintf(b, sizeof b, "%s%s%ux%u", s.empty() ? "" : ",", f.name, v[0], v[1]);
    else snprintf(b, sizeof b, "%s%s%u", s.empty() ? "" : ",", f.name, v[0]);
    s += b;
  }
  return s;
}

std::string state() {
  char b[200];
  snprintf(b, sizeof b, "ray tracing %u, path tracing %u, ray reconstruction %u, frame generation %u, render %ux%u, output %ux%u",
           global<uint8_t>(kRayTracing), global<uint8_t>(kPathTracing), global<uint8_t>(kSlFlags + 7), global<uint32_t>(kFgActive),
           global<uint32_t>(kRenderSize), global<uint32_t>(kRenderSize + 4), global<uint32_t>(kOutputSize), global<uint32_t>(kOutputSize + 4));
  return b;
}

std::string rates() {
  const double s = double(GetTickCount64() - g_since_ms) / 1000;
  char b[160];
  snprintf(b, sizeof b, "%.1f s: %llu rendered (%.1f/s), %llu presented (%.1f/s)", s, (unsigned long long)g_frames, s > 0 ? g_frames / s : 0,
           (unsigned long long)(g_native - g_native_since), s > 0 ? double(g_native - g_native_since) / s : 0);
  return b;
}

// [debug] max_fps: menus run at over 200 pictures a second otherwise. A lab limit: to the millisecond, no more.
std::atomic<int> g_max_fps{0};
void limit() {
  static int64_t next = 0;
  const int fps = g_max_fps;
  if (fps <= 0) {
    next = 0;
    return;
  }
  LARGE_INTEGER f, now;
  QueryPerformanceFrequency(&f), QueryPerformanceCounter(&now);
  const int64_t wait = next - now.QuadPart;
  if (wait > 0) Sleep(DWORD((wait * 1000 + f.QuadPart - 1) / f.QuadPart));
  next = std::max<int64_t>(next, now.QuadPart) + f.QuadPart / fps;
}

void restart_counts() { g_frames = 0, g_since_ms = GetTickCount64(), g_native_since = g_native; }

std::atomic<void*> g_self{nullptr};
std::string verb_renderer(const std::vector<std::string>&, bool&) {
  auto* self = static_cast<uint8_t*>(g_self.load());
  if (!self) return "{\"settings\":null}";
  uint8_t block[kSettingsSize];
  memcpy(block, self + kSelfSettings, sizeof block);
  return "{\"settings\":" + json_str(list(block)) + ",\"state\":" + json_str(state()) + "}";
}

}  // namespace

void live_register() {
  cfg_listen("debug.renderer", [](const std::string&, const std::string& v) {
    std::lock_guard lk(g_mu);
    g_want = v, g_changed = true;
    g_on = true;
  });
  cfg_listen("debug.max_fps", [](const std::string&, const std::string& v) { g_max_fps = std::clamp(atoi(v.c_str()), 0, 1000); });
  lab_verb("renderer", verb_renderer);
}

bool live_wanted() { return g_on || g_max_fps > 0; }
void live_native_present() { g_native++; }

void live_presented(void* self) {
  limit();
  if (!g_on) return;
  g_self = self;
  g_frames++;
  if (g_report && !--g_report) {
    TH_LOG("renderer: now %s", state().c_str());
    restart_counts();
  }
  std::string want;
  {
    std::lock_guard lk(g_mu);
    if (!g_changed) return;
    g_changed = false;
    want = g_want;
  }
  auto* at = static_cast<uint8_t*>(self) + kSelfSettings;
  if (!g_have_launch) {
    g_have_launch = true;
    memcpy(g_launch, at, sizeof g_launch);
    half_undo(g_launch);
    g_apply_ok = half_ready() || target_ok(kApply);
    TH_LOG("renderer: at launch %s", list(g_launch).c_str());
  } else if (g_frames) {
    TH_LOG("renderer: \"%s\" for %s", g_now.c_str(), rates().c_str());
  }
  if (!g_apply_ok) return;
  alignas(16) uint8_t block[kSettingsSize];
  memcpy(block, g_launch, sizeof block);
  for (size_t i = 0; i < want.size();) {
    size_t e = want.find(',', i);
    if (e == std::string::npos) e = want.size();
    const std::string kv = want.substr(i, e - i);
    const size_t digit = std::min(kv.find_first_of("0123456789"), kv.size());
    if (!set_field(block, kv.substr(0, digit), kv.substr(digit))) {
      TH_LOG("renderer: \"%s\" isn't known: nothing changed", kv.c_str());
      return;
    }
    i = e + 1;
  }
  g_now = want;
  target_fn<void (*)(void*, const void*, int)>(kApply)(self, block, 0);
  TH_LOG("renderer: applied \"%s\": %s", want.c_str(), list(at).c_str());  // the game corrects what doesn't go together
  g_report = 60;  // what the frames say once the change is through
  restart_counts();
}

}  // namespace aberrant
