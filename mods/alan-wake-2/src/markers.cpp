#include "markers.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <unordered_map>
#include <utility>
#include <vector>

#include "closeup.h"
#include "core/hook.h"
#include "core/log.h"
#include "core/module.h"
#include "engine.h"
#include "markers_logic.h"
#include "panels.h"
#include "picture_engine.h"
#include "places.h"

namespace overlap {
namespace {

using namespace markers;
using namespace th::stereo_common;

template <typename T>
T& at(void* p, size_t off) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + off); }

// The UI library, which decides what of the page is painted anew. What we move lies outside of what the page takes for changed, so while
// something is moved it has to paint all of it. (view, out, list) collects the changes before a paint, (view) adds the whole view to them,
// which the library does itself for a view that always changes; (view, packet** out) makes the paint, where a byte says "everything".
constexpr const wchar_t* kUiLibrary = L"cohtml.WindowsDesktop.dll";
constexpr struct { uintptr_t rva; const char* sig; } kCollect{0x4945d0, "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 57 41 56 41 57 48 83 ec 40 4c 8b f1 49 8b e8"},
    kAddAll{0x49cce0, "48 83 ec 48 8b 81 70 01 00 00 48 8d 54 24 20 0f 57 c0 0f 57 d2 0f 57 c9 f3 0f 11 54 24 28"},
    kPacket{0x494bc0, "48 89 5c 24 10 48 89 74 24 18 48 89 7c 24 20 41 56 48 83 ec 60 48 8b f2 48 8b f9 e8"};
constexpr size_t kViewW = 0x170, kPacketAll = 0x8c;
constexpr uint64_t kMostBytes = 64 << 20;

std::atomic<bool> g_markers{true}, g_circle{true};
std::atomic<int> g_dump{0};               // paints to describe in the log
std::atomic<bool> g_ready{false};
std::atomic<uint64_t> g_all_until{0};     // GetTickCount64: the page paints everything until then
std::atomic<uint32_t> g_calls{0}, g_marked{0}, g_circled{0}, g_texts{0}, g_unread{0}, g_shifted{0};
std::atomic<double> g_circle_m{0}, g_text_m{0};
std::atomic<uint64_t> g_buffer_bytes{0};

// The renderer's thread only.
bool g_pair = false;
uint64_t g_pairs = 0, g_moved_at = 0;
Depths g_depths;
Page g_page;
Cursor g_cursor;
Popup g_popup;
double g_hit_m = 0;
int g_w = 0, g_h = 0;  // the view that is painted; 0: none
int g_tell[2] = {3, 3};  // calls with a circle, with a text, that are described without being asked

bool on(const std::string& v) { return !(v == "0" || v == "false" || v == "off" || v == "no"); }

// ---- vertices and indices: the library writes them into memory of ours, which we can read

struct Buffer {
  std::unique_ptr<uint8_t[]> ours;
  uint64_t bytes = 0, element = 0;
  void* real = nullptr;  // mapped now
};
std::unordered_map<int, Buffer> g_vertices, g_indices;
void* const* (*g_find_vertices)(void*, const int*);
void* const* (*g_find_indices)(void*, const int*);
int** (*g_find_slot)(void*, void**, const int*);

void* map_ours(void* real, void* self, int id, bool vertices) {
  if (!real) return real;
  void* const* const entry = vertices ? g_find_vertices(static_cast<uint8_t*>(self) + kBackendVertices, &id) : g_find_indices(static_cast<uint8_t*>(self) + kBackendIndices, &id);
  auto& all = vertices ? g_vertices : g_indices;
  const uint64_t bytes = entry && entry[0] ? field<uint64_t>(entry[0], kBufferBytes) : 0;
  if (!bytes || bytes > kMostBytes) return all.erase(id), real;
  Buffer& b = all[id];
  if (b.bytes != bytes) g_buffer_bytes += bytes - b.bytes, b.ours = std::make_unique<uint8_t[]>(bytes), b.bytes = bytes;
  b.element = vertices ? uint64_t(uintptr_t(entry[1])) : field<uint64_t>(entry[0], kBufferElement);
  b.real = real;
  return b.ours.get();
}
void unmap_ours(int id, std::unordered_map<int, Buffer>& all) {
  if (auto it = all.find(id); it != all.end())
    if (void* real = std::exchange(it->second.real, nullptr)) memcpy(real, it->second.ours.get(), it->second.bytes);
}
void *(*o_map_v)(void*, int), *(*o_map_i)(void*, int);
void (*o_unmap_v)(void*, int), (*o_unmap_i)(void*, int);
void* hk_map_v(void* self, int id) { return map_ours(o_map_v(self, id), self, id, true); }
void* hk_map_i(void* self, int id) { return map_ours(o_map_i(self, id), self, id, false); }
void hk_unmap_v(void* self, int id) { unmap_ours(id, g_vertices), o_unmap_v(self, id); }
void hk_unmap_i(void* self, int id) { unmap_ours(id, g_indices), o_unmap_i(self, id); }

