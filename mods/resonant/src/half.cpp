#include "half.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

#include "core/config.h"
#include "core/hook.h"
#include "core/log.h"
#include "game.h"

namespace aberrant {
namespace {

using namespace th;

// The UI object's fifth method: (self, d3d texture to draw into, its view, ?, HDR, the renderer's settings). A compute shader
// that reads each full-screen view's texture texel by texel, 1:1.
constexpr Target kComposite{"composite UI", 0x353e3c0,
                            "48 8b c4 48 89 58 08 4c 89 48 20 48 89 50 10 55 56 57 41 54 41 55 41 56 41 57 48 8d 6c 24 90 48 81 ec 70 "
                            "01 00 00 c5 f8 29 70 b8 4c 8b ea"};
//   the second one: keeps the output's size for the text
constexpr Target kUiSize{"UI output size", 0x353e010, "4c 8b 41 50 48 8b 02 49 89 80 48 08 00 00 c3"};
constexpr size_t kUiInner = 0x50, kUiInnerSize = 0x848;
//   and the first: (self, d3d texture). The picture so far, which the page's panels show through themselves (tinted, blurred). The
//   page is told its size and lays it out 1:1, so it has to be as wide as the page.
constexpr Target kUiBackdrop{"UI backdrop", 0x353dee0,
                             "48 85 d2 0f 84 16 01 00 00 57 48 83 ec 20 48 8b f9 48 89 5c 24 30 48 8b 49 50 e8"};
// Its views: a std::map, whose nodes are {left, parent, right, u8 colour, u8 is the end}.
constexpr size_t kUiViews = 0x20, kNodeEnd = 0x19, kNodeShown = 0x38, kNodeKind = 0x8c, kNodeTexture = 0x98;
// The engine's texture, a handle to the d3d one: {d3d texture, u32 width, u32 height, .., u8 format at 0x14}.
struct Texture {
  void* d3d;
  uint32_t width, height, unknown;
  uint8_t format;
};
static_assert(offsetof(Texture, format) == 0x14);
constexpr size_t kD3dFormat = 0x14;  // in the d3d one, which starts with its u32 width and height
constexpr uintptr_t kPool = 0x61176b0;  // pointer: the engine's texture pool
struct TextureDesc {
  uint32_t width, height, depth = 1, mips = 1;
  uint8_t format;
  uint32_t flags = 1;
  uint32_t clear[4]{};
  uint32_t last = ~0u;
};
static_assert(sizeof(TextureDesc) == 0x2c);
constexpr Target kTake{"take a texture", 0x2ff9af0,  // (pool, desc, name, out: null before)
                       "48 89 5c 24 20 4c 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8d 6c 24 d9 48 81 ec d0 00 00 00 4d 8b e9 49 8b f0"};
constexpr Target kToTarget{"barrier to render target", 0x1d6d830,
                           "48 89 5c 24 08 57 48 83 ec 40 65 48 8b 04 25 58 00 00 00 48 8b f9 8b 15 ?? ?? ?? ?? 48 8b 1c d0"};
constexpr Target kToShader{"barrier to shader resource", 0x1d6d580,
                           "48 89 5c 24 08 57 48 83 ec 40 65 48 8b 04 25 58 00 00 00 48 8b d9 8b 15 ?? ?? ?? ?? 48 8b 3c d0"};

// Where a picture's shape comes from output width / height, to be compared with the camera's: they read the width here instead.
constexpr Target kShapeReads[] = {
    {"post effects' shape", 0x2ff6abd, "c5 f2 2a 0d 7b ba 17 03"},
    {"post effects' bars", 0x2ff6ce9, "c5 3a 2a 05 4f b8 17 03"},
    {"HUD's bars", 0x2ff3301, "c5 ca 2a 35 37 f2 17 03"},
};
constexpr uintptr_t kShapeWidth = 0x62af980;  // u32, ours: the unused end of .data's last page

// The effect graphs (the Hiss' haze, distortions, dissolves) are run by the game's side, which has the sizes from globals of its
// own; the HUD reads those too, so they stay. Once per update this system copies them into the graphs' resource, and at a
// difference it sends what restarts the graphs: (query, enabled, .., resource, ..).
constexpr Target kGraphSizes{"effect graphs' sizes", 0x1b252a0,
                             "48 89 5c 24 08 48 89 74 24 18 57 41 54 41 55 41 56 41 57 48 81 ec b0 02 00 00 c5 f8 29 b4 24 a0 02 00 "
                             "00 4d 8b f8 4c 8b e9 80 3a 00 0f 84"};
constexpr uintptr_t kGameSizes = 0x5cb6768;  // u32 width, height: render, post effects, output. The resource starts with the same.

std::atomic<bool> g_hooked{false}, g_on{false};
bool g_reads_ours = false;
uint32_t g_full[4];  // output and render size as the game asked for them
std::atomic<uint32_t> g_switches{0}, g_squeezed{0}, g_textures{0}, g_unsqueezed{0}, g_backdrops{0};
bool g_painted = false;  // the HUD, since it was last squeezed

constexpr size_t kOutputAt = kSelfOutput - kSelfSettings, kRenderAt = kSelfRender - kSelfSettings;
// Even, and at least that wide: an upscaler's ratio must not grow.
constexpr uint32_t half_of(uint32_t w) { return (w / 2 + 1) & ~1u; }

void sizes(const uint8_t* block, uint32_t* out) { memcpy(out, block + kOutputAt, 8), memcpy(out + 2, block + kRenderAt, 8); }

void (*o_apply)(void*, const void*, int);
void hk_apply(void* self, const void* settings, int force) {
  sizes(static_cast<const uint8_t*>(settings), g_full);
  if (!g_on) return o_apply(self, settings, force);
  alignas(16) uint8_t block[kSettingsSize];
  memcpy(block, settings, sizeof block);
  const uint32_t output = half_of(g_full[0]), render = half_of(g_full[2]);
  memcpy(block + kOutputAt, &output, 4), memcpy(block + kRenderAt, &render, 4);
  o_apply(self, block, force);
}

// --- the effect graphs ---------------------------------------------------------------------------------------------
std::atomic<uint32_t> g_graph_width{0}, g_graph_restarts{0};
void (*o_graph_sizes)(void*, const uint8_t*, void*, uint32_t*, void*, void*);
void hk_graph_sizes(void* query, const uint8_t* enabled, void* p3, uint32_t* sizes, void* p5, void* p6) {
  if (!*enabled) return o_graph_sizes(query, enabled, p3, sizes, p5, p6);
  const bool on = g_on;
  uint32_t game[6];
  for (size_t i = 0; i < 6; i++) game[i] = global<uint32_t>(kGameSizes + 4 * i);
  bool halved = true;
  for (size_t i = 0; i < 6; i += 2) halved &= sizes[i] == half_of(game[i]) && sizes[i + 1] == game[i + 1];
  // It must see a difference when the half width was switched, and otherwise only the game's own.
  if (halved && on) memcpy(sizes, game, sizeof game);
  else if (on) sizes[0] = 0;
  if (halved != on) g_graph_restarts++;
  o_graph_sizes(query, enabled, p3, sizes, p5, p6);
  if (on)
    for (size_t i = 0; i < 6; i += 2) sizes[i] = half_of(sizes[i]);
  g_graph_width = sizes[0];
}

// --- the HUD ----------------------------------------------------------------------------------------------------
struct Squeezed {
  uint8_t* node;
  Texture* from;
  Texture* to;
  bool used;
} g_views[8]{};

template <typename T>
T& at(void* p, size_t offset) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset); }

