#include "half.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

#include "core/hook.h"
#include "core/log.h"
#include "engine.h"
#include "picture_engine.h"

namespace overlap {
namespace {

std::atomic<bool> g_wanted{false}, g_asked{false}, g_ready{false}, g_on{false};
bool g_reads_ours = false;
uint32_t g_render = 0;  // the render width the game asked for
std::atomic<uint32_t> g_switches{0}, g_squeezed{0}, g_unsqueezed{0}, g_backdrops{0}, g_graph_width{0}, g_graph_restarts{0};

template <typename T>
T& at(void* p, size_t off) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + off); }
uint32_t& number(uintptr_t rva) { return *global_at<uint32_t>(rva); }

// Even, and at least that wide: an upscaler's ratio must not grow.
constexpr uint32_t half_of(uint32_t w) { return (w / 2 + 1) & ~1u; }

// --- the renderer's sizes ------------------------------------------------------------------------------------------------
void (*o_apply)(void*, const uint8_t*, uint32_t);
void hk_apply(void* ri, const uint8_t* settings, uint32_t flags) {
  g_render = field<uint32_t>(settings, kSetRenderW);
  if (!g_on) return o_apply(ri, settings, flags);
  alignas(16) uint8_t copy[kSettingsSize];
  memcpy(copy, settings, sizeof copy);
  at<uint32_t>(copy, kSetRenderW) = half_of(g_render);
  o_apply(ri, copy, flags);
}

// Two functions set the sizes; they get the output's and the back buffer's. The world render calls the first with what is in
// force: an output that differs from the back buffer stays.
int output_for(int output, int buffer) { return g_on && output == buffer ? int(half_of(uint32_t(output))) : output; }
// Three instructions work out the picture's shape from the output's width. This number is the width they should see.
void tell_shape() {
  if (g_reads_ours) number(rva::kShapeWidth) = number(g_on ? rva::kScreenW : rva::kOutputW);
}
void (*o_sizes)(void*, int, int, int, int, int, int, int);
void hk_sizes(void* ri, int x, int y, int w, int h, int buffer_w, int buffer_h, int mode) {
  o_sizes(ri, x, y, output_for(w, buffer_w), h, buffer_w, buffer_h, mode);
  tell_shape();
}
void (*o_window)(void*, uint8_t*, uint64_t);  // the window's new sizes: a list
void hk_window(void* self, uint8_t* list, uint64_t n) {
  if (g_on)
    for (uint64_t i = 0; i < n; i++) {
      uint8_t* e = list + i * kWindowEntry;
      at<int>(e, kWindowOutput) = output_for(at<int>(e, kWindowOutput), at<int>(e, kWindowBuffer));
    }
  o_window(self, list, n);
  tell_shape();
}

// --- the effect graphs ---------------------------------------------------------------------------------------------------
// The game's side runs them and keeps {render, post effects, output} as {w, h} for them. Once per update it compares those with
// the graphs' own copy and restarts the graphs at a difference. The numbers themselves stay: others read them too.
void (*o_graph_sizes)(void*, const uint8_t*, void*, uint32_t*, void*, void*);
void hk_graph_sizes(void* query, const uint8_t* enabled, void* p3, uint32_t* sizes, void* p5, void* p6) {
  if (!*enabled) return o_graph_sizes(query, enabled, p3, sizes, p5, p6);
  const bool on = g_on;
  uint32_t game[6];
  for (size_t i = 0; i < 6; i++) game[i] = global<uint32_t>(rva::kGameSizes + 4 * i);
  bool halved = true;
  for (size_t i = 0; i < 6; i += 2) halved &= sizes[i] == half_of(game[i]) && sizes[i + 1] == game[i + 1];
  // It must see a difference when the width was switched, and otherwise only the game's own.
  if (halved && on) memcpy(sizes, game, sizeof game);
  else if (on) sizes[0] = 0;
  if (halved != on) g_graph_restarts++;
  o_graph_sizes(query, enabled, p3, sizes, p5, p6);
  if (on)
    for (size_t i = 0; i < 6; i += 2) sizes[i] = half_of(sizes[i]);
  g_graph_width = sizes[0];
}