// ---- the library paints everything while something is moved

void (*g_add_all)(void*);
bool all_of(void* view) {
  if (GetTickCount64() >= g_all_until) return false;
  const uint8_t* const page = global<const uint8_t*>(rva::kPage);
  return page && field<int>(view, kViewW) == field<int>(page, kPageW) && field<int>(view, kViewW + 4) == field<int>(page, kPageW + 4);
}
uint64_t (*o_collect)(void*, void*, void*);
uint64_t hk_collect(void* view, void* out, void* list) {
  if (all_of(view)) g_add_all(view);
  return o_collect(view, out, list);
}
uint8_t** (*o_packet)(void*, uint8_t**);
uint8_t** hk_packet(void* view, uint8_t** out) {
  uint8_t** const r = o_packet(view, out);
  if (r && *r && all_of(view)) (*r)[kPacketAll] = 1;
  return r;
}

// ---- what a call's commands draw, and which of it moves

struct Scissor {
  uint32_t on;  // its first byte
  float x, y, w, h;
};
struct Run {  // triangles that move alike
  uint32_t start, count;
  bool moved;
  double q;
};
struct Edit {  // a command each eye gets another version of
  uint32_t buffer = 0, index = 0, kind = 0;
  std::vector<Run> runs{};  // a draw
  uint32_t base = 0;
  int constants = -1;     // the transform's, and where it is
  uint32_t offset = 0;
  float rows[4][4]{};
  double q = 0;           // an effect
  Scissor cut{};          // a rectangle that cuts
  double width = 0;
  bool still = false;     // something under it stays
  std::vector<double> qs{};
};
struct Plan {
  std::vector<Edit> edits;                             // in the order of the commands
  std::vector<std::pair<uint32_t, uint32_t>> behind;   // commands that read the picture behind the page for the text's blur
  std::map<int, uint32_t> bytes;                       // of the transforms' constants: how much of each is used
} g_plan;

// How the picture behind the page gets into the text's box: which of a paint's readings of it, counted. Known when the box itself is
// drawn, after them, so it is the paint before that tells.
int g_reads = 0;                       // in this paint
std::map<int, std::set<int>> g_from;   // by texture: the readings that are in it
std::map<const void*, std::set<int>> g_text_reads_of;  // by view
const void* g_view = nullptr;
std::set<int> g_text_reads, g_text_reads_now;
double g_text_q = 0;
Texture* g_shifted_behind[2] = {};
void* g_shifted_from[2] = {};          // in this paint: made from

int slot_of(void* self, int id) {
  void* out[2] = {};
  int** const r = g_find_slot(static_cast<uint8_t*>(self) + kBackendSlots, out, &id);
  const int* const key = r ? r[0] : nullptr;
  const auto* const first = field<const int*>(self, kBackendSlots + 8);  // sorted ids, and how many
  if (!key || key >= first + field<uint32_t>(self, kBackendSlots + 0x10) || *key != id) return -1;
  return *r[1];
}

struct Place {
  double x, y;
};
Place place(const float (*m)[4], const float* v) {
  auto row = [&](int r) { return double(m[r][0]) * v[0] + double(m[r][1]) * v[1] + double(m[r][2]) * v[2] + double(m[r][3]) * v[3]; };
  const double w = row(3);
  return w > 1e-9 || w < -1e-9 ? Place{row(0) / w, row(1) / w} : Place{-9, -9};
}