uint8_t* next(uint8_t* n) {
  auto child = [](uint8_t* p, size_t side) { return at<uint8_t*>(p, side); };
  if (uint8_t* r = child(n, 0x10); !r[kNodeEnd]) {
    while (!child(r, 0)[kNodeEnd]) r = child(r, 0);
    return r;
  }
  uint8_t* up = child(n, 8);
  while (!up[kNodeEnd] && n == child(up, 0x10)) n = up, up = child(n, 8);
  return up;
}

Texture* take(uint32_t w, uint32_t h, uint8_t format, const char* name) {
  const TextureDesc d{.width = w, .height = h, .format = format};
  Texture* t = nullptr;
  target_fn<void (*)(void*, const TextureDesc*, const char*, Texture**)>(kTake)(global<void*>(kPool), &d, name, &t);
  if (t) g_textures++;
  return t;
}
void give(Texture* t) {
  if (t) target_fn<void (*)(void*)>(kGiveBack)(t), g_textures--;
}
void give_back(Squeezed& s) { give(s.to), s = {}; }
// All of `from` over all of `to`: binds, samples between texels.
void stretch(void* from, Texture* to) {
  Texture source{.d3d = from};
  auto to_target = target_fn<void (*)(void*)>(kToTarget), to_shader = target_fn<void (*)(void*)>(kToShader);
  to_shader(from), to_target(to->d3d);
  target_fn<void (*)(void*, void*, int, float, char)>(kDrawGamma)(&source, to, 0, 1.f, 0);
  to_shader(to->d3d);
}

