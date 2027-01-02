#include "markers.h"

#include <windows.h>
#include <d3d12.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

#include "closeup.h"
#include "core/config.h"
#include "core/hook.h"
#include "core/log.h"
#include "game.h"
#include "half.h"
#include "markers_logic.h"
#include "pair.h"
#include "textures.h"

namespace aberrant {
namespace {

using namespace th;
using namespace markers;

// (out {x, y} 0..1, world position, the view, clamp what is behind the camera)
constexpr Target kProject{"project onto the screen", 0x181eed0,
                          "48 8b c4 55 53 56 57 41 54 41 56 41 57 48 8d 68 b8 48 81 ec 10 01 00 00 c5 f8 29 70 b8 c5 f8 29 78 a8"};
// The system that writes the reticle's facts: it runs while the player plays. ({components.., index at +0x28}, facts, state, ..)
constexpr Target kAim{"reticle", 0x1f59c00,
                      "4c 8b dc 55 57 49 8d 6b a9 48 81 ec b8 00 00 00 49 8b 00 48 8b fa 44 8b 00 41 c1 e8 03 41 f6 c0 01"};
// One view of the UI object: (ui, view, w, h, HDR). In the view: u32 kind at 0x64 (0 full-screen), its texture at 0x70.
constexpr Target kPaintView{"paint UI view", 0x353d580,
                            "48 89 5c 24 10 44 89 4c 24 20 44 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8d 6c 24 e1 48 81 ec b0 00 00 00"};
constexpr size_t kViewKind = 0x64, kViewTexture = 0x70;
// ui::UIRendererBackend, what the UI library draws with. (self, command buffers, count, constants to write first, count)
constexpr Target kExecute{"UI commands", 0x3530b70,
                          "48 8b c4 48 89 58 20 44 89 40 18 48 89 50 10 48 89 48 08 55 56 57 41 54 41 55 41 56 41 57 48 8d a8 c8 fe ff ff"};
constexpr size_t kState = 0x10, kStateSize = 0x4c - 0x10;  // bound pipeline, target size, target to resolve
constexpr size_t kBackdrop = 0x858;                        // d3d texture
// (self, colour id, depth id, out d3d texture, out d3d depth, out: the texture is a view's)
constexpr Target kFindTarget{"UI target", 0x3532350,
                             "44 89 44 24 18 89 54 24 10 55 53 56 57 41 55 41 56 41 57 48 8b ec 48 83 ec 30 4c 8b 7d 68"};
// (self, id): the d3d texture to read
constexpr Target kFindTexture{"UI texture", 0x35342e0,
                              "48 89 5c 24 18 89 54 24 10 57 48 83 ec 30 48 8b f9 4c 8d 44 24 48 48 81 c1 c8 00 00 00"};
constexpr Target kMapVertices{"map UI vertices", 0x352f2d0, "89 54 24 10 48 83 ec 28 48 81 c1 78 01 00 00 48 8d 54 24 38 e8 ?? ?? ?? ?? ba 01 00 00 00"};
constexpr Target kUnmapVertices{"unmap UI vertices", 0x352f300, "89 54 24 10 48 83 ec 28 48 81 c1 78 01 00 00 48 8d 54 24 38 e8 ?? ?? ?? ?? 41 b0 01 33 d2"};
constexpr Target kMapIndices{"map UI indices", 0x352f540, "89 54 24 10 48 83 ec 28 48 81 c1 a0 01 00 00 48 8d 54 24 38 e8 ?? ?? ?? ?? ba 01 00 00 00"};
constexpr Target kUnmapIndices{"unmap UI indices", 0x352f570, "89 54 24 10 48 83 ec 28 48 81 c1 a0 01 00 00 48 8d 54 24 38 e8 ?? ?? ?? ?? 41 b0 01 33 d2"};
// (map in the backend, &id): the entry, {buffer*, u64 stride (vertices)}. In the buffer: u64 element size at 8, u64 bytes at 0x10.
constexpr Target kFindVertices{"UI vertex buffer", 0x35399c0, "48 89 5c 24 10 48 89 74 24 18 57 48 83 ec 50 48 8b fa 4c 8b c2 48 8d 54 24 20 48 8b d9 e8"};
constexpr Target kFindIndices{"UI index buffer", 0x3539920, "48 89 5c 24 10 48 89 74 24 20 57 48 83 ec 30 48 8b fa 4c 8b c2 48 8d 54 24 20 48 8b d9 e8"};
constexpr size_t kVertices = 0x178, kIndices = 0x1a0;
constexpr uint64_t kMostBytes = 64 << 20;
// The UI library: makes the packet of a view's next picture, (view, packet** out). The byte says "all of it, not only what
// changed": what we move lies outside of what the page takes for changed.
constexpr const wchar_t* kUiLibrary = L"cohtml.WindowsDesktop.dll";
constexpr uintptr_t kPacket = 0x858c;
constexpr const char* kPacketSig = "48 89 5c 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8b ec 48 83 ec 70 45 33 f6 4c 8d b9 38 1e 00 00 4c 89 32";
constexpr size_t kPacketAll = 0x97;
// (view): adds the whole view to what has changed, and so to what is cleared. The library calls it before each picture of a view that is to
// be painted anew all the time, and sets the byte: with the byte alone, what we moved past an element's own place stays behind when it goes on.
constexpr uintptr_t kChangedAll = 0x32dc;
constexpr const char* kChangedAllSig =
    "48 83 ec 48 8b 81 d8 01 00 00 48 8d 54 24 20 0f 57 c0 48 c7 44 24 20 00 00 00 00 0f 57 c9 c7 44 24 28 00 00 00 00";

// What the commands look like.
struct Commands {
  const uint32_t (*list)[2];  // kind, offset of its arguments in `data`
  const uint8_t* data;
  uint32_t count, unused;
};
static_assert(sizeof(Commands) == 0x18);
struct Constants {
  int32_t id;
  uint32_t unused;
  const void* data;
  int32_t bytes;
  uint32_t unused2;
};
static_assert(sizeof(Constants) == 0x18);
enum : uint32_t { kPipeline = 0, kVsConstants = 1, kPsConstants = 2, kVertexBuffer = 4, kIndexBuffer = 5, kDraw = 6, kDrawEffect = 7, kSetTarget = 8,
                  kScissor = 0xa, kResolve = 0xc, kDrawPath = 0x12, kVertexBuffers = 0x13, kBeginPass = 0x18, kEndPass = 0x19 };
struct Scissor {  // texels of the target; off: all of it
  uint32_t on;    // its first byte
  float x, y, w, h;
};
constexpr size_t kEffectSize = 0x3a * 4, kEffectTransform = 0x20 * 4, kEffectName = 0x34 * 4;  // a draw with a shader of the page's own: count, start, base, ..
struct Vertex {
  float x, y, z;
  uint8_t a, b, c, d;  // registers: transform (b & 15) << 8 | a, look c << 4 | b >> 4
  float uv[4];
};
static_assert(sizeof(Vertex) == 0x20);
// The outlines of vector pictures, the key's icon beside a prompt among them: {index count, first, base vertex, instances, first instance}. The
// vertex buffer holds {f32 x, y, two for the edge}; a second one says for each instance, in 4 bytes, what a Vertex says in a, b, c, d.
constexpr size_t kPathVertex = 0x10, kPathInstance = 4;

// --- options, state --------------------------------------------------------------------------------------------------
std::atomic<bool> g_markers{true}, g_reticle{true};
std::atomic<int> g_hidden{0};
std::atomic<double> g_strength{0.6}, g_nearest{2};
std::atomic<int> g_dump{0};  // paints to describe in the log
std::atomic<bool> g_installed{false};
bool g_active = false;       // this pair's HUD is painted for each eye
std::atomic<uint64_t> g_all_until{0};  // GetTickCount64: whole pictures from the page until then

std::mutex g_anchor_mu;
std::vector<Anchor> g_anchors;  // the last few pairs'
std::atomic<uint64_t> g_pair{0}, g_aim_at{0}, g_projected{0};
std::atomic<float> g_aim_x{0.5f}, g_aim_y{0.5f};  // where the page puts the reticle, 0..1

Depths g_depths;
Stills g_stills;
Markers g_marked;
uint64_t g_paint = 0;  // one per paint of a view for both eyes

struct Stats {
  std::atomic<uint32_t> paints{0}, calls{0}, exact{0}, near_{0}, still{0}, reticle{0}, hidden{0}, segments{0}, loose{0}, samples{0}, paths{0}, other{0}, resolves{0}, chance{0}, twice{0}, bars{0};
} g_stats;
std::atomic<const char*> g_stopped{nullptr};
std::atomic<double> g_aim_m{0};

double seconds() {
  LARGE_INTEGER f, t;
  QueryPerformanceFrequency(&f), QueryPerformanceCounter(&t);
  return double(t.QuadPart) / double(f.QuadPart);
}
template <typename T>
T& at(void* p, size_t offset) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset); }
void stop(const char* why) {
  if (!g_stopped.exchange(why)) TH_LOG("stereo: markers go back to the screen: %s", why);
}