double depth_of(What what, int which, const Piece& p) {
  const Grid& grid = closeup_grid();
  switch (what) {
    case What::marker: g_marked++; return g_depths.marker(newest(g_page.anchors, size_t(which)), grid);
    case What::circle: {
      g_circled++;
      const double q = g_depths.circle(g_cursor.x, g_cursor.y, grid, g_hit_m);
      return g_circle_m = q > 0 ? 1 / q : 0, q;
    }
    case What::text: {
      g_texts++;
      const Piece& box = g_page.text_box();
      g_text_q = g_depths.text(g_popup.place, box.x0, box.y0, box.x1, box.y1, grid);
      return g_text_m = 1 / g_text_q, g_text_q;
    }
    case What::flat: break;
  }
  (void)p;
  return 0;
}

const char* const kNames[] = {"flat", "MARKER", "CIRCLE", "TEXT"};

}  // namespace

void markers_config(const std::string& id, const std::string& v) {
  if (id == "stereo.ui_markers") g_markers = on(v);
  else if (id == "stereo.ui_circle") g_circle = on(v);
  else if (id == "stereo.ui_dump") g_dump = std::clamp(atoi(v.c_str()), 0, 20);
}

void markers_prepare() {
  static const bool once = [] {
    auto take = [](uintptr_t r, auto hook, auto& original) { return install(r, reinterpret_cast<void*>(hook), reinterpret_cast<void**>(&original)); };
    const th::Image library = th::module_image(kUiLibrary);
    bool ok = bool(library);
    for (auto& f : {kCollect, kAddAll, kPacket}) ok = ok && library.size > f.rva + 64 && th::sig_match(reinterpret_cast<const void*>(library.at(f.rva)), f.sig);
    if (!ok) TH_LOG("stereo: the UI library isn't the one we know");
    g_find_vertices = reinterpret_cast<decltype(g_find_vertices)>(function(rva::kUiFindVertices));
    g_find_indices = reinterpret_cast<decltype(g_find_indices)>(function(rva::kUiFindIndices));
    g_find_slot = reinterpret_cast<decltype(g_find_slot)>(function(rva::kUiFindSlot));
    ok = ok && g_find_vertices && g_find_indices && g_find_slot;
    if (ok) {
      g_add_all = reinterpret_cast<void (*)(void*)>(library.at(kAddAll.rva));
      ok = take(rva::kUiUnmapVertices, hk_unmap_v, o_unmap_v) && take(rva::kUiUnmapIndices, hk_unmap_i, o_unmap_i) && take(rva::kUiMapVertices, hk_map_v, o_map_v) &&
           take(rva::kUiMapIndices, hk_map_i, o_map_i) &&
           th::hook_fn(reinterpret_cast<void*>(library.at(kCollect.rva)), reinterpret_cast<void*>(hk_collect), reinterpret_cast<void**>(&o_collect), "UI changes") &&
           th::hook_fn(reinterpret_cast<void*>(library.at(kPacket.rva)), reinterpret_cast<void*>(hk_packet), reinterpret_cast<void**>(&o_packet), "UI paint packet");
    }
    TH_LOG("overlap: markers at the depth of what they mark: %s", ok ? "ready" : "not possible with this game");
    return g_ready = ok;
  }();
  (void)once;
}

void markers_no_pair() { g_pair = false; }

void markers_pair(const Options& o, const void* view, bool cut) {
  g_pair = g_ready && (g_markers || g_circle);
  if (!g_pair) return closeup_every_pair(false);
  g_pairs++;
  places_record(g_pairs);
  double m00, m[12];
  memcpy(&m00, static_cast<const uint8_t*>(view) + kView.view_to_clip, sizeof m00);
  memcpy(m, static_cast<const uint8_t*>(view) + kView.view_to_world, sizeof m);
  g_depths.eyes = {m00, o.convergence_m, eye_offset_m(o, -1), eye_offset_m(o, 1)};
  g_depths.nearest = closeup_play() ? 2 : 0.05;
  static double before = 0;
  LARGE_INTEGER f, t;
  QueryPerformanceFrequency(&f), QueryPerformanceCounter(&t);
  const double now = double(t.QuadPart) / double(f.QuadPart);
  g_depths.begin(g_pairs, now, now - std::exchange(before, now), cut);

  g_cursor = places_cursor(), g_popup = places_popup();
  g_page.anchors = g_markers ? places_anchors() : std::vector<Anchor>{};
  g_page.has_circle = g_circle && g_cursor.on;
  if (!g_page.has_circle) g_page.circle.clear();
  else g_page.circle.insert(g_page.circle.begin(), {g_cursor.x, g_cursor.y}), g_page.circle.resize(std::min<size_t>(g_page.circle.size(), 5));
  g_page.has_text = g_markers && g_popup.on, g_page.text_x = g_popup.x, g_page.text_y = g_popup.y;
  double hit = 0;
  for (int k = 0; k < 3; k++) hit += (g_cursor.hit[k] - m[9 + k]) * m[6 + k];
  g_hit_m = g_cursor.has_hit && hit > 0.05 ? hit : 0;
  if (!g_page.has_text) g_text_reads_of.clear(), g_text_q = 0;
  const bool lately = g_moved_at && GetTickCount64() - g_moved_at < 1000;
  closeup_every_pair(lately || g_page.has_circle);
  if (lately) g_all_until = GetTickCount64() + 200;
}

