#include "panels.h"

#include <windows.h>

#include <d3d12.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/log.h"
#include "engine.h"
#include "half.h"
#include "picture_engine.h"
#include "ui_views.h"

namespace overlap {
namespace {

template <typename T>
T& at(void* p, size_t off) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + off); }
void* d3d_of(const Texture* t) { return field<void*>(t, 0); }

// What the UI library hands over: lists of {kind, offset of its arguments}, and constants to write first (0x24b47e0).
struct Commands {
  const uint32_t (*list)[2];
  const uint8_t* data;
  uint32_t count, unused;
};
static_assert(sizeof(Commands) == 0x18);
enum : uint32_t { kDraw = 6, kDrawEffect = 7, kSetTarget = 8, kClear = 9, kResolve = 0xc, kTextures = 0xe, kBeginPass = 0x18 };
constexpr size_t kEffectTexture = 0x10, kPassResolves = 0x2c;

std::atomic<bool> g_wanted{true};
bool g_ready = false;
std::atomic<const char*> g_stopped{nullptr};
std::atomic<uint32_t> g_twice{0}, g_made{0}, g_alive{0};

// The renderer's thread only.
constexpr int kKeep = 600;     // paints without such a panel until the twins go: a panel that stands still may not be repainted
int g_armed = 0;               // counts down from kKeep
void* g_view = nullptr;        // painted now
bool g_executed = false, g_used = false;  // in this paint: anything drawn; with the picture behind the page
void* g_right = nullptr;       // d3d texture: the right eye's picture, as wide as the page
bool g_second = false;         // the commands run for the right eye
struct Twin {
  Texture* ours;
  void* resource;  // the original's: a new texture may get the old one's address
};
std::unordered_map<void*, Twin> g_twins;  // by the original's d3d texture

void stop(const char* why) {
  if (!g_stopped.exchange(why)) TH_LOG("stereo: blurred panels show the left eye's picture in both: %s", why);
}

void drop(std::unordered_map<void*, Twin>::iterator t) { pool_release(t->second.ours), g_twins.erase(t), g_alive--; }
void drop_all() {
  while (!g_twins.empty()) drop(g_twins.begin());
}
void* twin_of(void* d3d) {
  const auto t = d3d ? g_twins.find(d3d) : g_twins.end();
  return t == g_twins.end() || t->second.resource != field<void*>(d3d, kD3dTexture.resource) ? d3d : d3d_of(t->second.ours);
}
// Starts with what is in the original: the page draws only where something changed.
bool make_twin(void* d3d) {
  const int w = field<int>(d3d, 0), h = field<int>(d3d, 4);
  const uint8_t format = field<uint8_t>(d3d, kD3dFormat);
  auto* const resource = field<ID3D12Resource*>(d3d, kD3dTexture.resource);
  if (auto t = g_twins.find(d3d); t != g_twins.end()) {
    void* const ours = d3d_of(t->second.ours);
    if (t->second.resource == resource && field<int>(ours, 0) == w && field<int>(ours, 4) == h && field<uint8_t>(ours, kD3dFormat) == format) return true;
    drop(t);
  }
  if (!resource || resource->GetDesc().SampleDesc.Count != 1) return stop("the page is drawn with more than one sample"), false;
  Texture* const ours = picture_take(w, h, format, "Overlap::right eye's page");
  if (!ours) return false;
  picture_stretch(ours, d3d);
  g_twins[d3d] = {ours, resource}, g_alive++, g_made++;
  return true;
}

void (*o_find_target)(void*, int, int, void**, void**, uint8_t*);
void hk_find_target(void* self, int colour, int depth, void** out, void** out_depth, uint8_t* view) {
  o_find_target(self, colour, depth, out, out_depth, view);
  if (g_second && g_view && colour != -1) *out = twin_of(*out);
}
void (*o_bind)(void*, uint32_t, void*, uint8_t, float);
void hk_bind(void* self, uint32_t slot, void* texture, uint8_t p4, float p5) { o_bind(self, slot, g_second && g_view ? twin_of(texture) : texture, p4, p5); }

struct Look {
  std::vector<int> targets;
  bool backdrop = false, resolves = false;
  bool headless = false;  // draws before it says where
};
Look look(void* self, const Commands* buffers, uint32_t n) {
  Look l;
  const int behind = field<int>(self, kBackendBackdropId);
  bool target = false;
  for (uint32_t b = 0; b < n; b++)
    for (uint32_t i = 0; i < buffers[b].count; i++) {
      const uint32_t kind = buffers[b].list[i][0];
      const uint8_t* const args = buffers[b].data + buffers[b].list[i][1];
      if (kind == kSetTarget || kind == kClear || kind == kBeginPass) {
        const int id = field<int>(args, 0);
        if (std::find(l.targets.begin(), l.targets.end(), id) == l.targets.end()) l.targets.push_back(id);
      }
      switch (kind) {
        case kBeginPass: l.resolves |= args[kPassResolves] != 0; [[fallthrough]];
        case kSetTarget: target = true; break;
        case kResolve: l.resolves = true; break;
        case kDrawEffect: l.backdrop |= field<int>(args, kEffectTexture) == behind; [[fallthrough]];
        case kDraw: l.headless |= !target; break;
        case kTextures:
          for (uint32_t t = 0, count = field<uint32_t>(args, 4); t < count; t++) l.backdrop |= field<int>(args, 8 + 4 * t) == behind;
      }
    }
  return l;
}
void* target_of(void* self, int id) {
  void *t = nullptr, *depth = nullptr;
  uint8_t is_view = 0;
  if (id != -1) o_find_target(self, id, -1, &t, &depth, &is_view);
  return t;
}