// --- the game's side: what it projects -------------------------------------------------------------------------------
uintptr_t (*o_project)(float*, const float*, const uint8_t*, uint8_t);
uintptr_t hk_project(float* out, const float* world, const uint8_t* view, uint8_t clamp) {
  Anchor a{{world[0], world[1], world[2]}, 0, 0, 0, g_pair};
  const uintptr_t r = o_project(out, world, view, clamp);
  if (!g_markers || GetTickCount64() >= g_all_until) return r;  // 2D
  double m[16];
  memcpy(m, view + kView.world_to_clip, sizeof m);
  a.x = out[0], a.y = out[1], a.z = float(a.world[0] * m[3] + a.world[1] * m[7] + a.world[2] * m[11] + m[15]);
  if (!(a.z > 0.1f && a.z < 1e5f && a.x > -0.05f && a.x < 1.05f && a.y > -0.05f && a.y < 1.05f)) return r;
  g_projected++;
  std::lock_guard lk(g_anchor_mu);
  if (g_anchors.size() < 1024) g_anchors.push_back(a);
  return r;
}

void (*o_aim)(void*, void*, void*, void*, void*);
void hk_aim(void* components, void* facts, void* state, void* p4, void* p5) {
  if (at<uint32_t>(at<void*>(state, 0), 0) >> 3 & 1) {  // the test it starts with
    // Its first component: {f32 x, y, ..}, 0x30 bytes each. It writes them out as percentages for left and top.
    const auto* offsets = at<const uint8_t*>(components, 0) + at<uint64_t>(components, 0x28) * 0x30;
    float xy[2];
    memcpy(xy, offsets, sizeof xy);
    g_aim_x = xy[0], g_aim_y = xy[1];
    g_aim_at = GetTickCount64();
  }
  o_aim(components, facts, state, p4, p5);
}

void (*o_packet)(void*, uint8_t**);
void (*g_changed_all)(void*);
void hk_packet(void* view, uint8_t** out) {
  const bool all = GetTickCount64() < g_all_until;
  if (all) g_changed_all(view);
  o_packet(view, out);
  if (all && out && *out) (*out)[kPacketAll] = 1;
}

// --- vertices and indices: the library writes them into memory of ours, which we can read ------------------------------
struct Buffer {
  std::unique_ptr<uint8_t[]> ours;
  uint64_t bytes = 0, element = 0;
  void* real = nullptr;  // mapped now
};
std::unordered_map<int, Buffer> g_vertices, g_indices;