// --- frame generation's picture without HUD ------------------------------------------------------------------------------
// Streamline takes it at the back buffer's size. The game makes it at the picture's.
void (*o_make_copy)(void**, const char*, int, int, uint8_t);
void hk_make_copy(void** copy, const char* name, int w, int h, uint8_t format) {
  const int screen = half_screen();
  o_make_copy(copy, name, screen && static_cast<void*>(copy) == global_at<uint8_t>(rva::kFgTagged) ? screen : w, h, format);
}

// --- the HUD -------------------------------------------------------------------------------------------------------------
// Painted at the picture's size, then laid over it by a compute shader that reads texel by texel (composeSceneAndUI). It must be
// painted for the whole screen, so the composite gets a squeezed copy. The page knows the screen's own size already (slot 1).
struct Squeezed {
  void* from;
  Texture* to;
} g_views[8];
int g_count = 0;
Texture* g_backdrop = nullptr;

void (*o_paint)(void*, int, int, char);
void hk_paint(void* ui, int w, int h, char hdr) {
  const int screen = half_screen();
  o_paint(ui, screen ? screen : w, h, hdr);
}

// Panels of the page show the picture behind them: that one has to be as wide as the page.
void (*o_backdrop)(void*, void*);
void hk_backdrop(void* ui, void* picture) {
  const int screen = half_screen();
  if (!screen || !picture) return o_backdrop(ui, picture);
  if (!g_backdrop) {
    g_backdrop = picture_take(screen, field<int>(picture, 4), field<uint8_t>(picture, kD3dFormat), "Overlap::HUD backdrop");
    if (g_backdrop) picture_stretch(g_backdrop, picture), g_backdrops++;
  }
  o_backdrop(ui, g_backdrop ? field<void*>(g_backdrop, 0) : picture);
}

Texture* squeezed(void* view, int w) {
  for (int i = 0; i < g_count; i++)
    if (g_views[i].from == view) return g_views[i].to;  // the other eye's call
  if (g_count == int(std::size(g_views))) return nullptr;
  Texture* t = picture_take(w, field<int>(view, kPooledH), field<uint8_t>(view, kPooledFormat), "Overlap::half HUD");
  if (!t) return nullptr;
  picture_stretch(t, field<void*>(view, 0)), g_squeezed++;
  g_views[g_count++] = {view, t};
  return t;
}

// The UI's views are a std::map: nodes {left, parent, right, u8 colour, u8 is the end}.
uint8_t* next(uint8_t* n) {
  auto to = [](uint8_t* p, size_t side) { return at<uint8_t*>(p, side); };
  if (uint8_t* r = to(n, 0x10); !r[kNodeEnd]) {
    while (!to(r, 0)[kNodeEnd]) r = to(r, 0);
    return r;
  }
  uint8_t* up = to(n, 8);
  while (!up[kNodeEnd] && n == to(up, 0x10)) n = up, up = to(n, 8);
  return up;
}

// --- the picture's shape ---------------------------------------------------------------------------------------------------
bool shape_reads_ok() {
  for (const auto& r : rva::kShapeReads) {
    const uint8_t* p = global_at<uint8_t>(r.at);
    if (memcmp(p, r.op, sizeof r.op) || r.at + 8 + field<int32_t>(p, 4) != rva::kOutputW) return false;
  }
  return !number(rva::kShapeWidth);  // nobody's: behind the end of the game's data
}
void read_ours() {
  if (std::exchange(g_reads_ours, true)) return;
  number(rva::kShapeWidth) = number(rva::kOutputW);
  for (const auto& r : rva::kShapeReads) {
    uint8_t* p = global_at<uint8_t>(r.at) + 4;
    const int32_t d = int32_t(rva::kShapeWidth - (r.at + 8));
    DWORD old;
    if (!VirtualProtect(p, 4, PAGE_EXECUTE_READWRITE, &old)) {
      TH_LOG("half width: an instruction can't be changed: bars and lens effects may be wrong");
      continue;
    }
    memcpy(p, &d, 4);
    VirtualProtect(p, 4, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 4);
  }
}

}  // namespace

void half_config(const std::string& id, const std::string& v) {
  if (id == "stereo.half_width") g_wanted = v == "1" || v == "true" || v == "on" || v == "yes";
}