void markers_paint_begin(const void* view, int w, int h) {
  g_view = view, g_w = w, g_h = h;
  const auto known = g_text_reads_of.find(view);
  g_text_reads = known == g_text_reads_of.end() ? std::set<int>{} : known->second;
  g_page.begin();
  g_reads = 0, g_from.clear(), g_text_reads_now.clear();
  g_shifted_from[0] = g_shifted_from[1] = nullptr;
}
void markers_paint_end() {
  g_w = g_h = 0;
  if (g_text_reads_now.empty()) g_text_reads_of.erase(g_view);
  else g_text_reads_of[g_view] = g_text_reads_now;
  if (g_text_reads_of.empty())
    for (Texture*& t : g_shifted_behind) pool_release(std::exchange(t, nullptr));
  if (g_dump > 0) g_dump--;
}

bool markers_look(void* self, const Commands* buffers, uint32_t n, const Constants* constants, uint32_t m) {
  g_plan = {};
  if (!g_pair || !g_w) return false;
  const bool lately = GetTickCount64() - g_moved_at < 1000 && g_moved_at;
  if (g_page.anchors.empty() && !g_page.has_circle && !g_page.has_text) return lately;
  g_calls++;
  // Each kind's first times are described in the log without being asked, for whoever looks for a fault.
  const bool dump = g_dump > 0 || (g_page.has_circle && g_tell[0] > 0) || (g_page.has_text && g_tell[1] > 0);
  int lines = 0;
  auto say = [&](const char* format, auto... args) {
    char b[300];
    if (!dump || lines++ > 160) return;
    snprintf(b, sizeof b, format, args...), TH_LOG("ui: %s", b);
  };
  const int behind = field<int>(self, kBackendBackdropId);
  int vb = -1, ib = -1, transform = -1, target = -1;
  uint32_t offset = 0;
  bool final_ = false, view = false, moved = false;  // drawn into what the page is made of; a view's own
  double width = 0, height = 0;
  size_t cut = SIZE_MAX;  // of g_plan.edits
  int sources[8];
  std::fill(std::begin(sources), std::end(sources), -1);
  auto data_of = [&](int id) -> const uint8_t* {
    for (uint32_t i = 0; i < m; i++)
      if (constants[i].id == id) return constants[i].data;
    return nullptr;
  };
  auto set_target = [&](int id) {
    target = id, final_ = view = false, cut = SIZE_MAX;
    void* const t = panels_target(self, id, &view);
    if (!t) return;
    width = field<int>(t, 0), height = field<int>(t, 4);
    final_ = view || (width == g_w && height == g_h);  // or a layer as large, which is put onto it as it is
  };
  // What is in the textures the next draw reads.
  auto reads_of = [&](std::set<int>* into, int id) {
    if (auto it = g_from.find(id); it != g_from.end()) into->insert(it->second.begin(), it->second.end());
  };

  for (uint32_t b = 0; b < n; b++)
    for (uint32_t i = 0; i < buffers[b].count; i++) {
      const uint32_t kind = buffers[b].list[i][0];
      const uint8_t* const p = buffers[b].data + buffers[b].list[i][1];
      auto arg = [&](size_t k) { return field<uint32_t>(p, 4 * k); };
      switch (kind) {
        case kSetConstants:
          if (const int id = int(arg(0)); slot_of(self, id) == 0 && data_of(id)) {
            transform = id, offset = arg(1);
            uint32_t& bytes = g_plan.bytes[id];
            bytes = std::max(bytes, offset + 64);
          }
          break;
        case kVertexBuffer: vb = int(arg(0)); break;
        case kIndexBuffer: ib = int(arg(0)); break;
        case kSetTarget: case kBeginPass: set_target(int(arg(0))); break;
        case kTextures:
          for (uint32_t t = 0; t < arg(1); t++) {
            const uint32_t slot = arg(0) + t;
            const int id = int(arg(2 + t));
            if (id == behind) {
              // A reading of its own, named by a texture id no texture has.
              const int read = g_reads++;
              g_from[-1000 - read] = {read};
              if (g_text_reads.count(read)) g_plan.behind.push_back({b, i});
              if (slot < std::size(sources)) sources[slot] = -1000 - read;
            } else if (slot < std::size(sources)) {
              sources[slot] = id;
            }
          }
          break;
        case kScissor:
          cut = SIZE_MAX;
          if (final_ && p[0]) {
            Edit e{.buffer = b, .index = i, .kind = kScissor};
            memcpy(&e.cut, p, sizeof e.cut), e.width = width;
            cut = g_plan.edits.size(), g_plan.edits.push_back(std::move(e));
          }
          break;
        case kDraw: case kDrawEffect: {
          std::set<int> reads;
          if (kind == kDraw) {
            for (int id : sources) reads_of(&reads, id);
          } else if (const int id = field<int>(p, kEffectTexture); id == behind) {
            const int read = g_reads++;
            reads.insert(read);
            if (g_text_reads.count(read)) g_plan.behind.push_back({b, i});
          } else {
            reads_of(&reads, id);
          }
          if (!final_ || (!view && (!reads.empty() || g_from.count(target)))) {  // on its way to the page
            g_from[target].insert(reads.begin(), reads.end());
            if (g_from[target].empty()) g_from.erase(target);
            break;
          }
          const auto v = g_vertices.find(vb), x = g_indices.find(ib);
          const uint32_t count = arg(0), start = arg(1), base = arg(2);
          Edit e{.buffer = b, .index = i, .kind = kind};
          const uint8_t* const own = transform != -1 ? data_of(transform) : nullptr;
          const uint8_t* const rows = kind == kDrawEffect ? p + kEffectTransform : own ? own + offset : nullptr;
          const uint64_t element = x == g_indices.end() ? 0 : x->second.element, stride = v == g_vertices.end() ? 0 : v->second.element;
          if (!rows || !count || count > 1 << 20 || (element != 2 && element != 4) || (stride != 0x10 && stride != 0x30) || (uint64_t(start) + count) * element > x->second.bytes) {
            g_unread++;
            say("%u.%u: %u indices, not looked at (transform %d, index %u, vertex %u bytes)", b, i, count, transform, unsigned(element), unsigned(stride));
            if (cut != SIZE_MAX) g_plan.edits[cut].still = true;
            break;
          }
          memcpy(e.rows, rows, sizeof e.rows);
          const Triangles t = split(count, [&](uint32_t k, uint32_t* vertex, double* xy) {
            uint32_t index = 0;
            memcpy(&index, x->second.ours.get() + (start + k) * element, element);
            *vertex = index;
            const uint64_t from = (uint64_t(base) + index) * stride;
            if (from + 16 > v->second.bytes) return void(xy[0] = xy[1] = -9);
            float pos[4];
            memcpy(pos, v->second.ours.get() + from, sizeof pos);
            const Place at = place(e.rows, pos);
            xy[0] = at.x, xy[1] = at.y;
          });
          const float zero[4] = {0, 0, 0, 1};
          const Place origin = place(e.rows, zero);
          const bool translated = std::hypot(origin.x, origin.y) > 1e-4;
          std::vector<std::pair<bool, double>> of(t.pieces.size());  // moved, depth
          std::vector<uint32_t> order;  // as they are drawn
          for (uint32_t k = 0; k < t.of.size(); k++)
            if (!k || (t.of[k] != t.of[k - 1] && std::find(order.begin(), order.end(), t.of[k]) == order.end())) order.push_back(t.of[k]);
          for (uint32_t k : order) {
            Piece piece = t.pieces[k];
            if (translated) piece.ox = origin.x, piece.oy = origin.y;
            int which;
            const What what = g_page.decide(piece, &which);
            if (dump && (what != What::flat || (piece.w() > 0.007 && piece.w() < 0.4)))
              say("%u.%u: %.4f %.4f to %.4f %.4f, origin %.4f %.4f: %s", b, i, piece.x0, piece.y0, piece.x1, piece.y1, piece.ox, piece.oy, kNames[int(what)]);
            if (what != What::flat) {
              of[k] = {true, depth_of(what, which, piece)};
              if (what == What::text) g_text_reads_now.insert(reads.begin(), reads.end());
            }
            if (cut != SIZE_MAX) {
              Edit& above = g_plan.edits[cut];
              if (!of[k].first) above.still = true;
              else if (std::find(above.qs.begin(), above.qs.end(), of[k].second) == above.qs.end()) above.qs.push_back(of[k].second);
            }
          }
          if (std::none_of(of.begin(), of.end(), [](auto& c) { return c.first; })) break;
          moved = true;
          if (kind == kDrawEffect) {  // one transform for all of it
            for (uint32_t k : order)
              if (of[k].first) e.q = of[k].second;
          } else {
            for (uint32_t k = 0; k < t.of.size(); k++) {
              const auto& [moves, q] = of[t.of[k]];
              if (e.runs.empty() || e.runs.back().moved != moves || (moves && e.runs.back().q != q)) e.runs.push_back({start + 3 * k, 0, moves, q});
              e.runs.back().count += 3;
            }
            e.base = base, e.constants = transform, e.offset = offset;
          }
          g_plan.edits.push_back(std::move(e));
          break;
        }
        default: break;
      }
    }
  std::erase_if(g_plan.edits, [](const Edit& e) { return e.kind == kScissor && e.qs.empty(); });
  if (dump && lines) {
    TH_LOG("ui: page %d x %d; circle %d at %.4f %.4f, thing under it at %.2f m; text %d at %.4f %.4f, its place %.4f %.4f, %.2f m; screen at %.2f m; depth picture %d x %d; buffers %.1f MB",
           g_w, g_h, g_page.has_circle, g_cursor.x, g_cursor.y, g_hit_m, g_page.has_text, g_popup.x, g_popup.y, g_popup.place.x, g_popup.place.y, g_popup.place.z,
           g_depths.eyes.screen, closeup_grid().rows, closeup_grid().cols, double(g_buffer_bytes) / 1e6);
    int k = 0;
    for (const Anchor& a : g_page.anchors)
      if (a.pair + 1 >= g_pairs && k++ < 40) TH_LOG("ui: place %.4f %.4f, %.2f m", a.x, a.y, a.z);
    if (g_page.has_circle && lines > 5) g_tell[0]--;
    if (g_page.has_text && lines > 5) g_tell[1]--;
  }
  if (moved) g_moved_at = GetTickCount64(), g_all_until = g_moved_at + 200;
  return moved || lately;
}

