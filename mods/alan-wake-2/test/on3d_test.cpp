// The whole of the mod's own code (src/overlap.cpp with its pair, picture, settings and options), in a stand-in for the
// game: with the settings file of a real run (r18, 2026-12-29, launched with 7db69d1, which refused 3D in every update)
// 3D must come on and both eyes be drawn. Then each setting that rules 3D out. The stand-in game follows the code named at each step, with
// literal offsets, not the constants of src/engine.h: r18's fault was in such a constant. Under Wine: test/run
#include <windows.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

#include "closeup.h"
#include "core/config.h"
#include "core/hook.h"
#include "core/hyprland.h"
#include "core/lab.h"
#include "core/log.h"
#include "core/present.h"
#include "core/product.h"
#include "core/quiver.h"
#include "engine.h"
#include "framegen.h"
#include "picture_engine.h"
#include "profile.h"
#include "tape.h"

using namespace overlap;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

// ---- the game: its image, the renderer, its settings

static uint8_t* image;  // zeroed; the globals at their RVAs
alignas(16) static uint8_t ri[0x1000], main_view[0x800], game_view[kViewSize];
template <typename T> static T& at(void* p, size_t off) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + off); }
template <typename T> static T& var(uintptr_t rva) { return at<T>(image, rva); }

struct Settings { int hdr = 0, aa = 0, pt = 0, rt = 0, dlss_fg = 0, fsr_fg = 0; bool rr = false; };

// renderer.ini to the struct: 0x12c38e0
static std::vector<uint8_t> block(const Settings& s) {
  std::vector<uint8_t> b(0xbc);
  at<int>(b.data(), 0x44) = 1;  // vertical sync, on in r18
  at<int>(b.data(), 0x48) = s.rt, at<int>(b.data(), 0x60) = s.pt, at<int>(b.data(), 0x68) = s.aa, at<int>(b.data(), 0x74) = s.hdr;
  at<bool>(b.data(), 0x7c) = s.rr, at<int>(b.data(), 0x80) = s.dlss_fg, at<int>(b.data(), 0x84) = s.fsr_fg;
  at<float>(b.data(), 0x88) = 2.5f;  // HDR paper white
  return b;
}
static void g_apply(void* r, const uint8_t* s, uint32_t) {  // 0x22368e0
  memcpy(static_cast<uint8_t*>(r) + 0x5d0, s, 0xbc);
  var<int>(0x38a6fa4) = at<int>(r, 0x638), var<uint8_t>(0x3b6f7e7) = 1;
  var<int>(0x3ae3d30) = at<int>(r, 0x630) != 0;
  var<int>(0x3b6ff40) = at<int>(r, 0x650);
  var<int>(0x3b6ff44) = at<uint8_t>(r, 0x64c) && (at<int>(r, 0x630) || at<int>(r, 0x618));
}
static int worlds, huds, ends, stores;
static std::vector<double> eyes;  // each world render's camera, metres right of the game's
static int picture_no;
static char pictures[8];
static uint64_t g_world(void* r, void* view, void*, void*) {  // 0x2267230
  if (var<uint8_t>(0x3b6f7e7)) var<int>(0x38a6fa8) = var<int>(0x38a6fa4), var<uint8_t>(0x3b6f7e7) = 0, var<uint8_t>(0x3b6f3cb) = 1;
  double d = 0;
  for (int i = 0; i < 3; i++) d += (at<double>(view, 0x70 + 72 + 8 * i) - at<double>(game_view, 0x70 + 72 + 8 * i)) * at<double>(game_view, 0x70 + 8 * i);
  eyes.push_back(d), worlds++;
  memcpy(main_view, view, kViewSize);
  at<void*>(r, 0x598) = main_view, at<void*>(r, 0x448) = &pictures[picture_no++ % 8];
  var<uint8_t>(0x3b6f3cb) = 0;
  return 0;
}
static uint64_t g_hud(void*) { return huds++, 0; }
static uint64_t g_end(void*) { return ends++, 0; }
static uint64_t g_present(void*) { return 0; }
static void g_store(void*) { stores++; }
static uint64_t (*world)(void*, void*, void*, void*) = g_world;
static void (*apply)(void*, const uint8_t*, uint32_t) = g_apply;
static uint64_t g_frame(void* r, void* params, void* view, void*) {  // 0x223b870
  var<uint8_t>(0x38a494e) = var<int>(0x3ae3d30) == 1;                               // 0x2268550
  var<uint8_t>(0x38a494f) = var<int>(0x3ae3d30) || at<int>(r, 0x618);
  var<uint8_t>(0x377f29f) = var<uint8_t>(0x377f29e) && var<int>(0x3b6ff44);
  var<int>(0x377f2c8) = var<int>(0x3b6ff40);                                        // 0x2060130
  if (at<bool>(params, 8)) return world(r, view, nullptr, nullptr);
  return at<void*>(r, 0x448) = &pictures[picture_no++ % 8], 0;
}
static uint64_t (*frame)(void*, void*, void*, void*) = g_frame;
static uint64_t (*hud)(void*) = g_hud, (*end)(void*) = g_end, (*present)(void*) = g_present;
static void (*store)(void*) = g_store;