bool half_prepare() {
  if (!g_wanted || g_asked.exchange(true)) return g_ready;
  struct {
    uintptr_t rva;
    void* detour;
    void** original;
  } const hooks[] = {
      {rva::kApplySettings, reinterpret_cast<void*>(hk_apply), reinterpret_cast<void**>(&o_apply)},
      {rva::kSetSizes, reinterpret_cast<void*>(hk_sizes), reinterpret_cast<void**>(&o_sizes)},
      {rva::kWindowSizes, reinterpret_cast<void*>(hk_window), reinterpret_cast<void**>(&o_window)},
      {rva::kGraphSizes, reinterpret_cast<void*>(hk_graph_sizes), reinterpret_cast<void**>(&o_graph_sizes)},
      {rva::kFgMakeCopy, reinterpret_cast<void*>(hk_make_copy), reinterpret_cast<void**>(&o_make_copy)},
      {rva::kUiBackdrop, reinterpret_cast<void*>(hk_backdrop), reinterpret_cast<void**>(&o_backdrop)},
      {rva::kUiPaint, reinterpret_cast<void*>(hk_paint), reinterpret_cast<void**>(&o_paint)},
  };
  bool ok = build().known && shape_reads_ok() && picture_prepare_wide();
  for (auto& h : hooks) ok = ok && function(h.rva);
  for (auto& h : hooks) ok = ok && install(h.rva, h.detour, h.original);
  g_ready = ok;
  TH_LOG("overlap: half width per eye: %s", ok ? "ready" : "not possible with this game");
  return ok;
}

static bool allowed(bool want) { return want && g_wanted && g_ready; }
bool half_differs(bool want) { return allowed(want) != g_on; }

void half_switch(void* ri, bool want) {
  want = allowed(want);
  alignas(16) uint8_t settings[kSettingsSize];
  memcpy(settings, static_cast<uint8_t*>(ri) + kRiSettings, sizeof settings);
  if (g_on) at<uint32_t>(settings, kSetRenderW) = g_render;
  g_on = want;
  if (want) read_ours();
  hk_apply(ri, settings, 0);
  if (g_switches++ < 40)
    TH_LOG("half width: %s: output %ux%u, render %ux%u, screen %u", want ? "on" : "off", number(rva::kOutputW), number(rva::kOutputH),
           number(rva::kRenderW), number(rva::kRenderH), number(rva::kScreenW));
}

int half_screen() { return g_on ? global<int32_t>(rva::kScreenW) : 0; }

HalfViews::HalfViews(void* ui) {
  const int screen = half_screen(), w = global<int32_t>(rva::kOutputW);
  if (!screen || !ui) return;
  uint8_t* const head = at<uint8_t*>(ui, kUiViews);
  for (uint8_t* node = at<uint8_t*>(head, 0); !node[kNodeEnd] && n_ < int(std::size(swapped_)); node = next(node)) {
    if (!node[kNodeShown] || at<uint32_t>(node, kNodeKind)) continue;
    void*& texture = at<void*>(node, kNodeTexture);
    // One painted before a switch has the picture's own width, and is laid over it as the game does.
    if (!texture || field<int>(texture, kPooledW) != screen) continue;
    Texture* t = squeezed(texture, w);
    if (!t) {
      g_unsqueezed++;
      continue;
    }
    swapped_[n_++] = {&texture, texture};
    texture = t;
  }
}
HalfViews::~HalfViews() {
  while (n_) n_--, *swapped_[n_].where = swapped_[n_].own;
}

void half_done() {
  while (g_count) pool_release(g_views[--g_count].to);
  pool_release(std::exchange(g_backdrop, nullptr));
}

std::string half_status() {
  if (!g_asked) return {};
  char b[256];
  snprintf(b, sizeof b, "%s, switched %u times, HUD squeezed %u times, missed %u, its backdrop drawn %u times, effect graphs %u wide, restarted %u times",
           !g_ready ? "not possible" : g_on ? "on" : "off", g_switches.load(), g_squeezed.load(), g_unsqueezed.load(), g_backdrops.load(), g_graph_width.load(),
           g_graph_restarts.load());
  return b;
}

}  // namespace overlap