void (*o_execute)(void*, const Commands*, uint32_t, const void*, uint32_t);
void hk_execute(void* self, const Commands* buffers, uint32_t n, const void* constants, uint32_t m) {
  if (!g_view && g_twins.empty()) return o_execute(self, buffers, n, constants, m);
  const Look l = look(self, buffers, n);
  if (g_view) g_executed |= !l.targets.empty(), g_used |= l.backdrop;
  bool both = g_view && g_right && !g_stopped;
  if (both && l.resolves) stop("the page is drawn with more than one sample"), both = false;
  if (both && l.headless) stop("the page draws before it says where"), both = false;
  if (both)
    for (int id : l.targets)
      if (void* t = target_of(self, id)) both = both && make_twin(t);
  if (!both) {
    // What is drawn once only makes its twins old.
    if (g_view) drop_all();
    else
      for (int id : l.targets)
        if (auto t = g_twins.find(target_of(self, id)); t != g_twins.end()) drop(t);
    return o_execute(self, buffers, n, constants, m);
  }
  // The left eye first, as ever; then again from the same state. The library's memory is only read, and what the first run leaves
  // behind the second leaves as well.
  uint8_t state[kBackendStateSize];
  memcpy(state, &at<uint8_t>(self, kBackendState), sizeof state);
  o_execute(self, buffers, n, constants, m);
  memcpy(&at<uint8_t>(self, kBackendState), state, sizeof state);
  void*& behind = at<void*>(self, kBackendBackdrop);
  void* const left = std::exchange(behind, g_right);
  g_second = true;
  o_execute(self, buffers, n, constants, m);
  g_second = false;
  behind = left;
  g_twice++;
}

void (*o_paint_view)(void*, void*, uint64_t, uint64_t, uint8_t);
void hk_paint_view(void* ui, void* view, uint64_t w, uint64_t h, uint8_t hdr) {
  if (!g_wanted || field<uint32_t>(view, kNodeKind - kNodeView)) return o_paint_view(ui, view, w, h, hdr);
  if (!g_right) drop_all();  // 2D, or the first paint with such a panel
  g_view = view, g_executed = g_used = false;
  o_paint_view(ui, view, w, h, hdr);
  g_view = nullptr;
  if (g_used) g_armed = kKeep;
  else if (g_executed && g_armed && !--g_armed) drop_all();
}

// The picture behind the page; null after the HUD.
void (*o_backdrop)(void*, void*);
void hk_backdrop(void* ui, void* picture) {
  g_right = nullptr;
  if (!picture) return o_backdrop(ui, nullptr);
  void* const left = half_backdrop(picture, 0);
  o_backdrop(ui, left);
  Texture* const other = g_ready && g_wanted && g_armed && !g_stopped ? picture_ui_other() : nullptr;
  if (!other) return;
  picture_under_now();
  void* const right = half_backdrop(d3d_of(other), 1);
  if (right && field<int>(right, 0) == field<int>(left, 0) && field<int>(right, 4) == field<int>(left, 4)) g_right = right;
}

}  // namespace

void panels_config(const std::string& id, const std::string& v) {
  if (id == "stereo.ui_panels") g_wanted = !(v == "0" || v == "false" || v == "off" || v == "no");
}

bool panels_prepare() {
  static const bool backdrop = [] {
    const bool ok = install(rva::kUiBackdrop, reinterpret_cast<void*>(hk_backdrop), reinterpret_cast<void**>(&o_backdrop));
    g_ready = ok && function(rva::kUiPaintView) && function(rva::kUiExecute) && function(rva::kUiFindTarget) && function(rva::kUiBind) &&
              install(rva::kUiFindTarget, reinterpret_cast<void*>(hk_find_target), reinterpret_cast<void**>(&o_find_target)) &&
              install(rva::kUiBind, reinterpret_cast<void*>(hk_bind), reinterpret_cast<void**>(&o_bind)) &&
              install(rva::kUiExecute, reinterpret_cast<void*>(hk_execute), reinterpret_cast<void**>(&o_execute)) &&
              install(rva::kUiPaintView, reinterpret_cast<void*>(hk_paint_view), reinterpret_cast<void**>(&o_paint_view));
    TH_LOG("overlap: blurred panels for each eye: %s", g_ready ? "ready" : "not possible with this game");
    return ok;
  }();
  return backdrop;
}

RightPanels::RightPanels(void* ui) {
  if (!ui || g_twins.empty()) return;
  each_shown_view(ui, [&](void** texture) {
    if (n_ == int(std::size(swapped_))) return;
    const auto t = g_twins.find(d3d_of(*texture));
    if (t == g_twins.end() || twin_of(t->first) == t->first) return;
    swapped_[n_++] = {texture, *texture};
    *texture = t->second.ours;
  });
}
RightPanels::~RightPanels() {
  while (n_) n_--, *swapped_[n_].where = swapped_[n_].own;
}

std::string panels_status() {
  char b[200];
  const char* const why = g_stopped;
  snprintf(b, sizeof b, "%s%s%s, painted twice %u times, textures %u (%u made)", !g_ready ? "not possible" : g_armed ? "on the page" : "none", why ? "; stopped: " : "",
           why ? why : "", g_twice.load(), g_alive.load(), g_made.load());
  return b;
}

}  // namespace overlap