static bool in_world = true;  // a menu, video or loading screen renders no world
static void updates(int n) {
  static uint8_t params[16] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1};
  static uint8_t swapchain[16];
  params[8] = in_world;
  for (int i = 0; i < n; i++) var<uint64_t>(0x3b6f3c0)++, var<uint32_t>(0x39271d4)++, frame(ri, params, game_view, nullptr), hud(ri), end(ri), present(swapchain);
}

static void camera() {  // straight ahead from (100, 20, -5), an infinite reversed projection
  double* m[6];
  for (int i = 0; i < 6; i++) m[i] = reinterpret_cast<double*>(game_view + (int[]){0x10, 0x70, 0xd0, 0x150, 0x1d0, 0x250}[i]);
  const double pos[3] = {100, 20, -5}, sx = 1.5, sy = 2.7, n = 0.05;
  for (int i = 0; i < 3; i++) m[0][4 * i] = m[1][4 * i] = 1, m[0][9 + i] = -pos[i], m[1][9 + i] = pos[i];
  m[2][0] = sx, m[2][5] = sy, m[2][11] = 1, m[2][14] = n;
  m[3][0] = 1 / sx, m[3][5] = 1 / sy, m[3][11] = 1 / n, m[3][14] = 1;
  auto full = [](const double* a, int i, int j) { return j < 3 ? a[3 * i + j] : double(i == 3); };
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++)
      for (int k = 0; k < 4; k++) m[4][4 * i + j] += full(m[0], i, k) * m[2][4 * k + j], m[5][4 * i + j] += m[3][4 * i + k] * full(m[1], k, j);
}

// ---- the rest of the mod: core, and the parts with tests of their own

static std::string said;  // the log
static std::vector<std::pair<std::string, std::function<void(const std::string&, const std::string&)>>> listeners;
static void config(const std::string& id, const std::string& v) {
  for (auto& l : listeners)
    if (!id.compare(0, l.first.size(), l.first)) l.second(id, v);
}
static int composed, halves_drawn;
static std::string told;  // Quiver and the window