void markers_run(Execute run, void* self, const Commands* buffers, uint32_t n, const Constants* constants, uint32_t m, bool right, void** behind) {
  if (g_plan.edits.empty() && g_plan.behind.empty()) return run(self, buffers, n, constants, m);
  const Eyes& eyes = g_depths.eyes;
  const double eye = right ? eyes.right : eyes.left;

  // The transforms' constants, with ours behind them.
  std::map<int, std::vector<uint8_t>> data;
  std::vector<Constants> with(constants, constants + m);
  for (const auto& [id, bytes] : g_plan.bytes)
    for (const Constants& c : with)
      if (c.id == id) data[id].assign(c.data, c.data + bytes);
  std::deque<std::vector<uint32_t>> words;  // the commands of ours and their arguments
  std::vector<Commands> part;
  auto add = [&](uint32_t kind, const void* args, size_t bytes) {
    std::vector<uint32_t>& w = words.emplace_back(2 + (bytes + 3) / 4);
    w[0] = kind, w[1] = 0, memcpy(&w[2], args, bytes);
    part.push_back({reinterpret_cast<const uint32_t(*)[2]>(w.data()), reinterpret_cast<const uint8_t*>(&w[2]), 1, 0});
  };
  auto shifted_rows = [&](const float (*from)[4], double q, float (*to)[4]) {
    memcpy(to, from, 64);
    const float shift = float(eyes.shift(eye, q));
    for (int k = 0; k < 4; k++) to[0][k] += shift * to[3][k];
  };
  // The text's blur shows what is behind the place where this eye sees it.
  void* shifted = nullptr;
  if (!g_plan.behind.empty() && *behind && g_text_q > 0) {
    Texture*& mine = g_shifted_behind[right];
    if (g_shifted_from[right] != *behind) {
      const int w = field<int>(*behind, 0), h = field<int>(*behind, 4);
      if (mine && (field<int>(mine, kPooledW) != w || field<int>(mine, kPooledH) != h)) pool_release(std::exchange(mine, nullptr));
      if (!mine) mine = picture_take(w, h, field<uint8_t>(*behind, kD3dFormat), right ? "Overlap::behind the text, right" : "Overlap::behind the text, left");
      if (mine) picture_shift(mine, *behind, float(-eyes.shift(eye, g_text_q) * w)), g_shifted_from[right] = *behind, g_shifted++;
    }
    if (mine) shifted = field<void*>(mine, 0);
  }

  auto edit = g_plan.edits.begin();
  auto read = g_plan.behind.begin();
  auto flush = [&] {
    if (part.empty()) return;
    for (Constants& c : with)
      if (auto d = data.find(c.id); d != data.end()) c.data = d->second.data();
    run(self, part.data(), uint32_t(part.size()), with.data(), uint32_t(with.size()));
    part.clear();
  };
  for (uint32_t b = 0; b < n; b++) {
    uint32_t first = 0;
    auto up_to = [&](uint32_t i) {
      if (i > first) part.push_back({buffers[b].list + first, buffers[b].data, i - first, buffers[b].unused});
      first = i;
    };
    for (uint32_t i = 0; i < buffers[b].count; i++) {
      const bool other = edit != g_plan.edits.end() && edit->buffer == b && edit->index == i;
      const bool reads = shifted && read != g_plan.behind.end() && read->first == b && read->second == i;
      if (!other && !reads) continue;
      up_to(i);
      if (reads) flush();
      if (!other) {
        up_to(i + 1);
      } else {
        const Edit& e = *edit++;
        first = i + 1;
        if (e.kind == kScissor) {
          double lo = 1e9, hi = -1e9;
          for (double q : e.qs) lo = std::min(lo, eyes.shift(eye, q)), hi = std::max(hi, eyes.shift(eye, q));
          const Span to = cut_for(e.cut.x, e.cut.x + e.cut.w, e.width, lo * e.width, hi * e.width, e.still);
          Scissor r = e.cut;
          r.x = float(to.x0), r.w = float(to.x1 - to.x0);
          add(kScissor, &r, sizeof r);
        } else if (e.kind == kDrawEffect) {
          std::vector<uint8_t> args(buffers[b].data + buffers[b].list[i][1], buffers[b].data + buffers[b].list[i][1] + kEffectSize);
          float rows[4][4];
          shifted_rows(e.rows, e.q, rows), memcpy(&args[kEffectTransform], rows, sizeof rows);
          add(kDrawEffect, args.data(), args.size());
        } else {
          std::vector<uint8_t>& d = data[e.constants];
          const uint32_t back[2] = {uint32_t(e.constants), e.offset};
          bool ours = false;
          for (const Run& r : e.runs) {
            if (r.moved) {
              float rows[4][4];
              shifted_rows(e.rows, r.q, rows);
              const uint32_t set[2] = {uint32_t(e.constants), uint32_t((d.size() + 63) & ~size_t(63))};
              d.resize(set[1] + 64), memcpy(&d[set[1]], rows, 64);
              add(kSetConstants, set, sizeof set), ours = true;
            } else if (std::exchange(ours, false)) {
              add(kSetConstants, back, sizeof back);
            }
            const uint32_t draw[3] = {r.count, r.start, e.base};
            add(kDraw, draw, sizeof draw);
          }
          if (ours) add(kSetConstants, back, sizeof back);
        }
      }
      if (reads) {
        void* const own = std::exchange(*behind, shifted);
        flush();
        *behind = own, read++;
      }
    }
    up_to(buffers[b].count);
  }
  flush();
}

std::string markers_status() {
  char b[300];
  snprintf(b, sizeof b, "%s, paints looked at %u, parts of markers %u, of the circle %u (%.2f m), of the text %u (%.2f m, blur moved %u times), draws not read %u, buffers %.1f MB",
           g_ready ? "ready" : "not possible", g_calls.load(), g_marked.load(), g_circled.load(), g_circle_m.load(), g_texts.load(), g_text_m.load(), g_shifted.load(), g_unread.load(),
           double(g_buffer_bytes) / 1e6);
  return b;
}

}  // namespace overlap