Buffer* describe(void* self, int id, bool vertices) {
  void* const* entry = target_fn<void* const* (*)(void*, const int*)>(vertices ? kFindVertices : kFindIndices)(
      static_cast<uint8_t*>(self) + (vertices ? kVertices : kIndices), &id);
  if (!entry || !entry[0]) return nullptr;
  Buffer& b = (vertices ? g_vertices : g_indices)[id];
  const uint64_t bytes = at<uint64_t>(entry[0], 0x10);
  if (!bytes || bytes > kMostBytes) return nullptr;
  if (b.bytes != bytes) b.ours = std::make_unique<uint8_t[]>(bytes), b.bytes = bytes;
  b.element = vertices ? uint64_t(uintptr_t(entry[1])) : at<uint64_t>(entry[0], 8);
  return &b;
}
template <typename Map>
void* map_ours(Map map, void* self, int id, bool vertices) {
  void* real = map(self, id);
  if (!g_active) (vertices ? g_vertices : g_indices).erase(id);  // what we know of it gets old now
  if (!g_active || !real) return real;
  Buffer* b = describe(self, id, vertices);
  if (!b) return real;
  b->real = real;
  return b->ours.get();
}
template <typename Unmap>
void unmap_ours(Unmap unmap, void* self, int id, std::unordered_map<int, Buffer>& buffers) {
  if (auto it = buffers.find(id); it != buffers.end())
    if (void* real = std::exchange(it->second.real, nullptr)) memcpy(real, it->second.ours.get(), it->second.bytes);
  unmap(self, id);
}
void* (*o_map_v)(void*, int);
void* (*o_map_i)(void*, int);
void (*o_unmap_v)(void*, int);
void (*o_unmap_i)(void*, int);
void* hk_map_v(void* self, int id) { return map_ours(o_map_v, self, id, true); }
void* hk_map_i(void* self, int id) { return map_ours(o_map_i, self, id, false); }
void hk_unmap_v(void* self, int id) { unmap_ours(o_unmap_v, self, id, g_vertices); }
void hk_unmap_i(void* self, int id) { unmap_ours(o_unmap_i, self, id, g_indices); }

// --- the right eye's pictures: one for each texture the library draws into ----------------------------------------------
struct Twin {
  Texture* ours = nullptr;
  void* resource = nullptr;  // the original's: a new one may get the old one's address
  uint64_t used = 0;
};
std::unordered_map<void*, Twin> g_twins;  // by the original's d3d texture
bool g_second = false;                    // the library draws for the right eye
std::unordered_map<void*, uint64_t> g_good;  // views whose twin is as new as they are

void drop_twins() {
  for (auto& [d3d, t] : g_twins) give(t.ours);
  g_twins.clear(), g_good.clear();
}
void* twin_of(void* d3d) {
  if (!d3d) return d3d;
  auto it = g_twins.find(d3d);
  if (it == g_twins.end() || it->second.resource != at<void*>(d3d, kD3dTexture.resource)) return d3d;
  it->second.used = g_paint;
  return it->second.ours->d3d;
}
bool make_twin(void* d3d) {
  const uint32_t w = at<uint32_t>(d3d, 0), h = at<uint32_t>(d3d, 4);
  const uint8_t format = at<uint8_t>(d3d, kD3dFormat);
  auto* resource = at<ID3D12Resource*>(d3d, kD3dTexture.resource);
  Twin& t = g_twins[d3d];
  if (t.ours && t.resource == resource && t.ours->width == w && t.ours->height == h && t.ours->format == format) return t.used = g_paint, true;
  give(std::exchange(t.ours, nullptr));
  if (!resource || resource->GetDesc().SampleDesc.Count != 1) {
    g_twins.erase(d3d), g_stats.samples++;
    stop("the page is drawn with more than one sample");
    return false;
  }
  Texture* ours = take(w, h, format, "aberrant_right_ui");
  if (!ours) {
    g_twins.erase(d3d);
    return false;
  }
  stretch(d3d, ours);  // what is in it stays, where the page only adds to it
  t = {ours, resource, g_paint};
  return true;
}

void (*o_find_target)(void*, int, int, void**, void**, uint8_t*);
void hk_find_target(void* self, int colour, int depth, void** out, void** out_depth, uint8_t* view) {
  o_find_target(self, colour, depth, out, out_depth, view);
  if (g_second && colour != -1) *out = twin_of(*out);
}
void* (*o_find_texture)(void*, int);
void* hk_find_texture(void* self, int id) {
  void* t = o_find_texture(self, id);
  return g_second ? twin_of(t) : t;
}

// --- a paint, looked through before it runs ----------------------------------------------------------------------------
uint8_t* g_view = nullptr;  // painted now, for both eyes
std::unordered_map<int, std::vector<uint8_t>> g_constants;  // as the library wrote them last
std::vector<int> g_changed;                                  // those that hold something of ours on the GPU

struct Change {
  double q = 0, alpha = 1;
  bool moved = false;
  bool operator==(const Change&) const = default;
};
struct Key {
  int id;
  uint32_t row;
  bool look;  // of the pixel shader's constants: how the element looks
  auto operator<=>(const Key&) const = default;
};
struct Segment {  // commands that run with the same constants
  uint32_t buffer = 0, first = 0;
  int vs = -1, ps = -1;  // bound there: a write puts them in new memory, so they are bound again after it
  std::map<Key, Change> changes;
};
struct Part {  // the vertices of a draw with one transform
  uint32_t row;
  std::vector<uint32_t> looks;
  float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
};

bool rows_of(int id, uint32_t row, float (*out)[4]) {
  auto it = g_constants.find(id);
  if (it == g_constants.end() || it->second.size() < (size_t(row) + 4) * 16) return false;
  memcpy(out, it->second.data() + size_t(row) * 16, 64);
  return true;
}