namespace overlap {
const Build& build() { static const Build b{1, 1, "stand-in", true}; return b; }
void log_build() {}
template <typename T> T global(uintptr_t r) { return var<T>(r); }
template uint8_t global<uint8_t>(uintptr_t);
template int32_t global<int32_t>(uintptr_t);
template uint32_t global<uint32_t>(uintptr_t);
template uint64_t global<uint64_t>(uintptr_t);
template <typename T> T* global_at(uintptr_t r) { return &var<T>(r); }
template uint8_t* global_at<uint8_t>(uintptr_t);
template uint32_t* global_at<uint32_t>(uintptr_t);
std::string module_of(const void*) { return "stand-in"; }
static void nothing(void*) {}
void* function(uintptr_t) { return reinterpret_cast<void*>(nothing); }
template <typename F> static bool take(F& f, void* detour, void** original) { return *original = reinterpret_cast<void*>(f), f = reinterpret_cast<F>(detour), true; }
bool install(uintptr_t r, void* d, void** o) {
  switch (r) {
    case 0x223b870: return take(frame, d, o);
    case 0x2267230: return take(world, d, o);
    case 0x223aa00: return take(hud, d, o);
    case 0x2239730: return take(end, d, o);
    case 0x204b4e0: return take(present, d, o);
    case 0x222a9d0: return take(store, d, o);
    case 0x22368e0: return take(apply, d, o);
  }
  return false;
}
void closeup_prepare() {}
double closeup_separation(const th::stereo_common::Options& o, const void*, bool, bool*) { return o.separation_mm; }
void closeup_present(IDXGISwapChain*) {}
std::string closeup_status() { return {}; }
bool picture_prepare() { return true; }
bool picture_prepare_wide() { return true; }
std::string picture_refusal(void*) { return {}; }
void picture_ui_also(Texture*) {}
void picture_wide_end(bool) {}
void pool_release(Texture*) {}
void tape_register() {}
PictureEngine picture_engine(void* r, th::stereo_common::Output) {
  static char both;
  PictureEngine e;
  e.picture = &at<void*>(r, 0x448), e.owned = &at<uint8_t>(r, 0x460);
  e.known = [](void*) { return true; }, e.hold = [](void*) { return true; }, e.release = [](void*) {};
  e.make = [](void*, int) -> void* { return &both; };
  e.draw = [](void*, int half, void* from) {
    static void* left;
    halves_drawn++;
    if (!half) left = from;
    else composed += left != from;
  };
  return e;
}
bool effects_prepare() { return true; }
bool flares_prepare() { return true; }
void flares_call(int) {}
bool videos_prepare() { return true; }
}  // namespace overlap
#include "effects.h"
namespace overlap {
Effects::Effects(uint8_t*) {}
void Effects::again(bool) const {}
std::string effects_status() { return {}; }
}  // namespace overlap
namespace th {
void logf(const char* f, ...) {
  char b[1024];
  va_list a;
  va_start(a, f), vsnprintf(b, sizeof b, f, a), va_end(a);
  said += b, said += '\n';
}
void cfg_listen(const std::string& p, std::function<void(const std::string&, const std::string&)> f) { listeners.push_back({p, f}); }
void hook_batch_begin() {}
void hook_batch_end() {}
void hypr_set_window_tag(const std::string& t) { told += "tag[" + t + "] "; }
int hypr_display_stereo_now() { return 0; }
void quiver_stereo_layout(const char* l) { told += std::string(l) + "@" + std::to_string(worlds) + " "; }  // and after how many world renders
void present_on(PresentFn) {}
void present_log_faults() {}
void present_set_width_scale(unsigned) {}
unsigned present_width_scale(IDXGISwapChain*) { return 1; }
void lab_state(const std::string&, const std::vector<std::string>&) {}
void lab_verb(const std::string&, LabVerb) {}
std::string json_str(const std::string& s) { return s; }
}  // namespace th

// ---- the test