// The view's texture at half the width, drawn again if the HUD was painted since.
Texture* squeeze(uint8_t* node, Texture* from, uint32_t w, uint32_t h) {
  Squeezed* s = nullptr;
  for (Squeezed& v : g_views)
    if (v.node == node) s = &v;
  for (Squeezed& v : g_views)
    if (!s && !v.node) s = &v;
  if (!s) return nullptr;
  bool draw = g_painted || s->from != from;
  if (s->to && (s->to->width != w || s->to->height != h || s->to->format != from->format)) give_back(*s);
  if (!s->to) {
    if (!(s->to = take(w, h, from->format, "aberrant_half_ui"))) return nullptr;
    draw = true;
  }
  s->node = node, s->from = from, s->used = true;
  if (draw) stretch(from->d3d, s->to), g_squeezed++;
  return s->to;
}

// The game sets it before each render's paint; the second eye's paint is left out.
void text_width(void* ui, int w) {
  if (void* inner = at<void*>(ui, kUiInner)) at<int>(inner, kUiInnerSize) = w;
}

// The picture at the page's width, or the panels would show it twice as large, and nothing past the middle.
Texture* g_backdrop = nullptr;
void (*o_backdrop)(void*, void*);
void hk_backdrop(void* ui, void* picture) {
  if (!picture) return o_backdrop(ui, picture);
  Texture* old = g_backdrop;
  if (!g_on) {
    o_backdrop(ui, picture);
    give(old), g_backdrop = nullptr;
    return;
  }
  const uint32_t w = 2 * at<uint32_t>(picture, 0), h = at<uint32_t>(picture, 4);
  const uint8_t format = at<uint8_t>(picture, kD3dFormat);
  const bool fits = old && old->width == w && old->height == h && old->format == format;
  if (!fits) g_backdrop = take(w, h, format, "aberrant_ui_backdrop");
  if (g_backdrop) stretch(picture, g_backdrop), g_backdrops++;
  o_backdrop(ui, g_backdrop ? g_backdrop->d3d : picture);
  if (!fits) give(old);
}

void (*o_composite)(void*, const uint32_t*, void*, void*, char, void*);
void hk_composite(void* self, const uint32_t* target, void* view, void* p4, char hdr, void* settings) {
  if (g_on) text_width(self, 2 * int(target[0]));
  struct Swapped { uint8_t* node; Texture* own; } swapped[std::size(g_views)];
  size_t n = 0;
  for (Squeezed& v : g_views) v.used = false;
  uint8_t* const head = at<uint8_t*>(self, kUiViews);
  for (uint8_t* node = at<uint8_t*>(head, 0); !node[kNodeEnd]; node = next(node)) {
    if (!node[kNodeShown] || at<uint32_t>(node, kNodeKind)) continue;
    auto* from = at<Texture*>(node, kNodeTexture);
    // Only what is twice as wide as the picture: one painted before a switch goes on as the game does it.
    if (!from || from->width != 2 * target[0] || from->height != target[1]) continue;
    Texture* to = squeeze(node, from, target[0], target[1]);
    if (!to) {
      g_unsqueezed++;
      continue;
    }
    swapped[n++] = {node, from}, at<Texture*>(node, kNodeTexture) = to;
  }
  g_painted = false;
  for (Squeezed& v : g_views)
    if (v.node && !v.used) give_back(v);
  o_composite(self, target, view, p4, hdr, settings);
  while (n--) at<Texture*>(swapped[n].node, kNodeTexture) = swapped[n].own;
}