struct Patch {  // a command that each eye gets with arguments of its own
  uint32_t buffer, index;
  Scissor cut{};            // a rectangle that cuts, and
  double width = 0, height = 0;  // the target's size in texels
  bool still = false;       // something under it stays on the screen
  std::vector<double> qs;   // what is moved under it, by depth
  std::vector<uint8_t> effect;  // or a draw with its transform inside
};

struct Plan {
  std::vector<Segment> segments;
  std::vector<Patch> patches;  // in the order of the commands
  std::vector<int> targets;
  bool changes = false;
  bool fresh = false, waiting = false;  // a place got its marker in this paint; something near a place without one stayed on the screen
};

Change decide(const Piece& piece, const std::vector<Anchor>& anchors, int* last, bool playing, Plan* plan, const char** what, int* which) {
  Change c;
  *what = "flat", *which = -1;
  const double cx = (piece.x0 + piece.x1) / 2, cy = (piece.y0 + piece.y1) / 2;
  // The dot and its ring are 13 and 24 texels at 1080p, and in the middle unless the game moves them.
  auto beside = [&](double x, double y) { return std::abs(cx - x) < 0.006 && std::abs(cy - y) < 0.011; };
  const bool reticle = playing && piece.x1 - piece.x0 < 0.03 && piece.y1 - piece.y0 < 0.054 && (beside(g_aim_x, g_aim_y) || beside(0.5, 0.5));
  if (g_markers) {
    bool exact = false, bar = false;
    int i = match(piece, anchors, *last, &exact, [&](const Anchor& a) {
      const bool marked = g_marked.marked(a);
      plan->waiting |= !marked;
      return marked;
    }, playing, &bar);
    // A thing of the HUD with a bar's shape stays where it is while the place moves on.
    if (bar && !g_stills.still(piece, newest(anchors, size_t(i)), g_pair)) exact = true, g_stats.bars++;
    if (exact) {
      bool fresh;
      if (!g_marked.on(anchors[size_t(i)], playing, &fresh)) i = -1, exact = false, g_stats.chance++, *what = "by chance";
      plan->fresh |= fresh;
    }
    if (reticle && !exact) {
      // a marker near the middle doesn't take it along
    } else if (i >= 0 && !exact && g_stills.still(piece, newest(anchors, size_t(i)), g_pair)) {
      g_stats.still++, *what = "still";
    } else if (i >= 0) {
      if (exact) *last = i;
      const Marked& t = g_depths.target(newest(anchors, size_t(i)), closeup_grid());
      (exact ? g_stats.exact : g_stats.near_)++;
      if (t.hidden) g_stats.hidden++;
      *what = exact ? "marker" : "part", *which = i;
      return {t.q, t.alpha, true};
    }
  }
  if (g_reticle && reticle) {
    c.q = g_depths.aim(cx, cy, closeup_grid()), c.moved = true;
    g_aim_m = c.q > 0 ? 1 / c.q : 0;
    g_stats.reticle++, *what = "reticle";
  }
  return c;
}