static void with(const Settings& s) { apply(ri, block(s).data(), 5), updates(2), worlds = composed = 0, eyes.clear(), said.clear(), updates(10); }
static bool both() { return worlds == 20 && composed == 10 && eyes.size() == 20 && std::fabs(eyes[0] - 0.0325) < 1e-9 && std::fabs(eyes[1] + 0.0325) < 1e-9; }
static bool one() { return worlds == 10 && !composed && std::fabs(eyes[0]) < 1e-9; }

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  image = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x3c00000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
  camera();
  var<uint8_t>(0x377f29e) = 1;  // DLSS is there
  const Settings r18{.hdr = 1, .aa = 2};
  auto tells = [&](const char* what) {
    if (told != what) printf("FAIL: want \"%s\", told \"%s\"\n", what, told.c_str()), fails++;
    told.clear();
  };

  th::features_register();
  config("stereo.mode", "off"), config("stereo.max_crossed", "0");
  th::features_start();
  apply(ri, block(r18).data(), 5), updates(10);
  CHECK(worlds == 10 && frame == g_frame);  // off: no hook, one render
  tells("mono@0 ");
  for (const char* stage : {"c", "d", "e", "f"}) {
    config("stereo.stage", stage), config("stereo.mode", "sbs");
    with(r18);
    CHECK(worlds == 20 && std::fabs(eyes[0] - 0.0325) < 1e-9);
    if (*stage >= 'e') CHECK(both());
  }
  CHECK(said.empty() && huds == ends);

  // What Quiver and the window are told: side by side from the first picture with both eyes until 3D goes off, also in
  // menus and videos between; never before, whatever the menus do.
  config("stereo.mode", "off"), updates(1), told.clear();
  auto drawn = [&] { return ends - halves_drawn / 2; };  // updates whose picture stayed the game's own
  in_world = false, worlds = 0, config("stereo.mode", "sbs");
  int own = drawn();
  updates(5), tells(""); CHECK(drawn() == own + 5);
  in_world = true, updates(1), tells("tag[stereo-hsbs] hsbs@2 "); CHECK(drawn() == own + 5);
  in_world = false, updates(5), in_world = true, updates(5), tells(""); CHECK(drawn() == own + 5);
  worlds = 0, config("stereo.mode", "off"), updates(1), tells("tag[] mono@1 "); CHECK(drawn() == own + 6);
  worlds = 0, config("stereo.mode", "sbs"), updates(2), tells("tag[stereo-hsbs] hsbs@2 ");
  config("stereo.stage", "d"), worlds = 0, updates(2), tells("tag[] mono@2 ");
  config("stereo.stage", "f"), worlds = 0, updates(2), tells("tag[stereo-hsbs] hsbs@2 ");
  // Ray tracing chosen in a menu, and off again there: the game's own picture until there is a pair.
  Settings rays = r18;
  rays.rt = 1, in_world = false, worlds = 0, apply(ri, block(rays).data(), 5), updates(2), tells("tag[] mono@0 ");
  apply(ri, block(r18).data(), 5), updates(2), tells("");
  in_world = true, updates(1), tells("tag[stereo-hsbs] hsbs@2 ");

  // What rules it out: one render from the game's camera, and the log says why, with the value.
  auto refused = [&](Settings s, const char* why, const char* value) {
    with(r18);
    CHECK(both());
    apply(ri, block(s).data(), 5), said.clear(), told.clear(), worlds = 0, updates(2);
    tells(s.aa == 3 ? "tag[] mono@3 " : "tag[] mono@1 ");  // a new upscaler comes into force in the world render: one more pair
    if (said.find(why) == std::string::npos || said.find(value) == std::string::npos) printf("FAIL: want \"%s\", \"%s\" in: %s\n", why, value, said.c_str()), fails++;
    with(s);
    CHECK(one() && told.empty());
  };
  Settings s;
  s = r18, s.pt = 1, refused(s, "no 3D: path tracing is on", "path tracing 1 (setting 1)");
  s = r18, s.rt = 1, refused(s, "no 3D: ray tracing is on", "ray tracing 1");
  s = r18, s.dlss_fg = 1, refused(s, "no 3D: frame generation is on", "DLSS setting 1, wanted 1");
  s = r18, s.fsr_fg = 1, refused(s, "no 3D: frame generation is on", "FSR setting 1");
  s = r18, s.aa = 3, refused(s, "no 3D: the upscaler isn't DLSS", "upscaler 3 (setting 3");
  var<uint8_t>(0x377f29f) = 0;
  s = r18, s.rt = 1, s.rr = true, refused(s, "no 3D: ray tracing is on", "Ray Reconstruction 1 (setting 1)");
  // HDR off and Ray Reconstruction chosen without ray tracing rule nothing out.
  s = r18, s.hdr = 0, s.rr = true, with(s);
  CHECK(both());
  with(r18);
  CHECK(both() && said.empty());

  // The lab's profiler gets every part from the hooks: with 3D both eyes, without it one world.
  for (const char* mode : {"sbs", "off"}) {
    config("stereo.mode", mode), updates(2);
    CHECK(prof_start(1, L"parts.txt"));
    int n = 0;
    while (prof_status() == "busy") updates(1), Sleep(1), n++;
    CHECK(prof_status().rfind("ok: ", 0) == 0 && n > 50 && !g_prof_on);
    char text[8192]{};
    if (FILE* f = fopen("parts.txt", "r")) {
      CHECK(fread(text, 1, sizeof text - 1, f));
      fclose(f);
    }
    const bool sbs = *mode == 's';
    for (const char* part : {"\n1st eye ", "\n2nd eye ", "\nbetween "}) CHECK(!strstr(text, part) != sbs);
    for (const char* part : {"\nframe ", "\nHUD ", "\nend ", "\npresent ", "\noutside "}) CHECK(strstr(text, part));
    CHECK(!strstr(text, "\n2D world ") == sbs);
  }

  printf(fails ? "%d checks FAILED\n" : "PASSED\n", fails);
  if (fails) printf("%s", said.c_str());
  return fails != 0;
}