// --- the shape of the picture --------------------------------------------------------------------------------------
void read_ours() {
  if (std::exchange(g_reads_ours, true)) return;
  set_global(kShapeWidth, global<uint32_t>(kOutputSize));
  for (const Target& t : kShapeReads) {
    auto* p = reinterpret_cast<uint8_t*>(game_image().at(t.rva)) + 4;
    const int32_t d = int32_t(kShapeWidth - (t.rva + 8));
    DWORD old;
    if (!VirtualProtect(p, 4, PAGE_EXECUTE_READWRITE, &old)) {
      TH_LOG("half width: %s can't be changed: bars and lens effects may be wrong", t.name);
      continue;
    }
    memcpy(p, &d, 4);
    VirtualProtect(p, 4, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 4);
  }
}

}  // namespace

bool half_wanted() { return cfg_bool("stereo.half_width", false); }
bool half_ready() { return g_hooked; }
bool half_on() { return g_on; }

bool half_install() {
  bool ok = true;
  for (const Target* t : {&kApply, &kComposite, &kUiSize, &kUiBackdrop, &kTake, &kGiveBack, &kToTarget, &kToShader, &kGraphSizes}) ok &= target_ok(*t);
  for (const Target& t : kShapeReads) ok &= target_ok(t);
  if (ok && global<uint32_t>(kShapeWidth)) {
    TH_LOG("half width: the place for our number is in use");
    ok = false;
  }
  return ok && target_hook(kApply, (void*)hk_apply, (void**)&o_apply) &&
         target_hook(kGraphSizes, (void*)hk_graph_sizes, (void**)&o_graph_sizes) &&
         target_hook(kUiBackdrop, (void*)hk_backdrop, (void**)&o_backdrop) &&
         target_hook(kComposite, (void*)hk_composite, (void**)&o_composite) && (g_hooked = true);
}

void half_settle(void* self, bool want) {
  want &= g_hooked;
  if (want == g_on) return;
  alignas(16) uint8_t block[kSettingsSize];
  memcpy(block, static_cast<uint8_t*>(self) + kSelfSettings, sizeof block);
  half_undo(block);
  g_on = want;
  if (want) read_ours();
  hk_apply(self, block, 0);
  if (g_switches++ < 40)
    TH_LOG("half width: %s: output %ux%u, render %ux%u", want ? "on" : "off", global<uint32_t>(kOutputSize),
           global<uint32_t>(kOutputSize + 4), global<uint32_t>(kRenderSize), global<uint32_t>(kRenderSize + 4));
}

void half_render() {
  if (g_reads_ours) set_global(kShapeWidth, global<uint32_t>(kOutputSize) * (g_on ? 2 : 1));
}

int half_paint_width(void* ui, int w) {
  g_painted = true;
  if (!g_on) return w;
  text_width(ui, 2 * w);
  return 2 * w;
}

void half_undo(uint8_t* settings) {
  if (g_on) memcpy(settings + kOutputAt, g_full, 4), memcpy(settings + kRenderAt, g_full + 2, 4);
}

void half_trace(std::vector<std::string>& kv) {
  if (!g_hooked) return;
  char b[280];
  snprintf(b, sizeof b, "half=%s, switched %u times, HUD squeezed %u times, its backdrop drawn %u times, %u textures, missed %u, effect graphs %u wide, restarted %u times", g_on ? "on" : "off", g_switches.load(),
           g_squeezed.load(), g_backdrops.load(), g_textures.load(), g_unsqueezed.load(), g_graph_width.load(), g_graph_restarts.load());
  kv.push_back(b);
}

std::string half_json() {
  char b[320];
  snprintf(b, sizeof b, "{\"wanted\":%s,\"hooked\":%s,\"on\":%s,\"switches\":%u,\"squeezed\":%u,\"backdrops\":%u,\"textures\":%u,\"missed\":%u,\"graph_width\":%u,\"graph_restarts\":%u}",
           half_wanted() ? "true" : "false", g_hooked ? "true" : "false", g_on ? "true" : "false", g_switches.load(), g_squeezed.load(), g_backdrops.load(),
           g_textures.load(), g_unsqueezed.load(), g_graph_width.load(), g_graph_restarts.load());
  return b;
}

}  // namespace aberrant