bool look_through(void* self, const Commands* buffers, uint32_t n, Plan* plan) {
  std::vector<Anchor> anchors;
  if (g_markers) {
    std::lock_guard lk(g_anchor_mu);
    anchors = g_anchors;
  }
  const bool playing = GetTickCount64() - g_aim_at < 150;
  void* const view_texture = at<Texture*>(g_view, kViewTexture) ? at<Texture*>(g_view, kViewTexture)->d3d : nullptr;
  int vs = -1, ps = -1, vb = -1, instances = -1, ib = -1, last = -1;
  bool bound = false, final_ = false;
  double final_width = 0, final_height = 0;
  size_t cut = SIZE_MAX;  // the rectangle that cuts now, of plan->patches
  plan->segments.emplace_back();
  auto target = [&](int colour) {
    bound = true, final_ = false, cut = SIZE_MAX;  // the backend sets the rectangle to all of a new target
    if (colour == -1) return;
    void *t = nullptr, *d = nullptr;
    uint8_t view = 0;
    o_find_target(self, colour, -1, &t, &d, &view);
    if (!t) return;
    final_ = t == view_texture, final_width = at<uint32_t>(t, 0), final_height = at<uint32_t>(t, 4);
    if (std::find(plan->targets.begin(), plan->targets.end(), colour) == plan->targets.end()) plan->targets.push_back(colour);
  };
  const int dump = g_dump;
  for (uint32_t b = 0; b < n; b++)
    for (uint32_t i = 0; i < buffers[b].count; i++) {
      const uint8_t* p = buffers[b].data + buffers[b].list[i][1];
      auto u = [&](size_t k) { uint32_t v; memcpy(&v, p + 4 * k, 4); return v; };
      const uint32_t kind = buffers[b].list[i][0];
      switch (kind) {
        case kVsConstants: case kPsConstants:
          for (uint32_t k = 0; k < u(1); k++)  // as the backend does it: there is one place for each, whatever the first number says
            if (int(u(2 + k)) != -1) (kind == kVsConstants ? vs : ps) = int(u(2 + k));
          break;
        case kVertexBuffer: vb = int(u(0)); break;
        case kVertexBuffers:
          for (uint32_t k = 0; k < u(1); k++)
            if (u(0) + k < 2) (u(0) + k ? instances : vb) = int(u(2 + k));
          break;
        case kIndexBuffer: ib = int(u(0)); break;
        case kSetTarget: case kBeginPass: target(int(u(0))); break;
        case kResolve: g_stats.resolves++; stop("the page is drawn with more than one sample"); return false;
        case kScissor: {
          if (!final_) break;
          Scissor r;
          memcpy(&r, p, sizeof r);
          cut = SIZE_MAX;
          if (r.on & 0xff) cut = plan->patches.size(), plan->patches.push_back({b, i, r, final_width, final_height});
          if (dump) TH_LOG("ui: call %u draw %u.%u cuts: %d, %.1f %.1f, %.1f x %.1f", g_stats.calls.load(), b, i, int(r.on & 0xff), r.x, r.y, r.w, r.h);
          break;
        }
        case kDraw: case kDrawEffect: case kDrawPath: {
          if (!bound) {  // it goes on with the target of the call before, which would be the other eye's
            g_stats.loose++;
            stop("the page's drawing comes in pieces we don't know");
            return false;
          }
          if (!final_) break;
          auto v = g_vertices.find(vb), x = g_indices.find(ib);
          const uint64_t count = u(0), start = u(1), base = u(2);
          auto readable = [&](size_t vertex) {
            if (v == g_vertices.end() || x == g_indices.end() || v->second.element != vertex) return false;
            const uint64_t element = x->second.element;
            return (element == 2 || element == 4) && (start + count) * element <= x->second.bytes && count <= 1 << 20;
          };
          // f(x, y, what the vertex says of its transform and look): for each vertex the draw uses
          auto each = [&](auto f) {
            for (uint64_t k = start; k < start + count; k++) {
              uint32_t index = 0;
              memcpy(&index, x->second.ours.get() + k * x->second.element, x->second.element);
              const uint64_t size = v->second.element;
              if ((base + index + 1) * size > v->second.bytes) continue;
              const uint8_t* at_ = v->second.ours.get() + (base + index) * size;
              float xy[2];
              memcpy(xy, at_, sizeof xy), f(xy[0], xy[1], at_ + offsetof(Vertex, a));
            }
          };
          std::vector<Part> parts;
          auto part_of = [&](const uint8_t* who) -> Part& {
            const uint32_t row = (who[1] & 15u) << 8 | who[0], look = uint32_t(who[2]) << 4 | who[1] >> 4;
            Part* part = nullptr;
            for (size_t j = parts.size(); j-- && !part;)
              if (parts[j].row == row) part = &parts[j];
            if (!part) part = &parts.emplace_back(Part{.row = row, .looks = {}});
            if (std::find(part->looks.begin(), part->looks.end(), look) == part->looks.end()) part->looks.push_back(look);
            return *part;
          };
          auto reach = [](Part& part, float px, float py) {
            part.x0 = std::min(part.x0, px), part.x1 = std::max(part.x1, px);
            part.y0 = std::min(part.y0, py), part.y1 = std::max(part.y1, py);
          };
          bool known = kind != kDrawPath && readable(sizeof(Vertex));
          const Scissor* box = nullptr;  // of an outline we can't read: the rectangle it is cut with, which fits it
          if (known) each([&](float px, float py, const uint8_t* who) { reach(part_of(who), px, py); });
          if (auto who = g_vertices.find(instances); kind == kDrawPath && who != g_vertices.end() && who->second.element == kPathInstance) {
            const uint64_t n_ = u(3), first = u(4);
            const bool outline = readable(kPathVertex);
            if (!outline && cut != SIZE_MAX) box = &plan->patches[cut].cut;
            known = (outline || box) && n_ <= 4096 && (first + n_) * kPathInstance <= who->second.bytes;
            for (uint64_t k = first; known && k < first + n_; k++) part_of(who->second.ours.get() + k * kPathInstance);
            if (known && outline)
              each([&](float px, float py, const uint8_t*) {
                for (Part& part : parts) reach(part, px, py);
              });
          }
          if (kind == kDrawPath && known) g_stats.paths++;
          else if (kind != kDraw) g_stats.other++;
          if (dump && (kind != kDraw || !known))
            TH_LOG("ui: call %u draw %u.%u kind %u \"%.40s\", %u indices, vertices of %u bytes, %u instances of %u: %s", g_stats.calls.load(), b, i, kind,
                   kind == kDrawEffect ? at<const char*>(const_cast<uint8_t*>(p), kEffectName) : "", u(0),
                   v == g_vertices.end() ? 0u : unsigned(v->second.element), kind == kDrawPath ? u(3) : 0u,
                   kind == kDrawPath && g_vertices.count(instances) ? unsigned(g_vertices[instances].element) : 0u,
                   !known ? "NOT looked at" : box ? "looked at, by its rectangle" : "looked at");
          if (!known) break;
          if (kind == kDrawEffect) {  // one transform for all of it, in the command: the vertices' rows say nothing
            for (const Part& part : parts) {
              parts[0].x0 = std::min(parts[0].x0, part.x0), parts[0].x1 = std::max(parts[0].x1, part.x1);
              parts[0].y0 = std::min(parts[0].y0, part.y0), parts[0].y1 = std::max(parts[0].y1, part.y1);
            }
            if (parts.size() > 1) parts.resize(1);
          }
          for (const Part& part : parts) {
            float m[4][4];
            if (kind == kDrawEffect) memcpy(m, p + kEffectTransform, sizeof m);
            else if (!rows_of(vs, part.row, m)) continue;
            Piece piece{1e9, 1e9, -1e9, -1e9, 0, 0};
            auto place = [&](double px, double py, double* ox, double* oy) {
              const double w = px * m[3][0] + py * m[3][1] + m[3][3];
              *ox = (px * m[0][0] + py * m[0][1] + m[0][3]) / w, *oy = (px * m[1][0] + py * m[1][1] + m[1][3]) / w;
            };
            for (int k = 0; k < 4; k++) {
              double ox, oy;
              place(k & 1 ? part.x1 : part.x0, k & 2 ? part.y1 : part.y0, &ox, &oy);
              piece.x0 = std::min(piece.x0, ox), piece.x1 = std::max(piece.x1, ox);
              piece.y0 = std::min(piece.y0, oy), piece.y1 = std::max(piece.y1, oy);
            }
            place(0, 0, &piece.ox, &piece.oy);
            if (box) {
              piece.x0 = box->x / final_width, piece.x1 = (box->x + box->w) / final_width;
              piece.y0 = box->y / final_height, piece.y1 = (box->y + box->h) / final_height;
            }
            const char* what;
            int which;
            const Change c = decide(piece, anchors, &last, playing, plan, &what, &which);
            if (dump && (c.moved || (piece.x1 - piece.x0 < 0.3 && piece.y1 - piece.y0 < 0.3)))
              TH_LOG("ui: call %u draw %u.%u row %u look %u: %.4f %.4f to %.4f %.4f, origin %.4f %.4f: %s %d, %.2f m, alpha %.2f", g_stats.calls.load(), b, i, part.row,
                     part.looks[0], piece.x0, piece.y0, piece.x1, piece.y1, piece.ox, piece.oy, what, which, c.q > 0 ? 1 / c.q : 0.0, c.alpha);
            if (cut != SIZE_MAX) {
              Patch& above = plan->patches[cut];
              if (!c.moved) above.still = true;
              else if (std::find(above.qs.begin(), above.qs.end(), c.q) == above.qs.end()) above.qs.push_back(c.q);
            }
            if (kind == kDrawEffect) {  // it doesn't fade: what its shader does with a colour is the page's business
              if (c.moved) plan->patches.push_back({.buffer = b, .index = i, .qs = {c.q}, .effect = {p, p + kEffectSize}}), plan->changes = true;
              continue;
            }
            // An element may share its constants with one that stays: then the commands are cut in two.
            auto put = [&](const Key& key, const Change& change) {
              auto& now = plan->segments.back().changes;
              auto [it, added] = now.emplace(key, change);
              if (added || it->second == change) return;
              Segment next{b, i, vs, ps, now};
              next.changes[key] = change;
              plan->segments.push_back(std::move(next));
              g_stats.segments++;
            };
            Change place_only = c, look_only = c;
            place_only.alpha = 1, look_only.q = 0, look_only.moved = false;
            put({vs, part.row, false}, place_only);
            for (uint32_t look : part.looks) put({ps, look, true}, look_only);
            plan->changes |= c.moved;
          }
          break;
        }
        default: break;
      }
    }
  if (dump) {
    TH_LOG("ui: playing %d, reticle put at %.4f %.4f; depth picture %d x %d of pair %llu, now %llu", playing, g_aim_x.load(), g_aim_y.load(), closeup_grid().rows,
           closeup_grid().cols, (unsigned long long)closeup_grid().pair, (unsigned long long)g_pair.load());
    for (size_t i = 0; i < anchors.size(); i++)
      TH_LOG("ui: place %zu: %.4f %.4f, %.2f m, pair %llu", i, anchors[i].x, anchors[i].y, anchors[i].z, (unsigned long long)anchors[i].pair);
  }
  return true;
}

void (*o_execute)(void*, const Commands*, uint32_t, const Constants*, uint32_t);

// The commands for one eye: the library's constants with our changes, written at the start of each segment.
void run_for(void* self, const Commands* buffers, uint32_t n, const Constants* writes, uint32_t m, const Plan& plan, double eye) {
  std::vector<int> ours = std::exchange(g_changed, {});
  struct Own {
    uint32_t list[1][2];
    std::vector<uint8_t> args;
  };
  std::map<std::pair<uint32_t, uint32_t>, Own> own;  // the commands that are this eye's
  for (const Patch& patch : plan.patches) {
    if (patch.qs.empty()) continue;
    Own o{{{patch.effect.empty() ? kScissor : kDrawEffect, 0}}, patch.effect};
    if (patch.effect.empty()) {
      double lo = 1e9, hi = -1e9;
      for (double q : patch.qs) lo = std::min(lo, g_depths.eyes.shift(eye, q)), hi = std::max(hi, g_depths.eyes.shift(eye, q));
      const Span to = cut_for(patch.cut.x, patch.cut.x + patch.cut.w, patch.width, lo * patch.width, hi * patch.width, patch.still);
      Scissor r = patch.cut;
      r.x = float(to.x0), r.w = float(to.x1 - to.x0);
      o.args.resize(sizeof r), memcpy(o.args.data(), &r, sizeof r);
    } else {
      float rows[4][4];
      memcpy(rows, &o.args[kEffectTransform], sizeof rows);
      const float shift = float(g_depths.eyes.shift(eye, patch.qs[0]));
      for (int k = 0; k < 4; k++) rows[0][k] += shift * rows[3][k];
      memcpy(&o.args[kEffectTransform], rows, sizeof rows);
    }
    own.insert_or_assign({patch.buffer, patch.index}, std::move(o));
  }
  for (size_t s = 0; s < plan.segments.size(); s++) {
    const Segment& seg = plan.segments[s];
    std::map<int, std::vector<uint8_t>> data;
    for (int id : ours) data.emplace(id, g_constants[id]);  // back to the library's, unless changed again
    std::vector<int> now;
    for (const auto& [key, c] : seg.changes) {
      if (!c.moved && c.alpha == 1) continue;
      auto from = g_constants.find(key.id);
      if (from == g_constants.end()) continue;
      auto& d = data.emplace(key.id, from->second).first->second;
      const size_t at_ = size_t(key.row) * 16;
      if (key.look) {
        float look[4];
        if (d.size() < at_ + 32) continue;
        memcpy(look, &d[at_ + 16], 16);
        uint32_t type;
        memcpy(&type, &d[at_], 4);
        for (int k = type == 3 ? 3 : 0; k < 4; k++) look[k] *= float(c.alpha);
        memcpy(&d[at_ + 16], look, 16);
      } else {
        float rows[4][4];
        if (d.size() < at_ + 64) continue;
        memcpy(rows, &d[at_], 64);
        const float shift = float(g_depths.eyes.shift(eye, c.q));
        for (int k = 0; k < 4; k++) rows[0][k] += shift * rows[3][k];
        memcpy(&d[at_], rows, 16);
      }
      if (now.empty() || now.back() != key.id) now.push_back(key.id);
    }
    ours = now;
    std::vector<Constants> list;
    if (!s)
      for (uint32_t i = 0; i < m; i++) list.push_back(writes[i]);
    for (auto& [id, d] : data) {
      Constants* w = nullptr;
      for (Constants& c : list)
        if (c.id == id) w = &c;
      if (!w) w = &list.emplace_back(Constants{id, 0, nullptr, 0, 0});
      w->data = d.data(), w->bytes = int32_t(d.size());
    }
    // From this segment's first command to the next one's.
    const uint32_t end = s + 1 < plan.segments.size() ? plan.segments[s + 1].buffer : n - 1;
    std::vector<Commands> part;
    const uint32_t bind[6] = {0, 1, uint32_t(seg.vs), 0, 1, uint32_t(seg.ps)}, again[2][2] = {{kVsConstants, 0}, {kPsConstants, 12}};
    if (s) part.push_back({again, reinterpret_cast<const uint8_t*>(bind), 2, 0});
    for (uint32_t b = seg.buffer; b <= end && b < n; b++) {
      const Commands all = buffers[b];
      uint32_t first = b == seg.buffer ? seg.first : 0;
      const uint32_t stop_ = s + 1 < plan.segments.size() && b == end ? plan.segments[s + 1].first : all.count;
      auto add = [&](uint32_t to) {
        if (to > first) part.push_back({all.list + first, all.data, to - first, all.unused});
      };
      for (auto it = own.lower_bound({b, first}); it != own.end() && it->first.first == b && it->first.second < stop_; ++it) {
        add(it->first.second);
        part.push_back({it->second.list, it->second.args.data(), 1, 0});
        first = it->first.second + 1;
      }
      add(stop_);
    }
    o_execute(self, part.data(), uint32_t(part.size()), list.data(), uint32_t(list.size()));
  }
  g_changed = std::move(ours);
}

void hk_execute(void* self, const Commands* buffers, uint32_t n, const Constants* writes, uint32_t m) {
  if (!g_installed) return o_execute(self, buffers, n, writes, m);
  for (uint32_t i = 0; i < m; i++)
    if (writes[i].data && writes[i].bytes > 0 && writes[i].bytes <= 1 << 20)
      g_constants[writes[i].id].assign(static_cast<const uint8_t*>(writes[i].data), static_cast<const uint8_t*>(writes[i].data) + writes[i].bytes);
  Plan plan;
  bool both = g_view && g_active && !g_stopped && n && look_through(self, buffers, n, &plan);
  if (both && plan.fresh && plan.waiting) {  // a prompt's icon comes before its words, which are the marker
    plan = {}, g_stats.twice++;
    both = look_through(self, buffers, n, &plan);
  }
  if (both)
    for (int id : plan.targets) {
      void *t = nullptr, *d = nullptr;
      uint8_t view = 0;
      o_find_target(self, id, -1, &t, &d, &view);
      both &= !t || make_twin(t);
    }
  if (!both) {
    plan = {};
    plan.segments.emplace_back();
    if (g_view) g_good.clear();
    if (g_changed.empty()) return o_execute(self, buffers, n, writes, m);
    return run_for(self, buffers, n, writes, m, plan, 0);
  }
  g_stats.calls++;
  uint8_t state[kStateSize];
  memcpy(state, &at<uint8_t>(self, kState), sizeof state);
  run_for(self, buffers, n, writes, m, plan, g_depths.eyes.left);
  memcpy(&at<uint8_t>(self, kState), state, sizeof state);
  void* const left_backdrop = at<void*>(self, kBackdrop);
  if (void* right = half_right_backdrop(); right && left_backdrop && !memcmp(right, left_backdrop, 8)) at<void*>(self, kBackdrop) = right;
  g_second = true;
  run_for(self, buffers, n, writes, m, plan, g_depths.eyes.right);
  g_second = false;
  at<void*>(self, kBackdrop) = left_backdrop;
  for (int id : plan.targets) {
    void *t = nullptr, *d = nullptr;
    uint8_t view = 0;
    o_find_target(self, id, -1, &t, &d, &view);
    if (t && view) g_good[t] = g_paint;
  }
}

void (*o_paint_view)(void*, uint8_t*, int, int, char);
void hk_paint_view(void* ui, uint8_t* view, int w, int h, char hdr) {
  const bool full = view && at<uint32_t>(view, kViewKind) == 0;
  if (full) g_view = view, g_paint++, g_stats.paints++;
  if (!g_active && !g_twins.empty()) drop_twins();  // 2D again
  o_paint_view(ui, view, w, h, hdr);
  if (full && g_dump > 0 && g_active) g_dump--;
  g_view = nullptr;
}

}  // namespace

bool markers_wanted() { return g_markers || g_reticle; }

void markers_register() {
  cfg_listen("stereo.ui_", [](const std::string& id, const std::string& v) {
    if (id == "stereo.ui_markers") g_markers = cfg_bool(id, true);
    else if (id == "stereo.ui_reticle") g_reticle = cfg_bool(id, true);
    else if (id == "stereo.ui_hidden") g_hidden = v == "fade" ? 1 : v == "fade_front" ? 2 : 0;
    else if (id == "stereo.ui_fade") g_strength = cfg_num(id, 60) / 100;
    else if (id == "stereo.ui_nearest") g_nearest = std::clamp(cfg_num(id, 2), 0.2, 20.0);
  });
  cfg_listen("debug.ui_dump", [](const std::string&, const std::string& v) { g_dump = std::clamp(atoi(v.c_str()), 0, 100); });
}

bool markers_install() {
  bool ok = true;
  const Target* const all[] = {&kProject, &kAim, &kPaintView, &kExecute, &kFindTarget, &kFindTexture, &kMapVertices, &kUnmapVertices,
                               &kMapIndices, &kUnmapIndices, &kFindVertices, &kFindIndices};
  for (const Target* t : all) ok &= target_ok(*t);
  const Image library = module_image(kUiLibrary);
  const bool known = library && library.size > kPacket + 64 && sig_match(reinterpret_cast<const void*>(library.at(kPacket)), kPacketSig) &&
                     sig_match(reinterpret_cast<const void*>(library.at(kChangedAll)), kChangedAllSig);
  if (!known) TH_LOG("stereo: the UI library isn't the one we know: the HUD stays on the screen");
  if (!ok || !known || !half_ui_install()) return false;
  g_changed_all = reinterpret_cast<void (*)(void*)>(library.at(kChangedAll));
  ok = hook_fn(reinterpret_cast<void*>(library.at(kPacket)), (void*)hk_packet, (void**)&o_packet, "UI packet") &&
       target_hook(kProject, (void*)hk_project, (void**)&o_project) && target_hook(kAim, (void*)hk_aim, (void**)&o_aim) &&
       target_hook(kPaintView, (void*)hk_paint_view, (void**)&o_paint_view) && target_hook(kExecute, (void*)hk_execute, (void**)&o_execute) &&
       target_hook(kFindTarget, (void*)hk_find_target, (void**)&o_find_target) &&
       target_hook(kFindTexture, (void*)hk_find_texture, (void**)&o_find_texture) &&
       target_hook(kMapVertices, (void*)hk_map_v, (void**)&o_map_v) && target_hook(kUnmapVertices, (void*)hk_unmap_v, (void**)&o_unmap_v) &&
       target_hook(kMapIndices, (void*)hk_map_i, (void**)&o_map_i) && target_hook(kUnmapIndices, (void*)hk_unmap_i, (void**)&o_unmap_i);
  return g_installed = ok;
}

void markers_pair_begin(const stereo_common::Options& o, const uint8_t* view, bool cut, bool eyes) {
  const uint64_t pair = ++g_pair;
  g_active = g_installed && !g_stopped && eyes && markers_wanted();
  if (!g_active) return;
  // And a second longer, so that nothing of ours stays in the page's picture.
  const bool after_a_break = GetTickCount64() >= g_all_until.exchange(GetTickCount64() + 1000);
  {
    std::lock_guard lk(g_anchor_mu);
    if (after_a_break) g_anchors.clear();
    std::erase_if(g_anchors, [&](const Anchor& a) { return a.pair + 4 < pair; });
  }
  std::erase_if(g_twins, [](auto& t) {
    if (t.second.used + 600 >= g_paint) return false;
    give(t.second.ours);
    return true;
  });
  // The camera: a jump of it is a cut too.
  double m00, m[12];
  memcpy(&m00, view + kView.view_to_clip, sizeof m00), memcpy(m, view + kView.view_to_world, sizeof m);
  static double old[12], old_m00 = 0, before = 0;
  const double now = seconds();
  const double moved = std::hypot(m[9] - old[9], m[10] - old[10], m[11] - old[11]);
  const double along = m[6] * old[6] + m[7] * old[7] + m[8] * old[8];
  cut |= moved > 2 || along < std::cos(8 * 3.14159265 / 180) || std::abs(m00 - old_m00) > 0.1 * m00 || now - before > kForgetS;
  g_depths.rules = {Hidden(g_hidden.load()), g_strength, g_nearest};
  g_depths.eyes = {m00 > 0.05 && m00 < 50 ? m00 : 0, o.convergence_m, stereo_common::eye_offset_m(o, -1), stereo_common::eye_offset_m(o, 1)};
  g_depths.begin(pair, now, now - before, cut), g_marked.begin(now);
  memcpy(old, m, sizeof old), old_m00 = m00, before = now;
}
void markers_pair_end() { g_active = false; }
bool markers_reading() { return g_installed && !g_stopped && markers_wanted(); }
bool markers_two_pictures() { return g_active; }

Texture* markers_picture(Texture* own) {
  if (!g_active || pair_eye() != 2 || !own || !g_good.count(own->d3d)) return own;
  auto it = g_twins.find(own->d3d);
  return it != g_twins.end() && it->second.resource == at<void*>(own->d3d, kD3dTexture.resource) ? it->second.ours : own;
}

std::string markers_json() {
  char b[800];
  const Stats& s = g_stats;
  const char* why = g_stopped;
  snprintf(b, sizeof b,
           "{\"installed\":%s,\"markers\":%s,\"reticle\":%s,\"stopped\":\"%s\",\"projected\":%llu,\"paints\":%u,\"calls\":%u,\"on_a_place\":%u,\"near_one\":%u,"
           "\"still\":%u,\"hidden\":%u,\"reticles\":%u,\"reticle_m\":%.2f,\"cut_in_two\":%u,\"paths\":%u,\"other_draws\":%u,\"by_chance\":%u,\"bars\":%u,\"targets\":%zu,\"pictures\":%zu}",
           g_installed ? "true" : "false", g_markers ? "true" : "false", g_reticle ? "true" : "false", why ? why : "", (unsigned long long)g_projected.load(),
           s.paints.load(), s.calls.load(), s.exact.load(), s.near_.load(), s.still.load(), s.hidden.load(), s.reticle.load(), g_aim_m.load(), s.segments.load(),
           s.paths.load(), s.other.load(), s.chance.load(), s.bars.load(), g_depths.count(), g_twins.size());
  return b;
}
void markers_trace(std::vector<std::string>& kv) {
  if (g_installed) kv.push_back("pair.markers=" + markers_json());
}

}  // namespace aberrant
