// The whole of the mod's own code (src/overlap.cpp with its pair, picture, settings and options), in a stand-in for the
// game: with the settings file of a real run (r18, 2026-12-29, launched with 7db69d1, which refused 3D in every update)
// 3D must come on and both eyes be drawn. Then each setting that rules 3D out. The stand-in game follows the code named at each step, with
// literal offsets, not the constants of src/engine.h: r18's fault was in such a constant. Under Wine: test/run
#include <windows.h>

#include <d3d12.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <algorithm>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "closeup.h"
#include "core/config.h"
#include "core/hook.h"
#include "core/hyprland.h"
#include "core/lab.h"
#include "core/log.h"
#include "core/module.h"
#include "core/present.h"
#include "core/product.h"
#include "core/quiver.h"
#include "engine.h"
#include "framegen.h"
#include "half.h"
#include "markers.h"
#include "panels.h"
#include "picture_engine.h"
#include "places.h"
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

struct Settings { int hdr = 0, aa = 0, pt = 0, rt = 0, dlss_fg = 0, fsr_fg = 0; bool rr = false; int denoiser = 0; int w = 1920; };

// renderer.ini to the struct: 0x12c38e0
static std::vector<uint8_t> block(const Settings& s) {
  std::vector<uint8_t> b(0xbc);
  at<int>(b.data(), 0x44) = 1;  // vertical sync, on in r18
  at<int>(b.data(), 0x48) = s.rt, at<int>(b.data(), 0x58) = s.denoiser, at<int>(b.data(), 0x60) = s.pt, at<int>(b.data(), 0x68) = s.aa, at<int>(b.data(), 0x74) = s.hdr;
  at<bool>(b.data(), 0x7c) = s.rr, at<int>(b.data(), 0x80) = s.dlss_fg, at<int>(b.data(), 0x84) = s.fsr_fg;
  at<float>(b.data(), 0x88) = 2.5f;  // HDR paper white
  at<int>(b.data(), 0xa0) = s.w, at<int>(b.data(), 0xa4) = 1080, at<int>(b.data(), 0xa8) = s.w * 2 / 3, at<int>(b.data(), 0xac) = 720;
  return b;
}
static int resized;  // the swapchain
static void g_sizes(void* r, int, int, int w, int h, int bw, int bh, int) {  // 0x226b790
  if (var<int>(0x3ae46b8) != w || var<int>(0x3ae4680) != bw || var<int>(0x3ae46a0) != at<int>(r, 0x678)) var<uint8_t>(0x3b6f7e7) = 1;
  resized += var<int>(0x3ae4680) != bw;
  var<int>(0x3ae46b8) = w, var<int>(0x3ae46bc) = h, var<int>(0x3ae4680) = bw, var<int>(0x3ae4684) = bh, var<int>(0x3ae46a0) = at<int>(r, 0x678), var<int>(0x3ae46a4) = at<int>(r, 0x67c);
}
static void (*sizes)(void*, int, int, int, int, int, int, int) = g_sizes;
static void g_window(void*, uint8_t* e, uint64_t n) { for (; n--; e += 0x20) g_sizes(ri, 0, 0, at<int>(e, 0xc), at<int>(e, 0x10), at<int>(e, 0x14), at<int>(e, 0x18), 0); }  // 0x23a9980: inlined
static void (*window)(void*, uint8_t*, uint64_t) = g_window;
static void g_apply(void* r, const uint8_t* s, uint32_t) {  // 0x22368e0
  memcpy(static_cast<uint8_t*>(r) + 0x5d0, s, 0xbc);
  var<int>(0x38a6fa4) = at<int>(r, 0x638), var<uint8_t>(0x3b6f7e7) = 1;
  sizes(r, 0, 0, at<int>(r, 0x670), at<int>(r, 0x674), at<int>(r, 0x670), at<int>(r, 0x674), 0);
  var<int>(0x3ae3d30) = at<int>(r, 0x630) != 0;
  var<int>(0x3b6ff40) = at<int>(r, 0x650);
  var<int>(0x3b6ff44) = at<uint8_t>(r, 0x64c) && (at<int>(r, 0x630) || at<int>(r, 0x618));
}
static int worlds, huds, ends, stores;
static std::vector<double> eyes;  // each world render's camera, metres right of the game's
static int picture_no;
static int samples = 1;
static D3D12_RESOURCE_DESC* get_desc(void*, D3D12_RESOURCE_DESC* d) { return *d = {}, d->SampleDesc.Count = samples, d; }
static void* resource_vt[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, reinterpret_cast<void*>(get_desc)};
static void* resource_obj = resource_vt;
struct D3d { int w = 1920, h = 1080, what[2] = {}; uint64_t rest[12] = {}; void* resource = &resource_obj; int dx = 0; float gain = 1; };  // a texture: what is in it, in its halves
struct Pooled { D3d* d3d; };
static D3d d3d_of_pictures[8];
static Pooled pictures[8];
static Pooled* next_picture() {
  const int i = picture_no++ % 8;
  pictures[i].d3d = &d3d_of_pictures[i], d3d_of_pictures[i].w = var<int>(0x3ae46b8), d3d_of_pictures[i].what[0] = d3d_of_pictures[i].what[1] = 1 + picture_no % 900, d3d_of_pictures[i].gain = 1;  // from 1000 on: frame generation's
  return &pictures[i];
}

// Frame generation in the game: its copies {d3d texture*, w, h, ...}, and Streamline 2.7 behind it. Structures by offset.
struct Copy { D3d* d3d; int w, h; uint8_t rest[0x30]; };
static int copies_alive, copy_w = 1920;
static constexpr uintptr_t kHudless = 0x377f2d8, kTagged = 0x377f2e0, kDepth = 0x377f2e8, kMotion = 0x377f2f0, kLens = 0x377f2f8;
static void end_copy(Copy** c) { if (*c) delete (*c)->d3d, delete *c, copies_alive--; }                       // 0x11cd9f0
static void g_make_copy(void** where, const char*, int w, int h, uint8_t) {                                    // 0x205fcf0
  Copy*& c = *reinterpret_cast<Copy**>(where);
  if (c && c->w != w) end_copy(&c), c = nullptr;
  if (!c) c = new Copy{new D3d{w, h}, w, h, {}}, copies_alive++;
}
static void (*make_copy)(void**, const char*, int, int, uint8_t) = g_make_copy;
static void copy_to(uintptr_t where, int what) {                                                              // 0x205ff00
  Copy*& c = var<Copy*>(where);
  (what ? g_make_copy : make_copy)(&var<void*>(where), "", copy_w * var<int>(0x3ae46b8) / var<int>(0x3ae4680), 1080, 0);
  if (what) c->d3d->what[0] = c->d3d->what[1] = what;
}
struct SlTag { const D3d* d3d = nullptr; uint32_t extent[4] = {}; };  // top, left, width, height
struct SlView { std::map<uint32_t, SlTag> tags; uint32_t mode = 0, frames = 0, flags = 0; bool memory = false; int set = 0; };
static std::map<uint32_t, SlView> sl;
static int sl_refuses = 0;  // this viewport's options
static uint32_t sl_presented = 1;
static uint32_t view_of(const void* v) { return *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(v) + 0x20); }
static int sl_set_tag(const void* v, const uint8_t* t, uint32_t n, void*) {
  for (; n--; t += 0x40) {
    if (*reinterpret_cast<const uint32_t*>(t + 8) != 0x4c6a5aad) return 5;
    SlTag& x = sl[view_of(v)].tags[*reinterpret_cast<const uint32_t*>(t + 0x28)];
    x.d3d = *reinterpret_cast<const D3d* const*>(t + 0x20), memcpy(x.extent, t + 0x30, 16);
  }
  return 0;
}
static int sl_state(const void*, uint8_t* s, const void*) {
  *reinterpret_cast<uint32_t*>(s + 0x30) = sl_presented, *reinterpret_cast<uint32_t*>(s + 0x34) = 3;
  return 0;
}
static int sl_options(const void* v, const uint8_t* o) {
  auto u = [&](size_t off) { return *reinterpret_cast<const uint32_t*>(o + off); };
  if (u(8) != 0xfac5f1cb || u(0x24) > 3) return 5;
  if (int(view_of(v)) == sl_refuses && u(0x20)) return 7;
  SlView& x = sl[view_of(v)];
  x.mode = u(0x20), x.frames = u(0x24), x.flags = u(0x28), x.set++;
  if (x.mode) x.memory = true;
  else if (!(x.flags & 8)) x.memory = false;
  return 0;
}
static void g_tag(void* picture, uint8_t) {  // 0x205f2e0
  if (!var<int>(0x377f2c8)) return;
  copy_to(kHudless, 1000 + static_cast<D3d*>(picture)->what[0]), copy_to(kTagged, 0);
  alignas(8) uint8_t t[3][0x40] = {};
  const D3d* d[3] = {var<Copy*>(kDepth)->d3d, var<Copy*>(kMotion)->d3d, var<Copy*>(kTagged)->d3d};
  for (uint32_t i = 0; i < 3; i++) at<uint32_t>(t[i], 8) = 0x4c6a5aad, at<const D3d*>(t[i], 0x20) = d[i], at<uint32_t>(t[i], 0x28) = i, at<uint32_t>(t[i], 0x2c) = 1;
  var<int (*)(const void*, const uint8_t*, uint32_t, void*)>(0x2615308)(&var<uint8_t>(0x377f230), t[0], 3, nullptr);
}
static void (*tag)(void*, uint8_t) = g_tag;
static void g_set_options() {  // 0x2062590
  auto& state = var<decltype(&sl_state)>(0x3bb31b8);
  auto& options = var<decltype(&sl_options)>(0x3bb31d0);
  if (!state) state = sl_state;
  alignas(8) uint8_t s[0x50] = {}, o[0x70] = {};
  at<uint32_t>(s, 0x18) = 3, at<uint32_t>(o, 8) = 0xfac5f1cb, at<uint32_t>(o, 0x18) = 3;
  state(&var<uint8_t>(0x377f230), s, nullptr);
  const uint32_t want = var<uint32_t>(0x377f2c8);
  const uint64_t tagged = std::exchange(var<uint64_t>(0x377f290), 0);
  at<uint32_t>(o, 0x20) = want && tagged && tagged == var<uint64_t>(0x377f268);
  at<uint32_t>(o, 0x24) = std::min(std::max(1u, want), at<uint32_t>(s, 0x34)), at<uint32_t>(o, 0x28) = 8;
  if (!options) options = sl_options;
  options(&var<uint8_t>(0x377f230), o);
}
static void (*set_options)() = g_set_options;

// Ray tracing's scene: the builder (RI+0x310), its two calls and the pass that submits. A mesh's structure is built, its size
// read back exactly two of the builder's steps later, its first memory freed one after that. The card needs two real updates to
// write the size; a build that is listed must be queued, and a list submitted once.
static uint8_t scene[0x600];
struct Mesh { int state = 0; uint64_t step = 0, update = 0; };
static std::vector<Mesh> meshes;
static int listed, queued, tops, builds = 1, first_builds = 1;       // first_builds 0: the update's first render has no scene update
static uint64_t top_of;                                   // the update the top level is of
static std::vector<std::pair<uint64_t, int>> traced;      // by each world render: the update of its scene, and how many there were
static std::string scene_fault;
static void bad(const char* why) { if (scene_fault.empty()) scene_fault = why; }
static void g_prepare(void* b) {  // 0x227ba90 with 0x2280e70, 0x2282a80
  if (listed) bad("builds listed and never queued");
  const uint64_t n = at<uint64_t>(b, 0x520), now = var<uint64_t>(0x3b6f3c0);
  meshes.push_back({});
  for (Mesh& m : meshes) {
    if (!m.state) m = {1, n, now}, listed++;
    else if (m.state == 1 && n == m.step + 2) {
      if (now < m.update + 2) bad("a size read before the card wrote it");
      m.state = 2, listed++;
    } else if (m.state == 1 && n > m.step + 2) bad("a size never read");
    else if (m.state == 2) m.state = 3;
  }
  at<int>(b, 0x308) = listed;
}
static void g_queue(void* b, void*) {  // 0x227b6d0
  if (queued) bad("jobs overwritten");
  at<uint64_t>(b, 0x520)++, queued = 1 + std::exchange(listed, 0);
  if (top_of == var<uint64_t>(0x3b6f3c0)) bad("two top levels in one update");
  top_of = var<uint64_t>(0x3b6f3c0), tops++;
}
static void (*prepare)(void*) = g_prepare;
static void (*queue)(void*, void*) = g_queue;
struct Hist { int eye; uint64_t update; };
static int hists, mixed;  // alive; read by the other eye, or old
static void scene_update(void* r, int eye) {  // 0x22584c0, then 0x224df50
  static uint64_t last;
  const bool first = std::exchange(last, var<uint64_t>(0x3b6f3c0)) != last;
  if (!var<uint8_t>(0x38a494f)) return;
  if (!first || first_builds) {
    for (int i = 0; i < builds; i++) prepare(at<void*>(r, 0x310)), queue(at<void*>(r, 0x310), nullptr), queued = 0;
  }
  traced.push_back({top_of, tops});
  for (uintptr_t where : {0x3ae3bf0, 0x3ae39d8, 0x3ae3a88, 0x3ae39c8}) {  // a denoiser's texture: made if missing, whose is it?
    auto& t = var<Hist*>(where);
    if (t && (t->eye != eye || t->update + 1 != var<uint64_t>(0x3b6f3c0))) mixed++;
    if (!t) t = new Hist, hists++;
    *t = {eye, var<uint64_t>(0x3b6f3c0)};
  }
}

static uint64_t g_world(void* r, void* view, void*, void*) {  // 0x2267230
  sizes(r, 0, 0, var<int>(0x3ae46b8), var<int>(0x3ae46bc), var<int>(0x3ae4680), var<int>(0x3ae4684), 0);
  if (var<uint8_t>(0x3b6f7e7)) var<int>(0x38a6fa8) = var<int>(0x38a6fa4), var<uint8_t>(0x3b6f7e7) = 0, var<uint8_t>(0x3b6f3cb) = 1;
  double d = 0;
  for (int i = 0; i < 3; i++) d += (at<double>(view, 0x70 + 72 + 8 * i) - at<double>(game_view, 0x70 + 72 + 8 * i)) * at<double>(game_view, 0x70 + 8 * i);
  eyes.push_back(d), worlds++;
  scene_update(r, d > 1e-6 ? 1 : d < -1e-6 ? -1 : 0);
  memcpy(main_view, view, kViewSize);
  at<void*>(r, 0x598) = main_view, at<void*>(r, 0x448) = next_picture();
  if (var<int>(0x377f2c8)) {
    const int what = at<Pooled*>(r, 0x448)->d3d->what[0];
    copy_to(kDepth, 2000 + what), copy_to(kMotion, 3000 + what), copy_to(kLens, 4000 + what);
    var<uint64_t>(0x377f290) = var<uint64_t>(0x377f268);
    tag(at<Pooled*>(r, 0x448)->d3d, 0);
  }
  var<uint8_t>(0x3b6f3cb) = 0;
  return 0;
}
// The HUD: a page of two full-screen views, a hidden one and one in the world, in a std::map (head, then nodes in order).
struct View { D3d d3d; struct { D3d* d3d; int w, h, mips; uint8_t format; } pooled; };
static View views_[4];
static uint8_t nodes[5][0xa0], ui_[0x80];
static int page_w, hud_faults;
// What draws the page: the library's commands. A panel blurs what is behind the page in a texture of its own first, in a call of its own.
static uint8_t backend[0x1000];
static D3d scratch;
static bool panel;              // the page has one
static bool repaint = true;     // the page changed: it is painted
static int widget, executes;    // something else on the page, drawn where it changed
static void g_find_target(void*, int colour, int, void** out, void**, uint8_t* view) { *view = colour < 9, *out = colour == 9 ? &scratch : &views_[colour].d3d; }  // 0x24b7990
static void (*find_target)(void*, int, int, void**, void**, uint8_t*) = g_find_target;
static void g_bind_texture(void* self, uint32_t slot, void* t, uint8_t, float) { at<void*>(self, 0x358 + 8 * slot) = t; }  // 0x24b5240
static void (*bind_texture)(void*, uint32_t, void*, uint8_t, float) = g_bind_texture;
// A page whose elements stand for places in the world: rectangles in texels, all in one draw as the library batches them. Its vertices and
// indices go through the backend's maps, each time into other memory, and every draw says where its triangles landed.
struct Rect { double x0, y0, x1, y1; };
static std::vector<Rect> rects;     // empty: the page of before
static int blurred = -1;            // this one shows the picture behind it, through a texture of its own
struct Landed { int rect; double x0, x1, y0, cut0, cut1; int dx, what; };
static std::map<const D3d*, std::vector<Landed>> landed;  // by what was drawn into
static uint8_t gpu_v[3][0x4000], gpu_i[3][0x1000];
static int ring;
struct GpuBuffer { void* resource; uint64_t element, bytes; };
static GpuBuffer v_buffer{nullptr, 0x30, 0x4000}, i_buffer{nullptr, 2, 0x1000};
static void* v_entry[2] = {&v_buffer, (void*)0x30}, *i_entry[1] = {&i_buffer};
static void* find_v(void* map, const int* id) { return map == backend + 0x150 && *id == 20 ? v_entry : nullptr; }                                    // 0x13ecb50
static void* find_i(void* map, const int* id) { return map == backend + 0x178 && *id == 21 ? i_entry : nullptr; }                                    // 0x13ecab0
static void** find_slot(void* map, void** out, const int* id) {                                                                                      // 0x13eced0
  auto* const m = static_cast<uint8_t*>(map);
  uint32_t i = 0;
  while (i < at<uint32_t>(m, 0x10) && at<int*>(m, 8)[i] != *id) i++;
  return out[0] = at<int*>(m, 8) + i, out[1] = at<uint8_t*>(m, 0x18) + 16 * i, out;
}
static void* g_map_v(void*, int id) { return id == 20 ? memset(gpu_v[ring], 0, sizeof gpu_v[0]) : nullptr; }
static void* g_map_i(void*, int id) { return id == 21 ? memset(gpu_i[ring], 0, sizeof gpu_i[0]) : nullptr; }
static void g_unmap(void*, int) {}
static void* (*map_v)(void*, int) = g_map_v, *(*map_i)(void*, int) = g_map_i;
static void (*unmap_v)(void*, int) = g_unmap, (*unmap_i)(void*, int) = g_unmap;
// The library itself: a view paints everything only when it is told to.
static uint8_t ui_view[0x240], packet[0x100];
static int all_added, all_painted;
static void add_all(void* view) { all_added += view == ui_view; }
static uintptr_t ui_library() { return uintptr_t(add_all) - 0x49cce0; }
static uint64_t g_collect(void*, void*, void*) { return 3; }
static uint8_t* packet_at = packet;
static uint8_t** g_packet(void*, uint8_t** out) { return *out = packet_at, packet[0x8c] = 0, out; }
static uint64_t (*collect)(void*, void*, void*) = g_collect;
static uint8_t** (*make_packet)(void*, uint8_t**) = g_packet;
struct List { const uint32_t (*list)[2]; const uint8_t* data; uint32_t count, unused; };
struct Entry { int id, unused; const uint8_t* data; uint64_t unused2; };
static void g_execute(void* self, const List* l, uint32_t n, const void* constants, uint32_t m) {  // 0x24b47e0
  executes++;
  static D3d* target = nullptr;  // stays bound from call to call, like what follows
  static float to[4][4];
  static int vb = -1, ib = -1;
  static double cut[2];
  for (; n--; l++)
    for (uint32_t i = 0; i < l->count; i++) {
      const int* a = reinterpret_cast<const int*>(l->data + l->list[i][1]);
      void *t = nullptr, *depth = nullptr;
      uint8_t view = 0;
      switch (l->list[i][0]) {
        case 0: hud_faults += at<int>(self, 0x20) != 0, at<int>(self, 0x20) = a[0]; break;  // each run from the same state
        case 8: find_target(self, a[0], a[1], &t, &depth, &view), target = static_cast<D3d*>(t), cut[0] = 0, cut[1] = target->w, vb = -1; break;
        case 14: bind_texture(self, a[0], a[2] == at<int>(self, 0xcc0) ? at<void*>(self, 0xcb8) : &scratch, 0, 1); break;
        case 3: {
          int* key[2];
          find_slot(static_cast<uint8_t*>(self) + 0x1a0, reinterpret_cast<void**>(key), a);
          hud_faults += *key[1] != 0;
          const auto* e = static_cast<const Entry*>(constants);
          for (uint32_t k = 0; k < m; k++) if (e[k].id == a[0]) memcpy(to, e[k].data + uint32_t(a[1]), 64);
          break;
        }
        case 4: vb = a[0]; break;
        case 5: ib = a[0]; break;
        case 10: cut[0] = at<float>(const_cast<int*>(a), 4), cut[1] = cut[0] + at<float>(const_cast<int*>(a), 12); break;
        case 9: landed[target].clear(); break;
        case 6: if (vb == 20 && ib == 21) {
          const D3d* source = static_cast<D3d*>(at<void*>(self, 0x358));
          for (int k = a[1]; k < a[1] + a[0]; k += 6) {
            Landed r{at<uint16_t>(gpu_i[ring], 2 * size_t(k)) / 4, 9, -9, 9, cut[0], cut[1], source ? source->dx : 0, source ? source->what[0] : 0};
            for (int c = 0; c < 6; c++) {
              const float* v = &at<float>(gpu_v[ring], 0x30 * size_t(a[2] + at<uint16_t>(gpu_i[ring], 2 * size_t(k + c))));
              const double x = double(to[0][0]) * v[0] + double(to[0][1]) * v[1] + double(to[0][3]) * v[3], y = double(to[1][1]) * v[1] + double(to[1][3]) * v[3];
              r.x0 = std::min(r.x0, x), r.x1 = std::max(r.x1, x), r.y0 = std::min(r.y0, y);
            }
            landed[target].push_back(r);
          }
        } else if (a[0]) target->what[1] = a[0]; else target->what[0] = at<D3d*>(self, 0x358)->what[0], target->dx = at<D3d*>(self, 0x358)->dx; break;
      }
    }
}
static void (*execute)(void*, const List*, uint32_t, const void*, uint32_t) = g_execute;
static void paint_rects(int view) {
  ring = (ring + 1) % 3;
  auto* const v = static_cast<uint8_t*>(map_v(backend, 20));
  auto* const x = static_cast<uint8_t*>(map_i(backend, 21));
  for (size_t r = 0; r < rects.size(); r++)
    for (int c = 0; c < 6; c++) {
      const int corner = (const int[]){0, 1, 2, 2, 1, 3}[c];
      at<uint16_t>(x, 2 * (100 + 6 * r + size_t(c))) = uint16_t(4 * r + size_t(corner));
      float* p = &at<float>(v, 0x30 * (8 + 4 * r + size_t(corner)));
      p[0] = float(corner & 1 ? rects[r].x1 : rects[r].x0), p[1] = float(corner & 2 ? rects[r].y1 : rects[r].y0), p[3] = 1;
    }
  unmap_v(backend, 20), unmap_i(backend, 21);
  alignas(16) float constants[2][4][4] = {{}, {{1 / 1920.f, 0, 0, 0}, {0, 1 / 1080.f, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
  const Entry entry{3, 0, reinterpret_cast<const uint8_t*>(constants), 0};
  const float cut[] = {0, 100, 0, 1700, 1080};  // the first word is "on"
  int args[] = {5, view, -1, 0, 1, 77, 9, -1, 0, 0, 3, 64, 20, 21, int(rects.size()) * 6, 100, 8, 0, 1, 9, 1, 0, 0, 0, 0};
  memcpy(args + 21, cut + 1, 16);
  auto at_ = [](uint32_t i) { return 4 * i; };
  const uint32_t blur[][2] = {{0, 0}, {8, at_(6)}, {14, at_(3)}, {6, at_(8)}};
  const uint32_t page[][2] = {{0, 0}, {8, at_(1)}, {9, at_(1)}, {14, at_(17)}, {3, at_(10)}, {4, at_(12)}, {5, at_(13)}, {10, at_(20)}, {6, at_(14)}};
  const auto* data = reinterpret_cast<const uint8_t*>(args);
  const List lists[] = {{blur, data, 4, 0}, {page, data, 9, 0}};
  if (blurred >= 0) at<int>(backend, 0x20) = 0, execute(backend, &lists[0], 1, &entry, 1);
  at<int>(backend, 0x20) = 0, execute(backend, &lists[1], 1, &entry, 1);
}
static void g_paint_view(void*, void* v, uint64_t w, uint64_t h, uint8_t) {  // 0x24bf810
  const int i = int((static_cast<uint8_t*>(v) - 0x28 - nodes[0]) / 0xa0) - 1;
  View& x = views_[i];
  x.d3d.w = x.pooled.w = int(w), x.d3d.h = x.pooled.h = int(h), x.pooled.d3d = &x.d3d;
  if (!repaint || at<int>(v, 0x64) || !at<uint8_t>(v, 0x10)) return;
  if (!rects.empty()) return i ? void() : paint_rects(i);
  const int args[] = {5, 9, -1, 0, 1, 77, 0, i, -1, 0, 1, 9, widget};
  const uint32_t blur[][2] = {{0, 0}, {8, 4}, {14, 12}, {6, 24}}, page[][2] = {{0, 0}, {8, 28}, {14, 36}, {6, 24}, {6, 48}}, other[][2] = {{0, 0}, {8, 28}, {6, 48}};
  const auto* data = reinterpret_cast<const uint8_t*>(args);
  const List lists[] = {{blur, data, 4, 0}, {page, data, 5, 0}, {other, data, 3, 0}};
  auto run = [&](int which) { at<int>(backend, 0x20) = 0, execute(backend, &lists[which], 1, nullptr, 0); };
  if (panel) run(0), run(1);
  else if (widget) run(2);
}
static void (*paint_view)(void*, void*, uint64_t, uint64_t, uint8_t) = g_paint_view;
static void g_backdrop(void*, void* d) { at<void*>(backend, 0xcb8) = d; if (d && static_cast<D3d*>(d)->w != var<int>(0x3ae4680)) hud_faults++; }       // 0x24bf200
static void g_paint(void* ui, int w, int h, char) { page_w = w; for (int i = 1; i < 5; i++) paint_view(ui, nodes[i] + 0x28, w, h, 0); }  // 0x24bee40
static void (*backdrop)(void*, void*) = g_backdrop;
static void (*paint)(void*, int, int, char) = g_paint;
static Texture* other_picture;  // the mod's: the HUD goes on it as well
static std::vector<Landed> seen[2];  // by each eye, on the first view
static int panel_behind[2], panel_faults, widget_faults;  // what is behind the panel for each eye, when it was painted last
static void make_ui() {
  for (auto& n : nodes) at<uint8_t>(n, 0x19) = &n == &nodes[0], at<void*>(n, 0) = at<void*>(n, 0x10) = nodes[0];
  // Root 2, left 1, right 4 with left 3.
  auto link = [](int p, size_t side, int c) { at<void*>(nodes[p], side) = nodes[c], at<void*>(nodes[c], 8) = nodes[p]; };
  link(2, 0, 1), link(2, 0x10, 4), link(4, 0, 3), at<void*>(nodes[2], 8) = nodes[0], at<void*>(nodes[0], 0) = nodes[1];
  for (int i = 1; i < 5; i++) at<uint8_t>(nodes[i], 0x38) = i != 2, at<int>(nodes[i], 0x8c) = i == 3, at<void*>(nodes[i], 0x98) = &views_[i - 1].pooled;
  static int slots[2][4] = {{0}, {1}}, ids[2] = {3, 4};
  at<int*>(backend, 0x1a8) = ids, at<int>(backend, 0x1b0) = 2, at<void*>(backend, 0x1b8) = slots;
  at<void*>(ui_, 0x20) = nodes[0], at<void*>(ui_, 0x60) = backend, at<int>(backend, 0xcc0) = 77;
}
// The pause menu's background: asked for (RI+0x428), shown (+0x429), kept (+0x430). Without a world the HUD makes the picture.
static int gain_faults = 0;  // one eye brighter than the other
static int blank = 0;  // what such a picture holds
static uint64_t g_hud(void* r) {
  if (!at<void*>(r, 0x448)) at<void*>(r, 0x448) = next_picture(), at<uint8_t>(r, 0x460) = 1, blank = at<Pooled*>(r, 0x448)->d3d->what[0];
  {
    D3d* const d = at<Pooled*>(r, 0x448)->d3d;
    const bool hdr = var<uint8_t>(0x38a48d2);
    Copy*& kept = at<Copy*>(r, 0x430);
    uint8_t &asked = at<uint8_t>(r, 0x428), &show = at<uint8_t>(r, 0x429);
    if (asked || (show && (!kept || kept->w != d->w || kept->h != d->h))) {
      if (kept) delete kept->d3d, delete kept;
      kept = new Copy{new D3d{d->w, d->h, {d->what[0], d->what[0]}}, d->w, d->h, {}}, kept->d3d->gain = d->gain / (hdr ? var<float>(0x375016c) : 1);
    }
    if (show) d->what[0] = d->what[1] = kept->d3d->what[0], d->gain = kept->d3d->gain * (hdr ? var<float>(0x375578c) : 1);
    else if (!asked && kept) delete kept->d3d, delete kept, kept = nullptr;
    asked = 0;
  }
  backdrop(ui_, at<Pooled*>(r, 0x448)->d3d), paint(ui_, var<int>(0x3ae46b8), 1080, 0), backdrop(ui_, nullptr);
  if (panel && repaint) panel_behind[0] = at<Pooled*>(r, 0x448)->d3d->what[0], panel_behind[1] = other_picture ? static_cast<Pooled*>(other_picture)->d3d->what[0] : panel_behind[0];
  if (at<uint8_t>(r, 0x429) && other_picture) gain_faults += std::fabs(static_cast<Pooled*>(other_picture)->d3d->gain - at<Pooled*>(r, 0x448)->d3d->gain) > 1e-5f;
  if (!other_picture) seen[1] = landed[at<Copy*>(nodes[1], 0x98)->d3d];
  for (int eye = 0; eye < (other_picture ? 2 : 1); eye++) {
    const RightPanels right(eye ? ui_ : nullptr);  // as src/picture_engine.cpp's hook on the composite, which reads texel by texel
    const HalfViews mine(ui_);
    seen[eye] = landed[at<Copy*>(nodes[1], 0x98)->d3d];
    for (int i : {1, 4}) {
      const int* on = at<Copy*>(nodes[i], 0x98)->d3d->what;
      panel_faults += panel && on[0] != panel_behind[eye], widget_faults += on[1] != widget;
    }
    for (int i : {1, 4}) hud_faults += at<Copy*>(nodes[i], 0x98)->w != var<int>(0x3ae46b8);
    for (int i : {2, 3}) hud_faults += at<void*>(nodes[i], 0x98) != &views_[i - 1].pooled;
  }
  for (int i = 1; i < 5; i++) hud_faults += at<void*>(nodes[i], 0x98) != &views_[i - 1].pooled;
  hud_faults += page_w != var<int>(0x3ae4680);
  return huds++, 0;
}
// The effect graphs' sizes against the game side's: a difference restarts them.
static uint32_t graph[7];
static int graph_restarts;
static void g_graph(void*, const uint8_t* on, void*, uint32_t* s, void*, void*) {  // 0x1f1a720
  if (!*on || !memcmp(s, &var<uint32_t>(0x377e7f8), 24)) return;
  memcpy(s, &var<uint32_t>(0x377e7f8), 24), graph_restarts++;
}
static void (*graph_sizes)(void*, const uint8_t*, void*, uint32_t*, void*, void*) = g_graph;
static float wide_end;
static int end_faults, taken;
static D3d shown;  // the back buffer
static uint64_t g_end(void* r) {  // 0x2239730
  shown = *at<Pooled*>(r, 0x448)->d3d;
  if (int(var<int>(0x3ae46b8) * (wide_end ? wide_end : 1)) != var<int>(0x3ae4680)) end_faults++;  // its viewport on the back buffer
  if (var<int>(0x377f2c8) && var<Copy*>(kHudless) && var<Copy*>(kTagged)) memcpy(var<Copy*>(kTagged)->d3d->what, var<Copy*>(kHudless)->d3d->what, 8);
  return ends++, 0;
}
static std::function<void(IDXGISwapChain*, uint64_t)> on_present;  // the mod's, below Streamline
static int depth_reads = 0;
static uint64_t g_present(void*) {
  set_options();
  auto reach = [] { if (on_present) on_present(reinterpret_cast<IDXGISwapChain*>(0x10), 0); };
  if (sl[1].mode) for (int i = 0; i < 2; i++) std::thread(reach).join();  // Streamline's own thread, the generated picture too
  else reach();
  return 0;
}
static void g_store(void*) { stores++; }
static uint64_t (*world)(void*, void*, void*, void*) = g_world;
static void (*apply)(void*, const uint8_t*, uint32_t) = g_apply;
static uint64_t g_frame(void* r, void* params, void* view, void*) {  // 0x223b870
  var<uint8_t>(0x38a494e) = var<int>(0x3ae3d30) == 1;                               // 0x2268550
  var<uint8_t>(0x38a494f) = var<int>(0x3ae3d30) || at<int>(r, 0x618);
  var<uint8_t>(0x377f29f) = var<uint8_t>(0x377f29e) && var<int>(0x3b6ff44);
  var<uint8_t>(0x38a4957) = var<uint8_t>(0x38a494f) && at<int>(r, 0x628) && !var<uint8_t>(0x377f29f);  // 0x2268550
  var<int>(0x377f2c8) = var<int>(0x3b6ff40);                                        // 0x2060130
  const uint8_t yes = 1;
  const uint32_t w = at<uint32_t>(ri, 0x670), game[] = {w * 2 / 3, 720, w, 1080, w, 1080};  // the game's side knows nothing of us
  memcpy(&var<uint32_t>(0x377e7f8), game, 24), graph_sizes(nullptr, &yes, nullptr, graph, nullptr, nullptr);
  if (at<bool>(params, 8)) return world(r, view, nullptr, nullptr);
  return at<void*>(r, 0x448) = nullptr, 0;
}
static uint64_t (*frame)(void*, void*, void*, void*) = g_frame;
static uint64_t (*hud)(void*) = g_hud, (*end)(void*) = g_end, (*present)(void*) = g_present;
static void (*store)(void*) = g_store;

// The game's side of the page: what it projects, its cursor, the text over a piece of evidence.
static uintptr_t g_project(float* out, const float* w, const uint8_t* v, uint8_t) {  // 0x1dce4a0
  const double* m = &at<double>(const_cast<uint8_t*>(v), 0x1d0);
  double c[4];
  for (int k = 0; k < 4; k++) c[k] = w[0] * m[k] + w[1] * m[4 + k] + w[2] * m[8 + k] + m[12 + k];
  return out[0] = float(0.5 + 0.5 * c[0] / c[3]), out[1] = float(0.5 - 0.5 * c[1] / c[3]), uintptr_t(out);
}
static uintptr_t (*project)(float*, const float*, const uint8_t*, uint8_t) = g_project;
static void* g_position(void* out, const float*) { return out; }  // 0x4581d0
static void* (*position)(void*, const float*) = g_position;
using Any = uint64_t (*)(void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*);
static float text_place[3], text_offset = 0;
static uint64_t g_tooltip(void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*) {  // 0x19d93d0
  float at_[2];
  project(at_, text_place, game_view, 0), at_[0] = (at_[0] + text_offset) * 1920, at_[1] *= 1080;
  return position(at_, at_) == at_;
}
static uint64_t g_cursor(void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*, void*) { return 0; }  // 0x1a2bfe0
static Any tooltip = g_tooltip, cursor = g_cursor, other_hooks[2] = {g_cursor, g_cursor};
static std::vector<std::vector<float>> placed;  // in the world
static float cursor_at[2] = {-1, 0};
static bool text_out = false;
static void game_side() {
  float xy[2];
  for (auto& w : placed) project(xy, w.data(), game_view, 0);
  uint8_t c[0x200] = {};
  c[0x10c] = cursor_at[0] >= 0, at<float>(c, 4) = cursor_at[0], at<float>(c, 8) = cursor_at[1];
  cursor(nullptr, c, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
  if (text_out) tooltip(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
  if (make_packet(ui_view, &packet_at) && packet[0x8c]) all_painted++;
  collect(ui_view, nullptr, nullptr);
}

static bool in_world = true;  // a menu, video or loading screen renders no world
static void updates(int n) {
  static uint8_t params[16] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1};
  static uint8_t swapchain[16];
  params[8] = in_world;
  for (int i = 0; i < n; i++) var<uint64_t>(0x3b6f3c0)++, var<uint32_t>(0x39271d4)++, var<uint64_t>(0x377f268)++, game_side(), frame(ri, params, game_view, nullptr), hud(ri), end(ri), present(swapchain);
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
static int make_fails = 0;  // the n-th texture from now isn't there
static std::string told;  // Quiver and the window

namespace overlap {
const Build& build() { static const Build b{1, 1, "stand-in", true}; return b; }
void log_build() {}
template <typename T> T global(uintptr_t r) { return var<T>(r); }
template uint8_t global<uint8_t>(uintptr_t);
template float global<float>(uintptr_t);
template int32_t global<int32_t>(uintptr_t);
template uint32_t global<uint32_t>(uintptr_t);
template uint64_t global<uint64_t>(uintptr_t);
template const uint8_t* global<const uint8_t*>(uintptr_t);
template <typename T> T* global_at(uintptr_t r) { return &var<T>(r); }
template uint8_t* global_at<uint8_t>(uintptr_t);
template uint32_t* global_at<uint32_t>(uintptr_t);
std::string module_of(const void*) { return "stand-in"; }
static void nothing(void*) {}
void* function(uintptr_t r) {
  switch (r) {
    case 0x11cd9f0: return reinterpret_cast<void*>(end_copy);
    case 0x13ecb50: return reinterpret_cast<void*>(find_v);
    case 0x13ecab0: return reinterpret_cast<void*>(find_i);
    case 0x13eced0: return reinterpret_cast<void*>(find_slot);
  }
  return reinterpret_cast<void*>(nothing);
}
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
    case 0x205f2e0: return take(tag, d, o);
    case 0x2062590: return take(set_options, d, o);
    case 0x226b790: return take(sizes, d, o);
    case 0x23a9980: return take(window, d, o);
    case 0x1f1a720: return take(graph_sizes, d, o);
    case 0x24bf200: return take(backdrop, d, o);
    case 0x24bee40: return take(paint, d, o);
    case 0x24bf810: return take(paint_view, d, o);
    case 0x24b47e0: return take(execute, d, o);
    case 0x24b7990: return take(find_target, d, o);
    case 0x24b5240: return take(bind_texture, d, o);
    case 0x205fcf0: return take(make_copy, d, o);
    case 0x24b9c40: return take(map_v, d, o);
    case 0x24b9770: return take(map_i, d, o);
    case 0x24b9c10: return take(unmap_v, d, o);
    case 0x24b9740: return take(unmap_i, d, o);
    case 0x1dce4a0: return take(project, d, o);
    case 0x4581d0: return take(position, d, o);
    case 0x19d93d0: return take(tooltip, d, o);
    case 0x1a2bfe0: return take(cursor, d, o);
    case 0x1ada170: return take(other_hooks[0], d, o);
    case 0x18b3d90: return take(other_hooks[1], d, o);
    case 0x227ba90: return take(prepare, d, o);
    case 0x227b6d0: return take(queue, d, o);
  }
  return false;
}
void closeup_prepare() { places_prepare(); }
void closeup_config(const std::string&, const std::string&) {}
void closeup_apply(th::stereo_common::Options&, const void*, bool, bool*) {}
static markers::Grid depth_picture;
static bool every_pair;
const markers::Grid& closeup_grid() { return depth_picture; }
void closeup_every_pair(bool on) { every_pair = on; }
bool closeup_play() { return false; }
static DWORD renderer;
void closeup_present(IDXGISwapChain* sc) { depth_reads++; if (!sc || GetCurrentThreadId() != renderer) printf("FAIL: the game's memory is read on another thread\n"), fails++; }
std::string closeup_status() { return {}; }
bool picture_prepare() { return true; }
bool picture_prepare_wide() { return true; }
std::string picture_refusal(void*) { return {}; }
void picture_ui_also(Texture* t) { other_picture = t; }
Texture* picture_ui_other() { return other_picture; }
static int unders;
void picture_under_now() { unders++; }
void picture_wide_end(float s) { wide_end = s; }
static std::vector<Copy*> ours;  // taken from the pool for the HUD
void pool_release(Texture* t) {
  if (!t) return;
  if (auto i = std::find(ours.begin(), ours.end(), t); i != ours.end()) { delete (*i)->d3d, delete *i, ours.erase(i), taken--; return; }
  delete reinterpret_cast<Hist*>(t), hists--;
}
Texture* picture_take(int w, int h, unsigned char, const char*) { return taken++, ours.push_back(new Copy{new D3d{w, h}, w, h, {}}), ours.back(); }
void picture_stretch(Texture* into, void* from, float gain) { memcpy(static_cast<Copy*>(into)->d3d->what, static_cast<D3d*>(from)->what, 8), static_cast<Copy*>(into)->d3d->gain = gain * static_cast<D3d*>(from)->gain; }
void picture_shift(Texture* into, void* from, float dx) { picture_stretch(into, from), static_cast<Copy*>(into)->d3d->dx = int(std::lround(dx)); }
void tape_register() {}
PictureEngine picture_engine(void* r, th::stereo_common::Output) {
  static D3d d3d[8];
  static Pooled made[8];
  static int no;
  PictureEngine e;
  e.picture = &at<void*>(r, 0x448), e.owned = &at<uint8_t>(r, 0x460);
  e.known = [](void*) { return true; }, e.hold = [](void*) { return true; }, e.release = [](void* t) { if (std::find(ours.begin(), ours.end(), t) != ours.end()) pool_release(t); };
  e.make = [](void*, int) -> void* { if (make_fails && !--make_fails) return nullptr; return no++, d3d[no % 8].w = half_screen() ? half_screen() : 1920, made[no % 8].d3d = &d3d[no % 8], &made[no % 8]; };
  e.draw = [](void* into, int half, void* from) {
    static void* left;
    const int what = static_cast<Pooled*>(from)->d3d->what[0];
    static_cast<Pooled*>(into)->d3d->what[half] = what;
    if (what > 1000) return;  // frame generation's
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
Image module_image(const wchar_t*) { return {ui_library(), 0x49e000}; }
bool sig_match(const void*, const char*) { return true; }
bool hook_fn(void* f, void* detour, void** original, const char*) {
  const uintptr_t r = uintptr_t(f) - ui_library();
  if (r == 0x4945d0) *original = reinterpret_cast<void*>(collect), collect = reinterpret_cast<decltype(collect)>(detour);
  else if (r == 0x494bc0) *original = reinterpret_cast<void*>(make_packet), make_packet = reinterpret_cast<decltype(make_packet)>(detour);
  else return false;
  return true;
}
void* hook_vtable(void* obj, size_t i, void* detour) { return std::exchange((*static_cast<void***>(obj))[i], detour); }
void hook_batch_begin() {}
void hook_batch_end() {}
void hypr_set_window_tag(const std::string& t) { told += "tag[" + t + "] "; }
int hypr_display_stereo_now() { return 0; }
void quiver_stereo_layout(const char* l) { told += std::string(l) + "@" + std::to_string(worlds) + " "; }  // and after how many world renders
void present_on(PresentFn f) { on_present = f; }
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

static bool half(uint32_t v) {
  const uint32_t* e = sl[v].tags[53].extent;
  return sl[v].mode == 1 && e[1] == (v == 2) * 960u && e[2] == 960;
}

int main(int argc, char**) {
  setvbuf(stdout, nullptr, _IONBF, 0);
  overlap::renderer = GetCurrentThreadId();
  image = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x3e6c000, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
  camera();
  var<uint8_t>(0x377f29e) = 1;  // DLSS is there
  var<int>(0x3ae46b8) = var<int>(0x3ae4680) = 1920, var<int>(0x3ae46bc) = 1080;
  make_ui();
  const struct { uintptr_t at; uint8_t b[8]; } reads[] = {{0x223da28, {0xc5, 0xf2, 0x2a, 0x0d, 0x88, 0x6c, 0x8a, 0x01}},
      {0x223dd44, {0xc5, 0xfa, 0x2a, 0x05, 0x6c, 0x69, 0x8a, 0x01}}, {0x2237e99, {0xc5, 0xf2, 0x2a, 0x0d, 0x17, 0xc8, 0x8a, 0x01}}};
  for (auto& r : reads) memcpy(&var<uint8_t>(r.at), r.b, 8);
  auto shape_w = [&](int i) { return at<int>(image, reads[i].at + 8 + var<int>(reads[i].at + 4)); };  // what the instruction reads
  var<uint32_t>(0x377f250) = 1, var<uint64_t>(0x377f268) = 0x100;
  var<decltype(&sl_set_tag)>(0x2615308) = sl_set_tag;
  at<void*>(ri, 0x310) = scene;
  static uint8_t caps[0x100];
  var<void*>(0x38a6cc8) = caps;
  const Settings r18{.hdr = 1, .aa = 2};
  auto tells = [&](const char* what) {
    if (told != what) printf("FAIL: want \"%s\", told \"%s\"\n", what, told.c_str()), fails++;
    told.clear();
  };

  th::features_register();
  if (argc > 1) {  // the game starts with 3D, the option and its frame generation on
    config("stereo.max_crossed", "0"), config("stereo.frame_gen", "1"), config("stereo.mode", "sbs");
    th::features_start();
    Settings on = r18;
    on.dlss_fg = 1, in_world = false, apply(ri, block(on).data(), 5), told.clear(), updates(5), tells("");  // logos: its own pictures
    CHECK(!sl[1].mode && !sl[2].set && !halves_drawn);
    in_world = true, updates(2);  // the upscaler comes into force in the first world render
    CHECK(worlds == 3 && composed == 1 && half(1) && half(2) && sl[1].tags[2].d3d->what[0] == 1000 + shown.what[0] && sl[2].tags[2].d3d->what[1] == 1000 + shown.what[1]);
    tells("tag[stereo-hsbs] hsbs@3 ");
    in_world = false, updates(3);
    CHECK(!sl[1].mode && !sl[2].mode && sl[2].memory);
    printf(fails ? "%d checks FAILED\n%s" : "PASSED\n", fails, said.c_str());
    return fails != 0;
  }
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

  // Frame generation. What the present had: both eyes generated from their own pictures, each for its half...
  using Extents = std::vector<uint32_t>;
  auto extent = [](uint32_t view, uint32_t type) { const uint32_t* e = sl[view].tags[type].extent; return Extents(e, e + 4); };
  const Extents halves[] = {{0, 0, 960, 1080}, {0, 960, 960, 1080}}, whole = {0, 0, 0, 0};
  auto generated = [&] {
    bool ok = true;
    for (uint32_t v : {1u, 2u}) {
      SlView& x = sl[v];
      const int what = shown.what[v - 1];
      ok &= x.mode == 1 && x.memory && extent(v, 53) == halves[v - 1] && extent(v, 2) == halves[v - 1] && extent(v, 0) == whole;
      ok &= x.tags[0].d3d->what[0] == 2000 + what && x.tags[1].d3d->what[0] == 3000 + what && x.tags[2].d3d->what[v - 1] == 1000 + what;
    }
    return ok && shown.what[0] != shown.what[1] && sl[1].frames == sl[2].frames;
  };
  // ... or nothing generated for two halves, or the game's own picture with its own frame generation as without the mod.
  auto none = [&](bool memory) { return !sl[1].mode && !sl[2].mode && sl[2].memory == memory; };
  auto games_own = [&] {
    const int what = shown.what[0];
    return sl[1].mode == 1 && !sl[2].mode && !sl[2].memory && extent(1, 53) == whole && extent(1, 2) == whole && sl[1].tags[2].d3d->what[0] == 1000 + what &&
           sl[1].tags[0].d3d->what[0] == 2000 + what && shown.what[1] == what;
  };
  Settings fg = r18;
  fg.dlss_fg = 1;
  with(fg);
  CHECK(one() && games_own() && !sl[2].set && set_options == g_set_options);  // the option is off: nothing hooked, 3D ruled out
  config("stereo.frame_gen", "1");
  with(fg);
  CHECK(both() && generated() && copies_alive == 9);  // two sets of four and the one the end draws
  for (int i = 0; i < 5; i++) {
    updates(1);
    CHECK(generated());
  }
  depth_reads = 0, updates(5); CHECK(depth_reads == 5);
  fg.dlss_fg = 3, with(fg);
  CHECK(both() && generated() && sl[2].frames == 3);
  // A menu: no generated pictures, the memory stays; and back.
  in_world = false, updates(1); CHECK(none(true) && shown.what[0] == shown.what[1]);
  updates(3); CHECK(none(true));
  in_world = true, updates(1); CHECK(generated());
  // Another size: both sets follow. And the game's own pictures count in between.
  copy_w = 2560, updates(1); CHECK(generated() && copies_alive == 9);
  copy_w = 1920, updates(1); CHECK(generated());
  // 3D off and on, then refused by another setting, with frame generation staying on.
  config("stereo.mode", "off"), updates(1); CHECK(games_own());
  updates(1); CHECK(games_own() && copies_alive == 5);  // the other eye's set is let go
  config("stereo.mode", "sbs"), updates(1); CHECK(generated() && copies_alive == 9);
  config("stereo.stage", "d"), updates(2); CHECK(games_own());
  config("stereo.stage", "f"), updates(1); CHECK(generated());
  config("stereo.frame_gen", "0"), updates(1); CHECK(games_own());
  config("stereo.frame_gen", "1"), updates(1); CHECK(generated());
  // Off in the game's settings, in the world and in a menu: the second viewport gives its memory back.
  with(r18); CHECK(both() && none(false) && copies_alive == 5);
  with(fg); CHECK(both() && generated());
  in_world = false, apply(ri, block(r18).data(), 5), updates(2); CHECK(none(false));
  in_world = true, updates(2); CHECK(none(false) && composed);
  apply(ri, block(fg).data(), 5), updates(1); CHECK(generated());
  // No room for the HUD-less pictures, or for the picture itself: nothing is generated for halves that aren't there.
  make_fails = 2, updates(1); CHECK(none(true) && shown.what[0] != shown.what[1]);
  updates(1); CHECK(generated());
  make_fails = 1, updates(1); CHECK(none(true) && shown.what[0] == shown.what[1]);
  updates(1); CHECK(generated());
  // Streamline refuses one eye: neither generates, in that very present; then 3D is ruled out until the setting is made again.
  sl_refuses = 2, said.clear(), updates(1); CHECK(none(true));
  updates(1); CHECK(games_own() && said.find("no 3D: frame generation is on: Streamline refused it") != std::string::npos);
  sl_refuses = 0, updates(3); CHECK(games_own());
  config("stereo.frame_gen", "0"), config("stereo.frame_gen", "1"), updates(1); CHECK(generated());
  // FSR's doesn't work for two eyes, option or not.
  Settings fsr = r18;
  fsr.fsr_fg = 1, with(fsr); CHECK(one());
  config("stereo.frame_gen", "0"), with(r18);
  CHECK(both() && none(false));

  // Ray tracing with its option: both eyes trace this update's scene, which is built once, and the builder steps as in 2D.
  auto one_scene = [&](int renders) {  // since the last with()
    bool ok = scene_fault.empty() && !traced.empty() && traced.back().first == var<uint64_t>(0x3b6f3c0);
    for (size_t i = traced.size() - traced.size() % renders; ok && i >= size_t(renders); i -= renders)
      for (int k = 0; k < renders; k++) ok &= traced[i - 1 - k] == traced[i - 1];
    return ok && at<uint64_t>(scene, 0x520) == uint64_t(tops) && tops == int(traced.size()) / renders;
  };
  auto fresh = [&] { traced.clear(), tops = 0, at<uint64_t>(scene, 0x520) = 0, meshes.clear(), scene_fault.clear(); };
  config("stereo.mode", "sbs");
  Settings rt = r18;
  rt.rt = 1;
  fresh(), with(rt); CHECK(one() && one_scene(1) && prepare == g_prepare);  // the option is off: nothing hooked, 3D ruled out
  config("stereo.ray_tracing", "1");
  fresh(), updates(20); CHECK(one_scene(2) && worlds == 50 && prepare != g_prepare);
  with(rt); CHECK(both() && one_scene(2) && said.empty());
  // Each eye's denoisers read their own last picture, and the other eye's textures go when 3D does.
  mixed = 0, updates(10); CHECK(!mixed && hists == 8);
  config("stereo.ray_histories", "0"), updates(3); CHECK(mixed && hists == 4);
  config("stereo.ray_histories", "1"), updates(3), mixed = 0, updates(5); CHECK(!mixed && hists == 8);
  config("stereo.mode", "off"), updates(1); CHECK(hists == 4);
  config("stereo.mode", "sbs"), updates(1);
  // 3D off and on, and a menu, without a missed step.
  config("stereo.mode", "off"), fresh(), updates(5); CHECK(one_scene(1));
  traced.clear(), tops = 0, at<uint64_t>(scene, 0x520) -= 5;
  for (Mesh& m : meshes) m.step -= 5;
  config("stereo.mode", "sbs"), updates(5); CHECK(one_scene(2));
  in_world = false, updates(3), in_world = true, updates(1); CHECK(one_scene(2));
  // An update whose first render builds nothing: the second does it.
  fresh(), first_builds = 0, updates(5); CHECK(scene_fault.empty() && tops == 5 && at<uint64_t>(scene, 0x520) == 5);
  first_builds = 1, updates(5); CHECK(scene_fault.empty() && tops == 10);
  // Two builds in one update after all: no 3D with ray tracing until the option is set again.
  with(rt), builds = 2, updates(1), builds = 1, worlds = 0, said.clear(), updates(2);
  CHECK(worlds == 2 && said.find("its scene was built 2 times in one update") != std::string::npos);
  config("stereo.ray_tracing", "1"), with(rt); CHECK(both() && said.empty());
  // Ray Reconstruction with it; the shared denoiser, clusters and path tracing are refused.
  rt.rr = true, with(rt); CHECK(both() && said.empty());
  rt.denoiser = 1, with(rt); CHECK(both());
  rt.rr = false, refused(rt, "no 3D: ray tracing is on, with a denoiser", "ray tracing 1");
  rt.denoiser = 0, caps[0xaf] = 1, refused(rt, "no 3D: ray tracing is on, with NVIDIA's cluster", "ray tracing 1");
  config("stereo.ray_clusters", "1"), with(rt); CHECK(both());
  caps[0xaf] = 0;
  Settings pt = rt;
  pt.pt = 1, refused(pt, "no 3D: path tracing is on: turn it off", "path tracing 1 (setting 1)");
  // Path tracing has an option of its own, and wants Ray Reconstruction; each option speaks for its own kind.
  config("stereo.path_tracing", "1"), refused(pt, "no 3D: path tracing is on without Ray Reconstruction", "path tracing 1 (setting 1)");
  pt.rr = true, fresh(), with(pt); CHECK(both() && said.empty() && scene_fault.empty() && tops == 12);
  mixed = 0, updates(5); CHECK(!mixed && hists == 8);
  for (uintptr_t mode : {0x38a493e, 0x38a494a, 0x3792c90})
    var<uint8_t>(mode) = 1, refused(pt, "no 3D: path tracing is on, in a mode that keeps", "path tracing 1 (setting 1)"), var<uint8_t>(mode) = 0;
  config("stereo.ray_tracing", "0"), with(pt), mixed = 0, updates(5); CHECK(worlds == 30 && !mixed && hists == 8 && scene_fault.empty());
  refused(rt, "no 3D: ray tracing is on: turn it off", "ray tracing 1");
  config("stereo.path_tracing", "0"), config("stereo.ray_tracing", "1");
  config("stereo.ray_tracing", "0"), refused(rt, "no 3D: ray tracing is on: turn it off", "ray tracing 1");
  fresh(), with(r18);
  CHECK(both() && !tops);

  // Half width per eye. Whatever is on, the HUD, the shape reads and the end of the frame fit the picture and the back buffer.
  auto widths = [&](int output, int render, int screen) {
    bool ok = var<int>(0x3ae46b8) == output && var<int>(0x3ae46a0) == render && var<int>(0x3ae4680) == screen && !hud_faults && !end_faults && !taken;
    for (int i = 0; i < 3; i++) ok &= shape_w(i) == screen;
    ok &= int(graph[0]) == render && int(graph[2]) == output && int(graph[4]) == output && page_w == screen && !wide_end;
    if (!ok) printf("  %d %d %d; %d %d; %d %d %d; %d %d %d\n", var<int>(0x3ae46b8), var<int>(0x3ae46a0), var<int>(0x3ae4680), hud_faults, end_faults, shape_w(0), shape_w(1), shape_w(2), graph[0], graph[2], taken);
    return ok;
  };
  CHECK(widths(1920, 1280, 1920) && sizes == g_sizes);  // not wanted: nothing hooked
  config("stereo.half_width", "1"), graph_restarts = resized = 0;
  updates(1); CHECK(widths(960, 640, 1920) && shown.w == 1920 && shown.what[0] != shown.what[1]);
  updates(5); CHECK(widths(960, 640, 1920) && graph_restarts == 1 && !resized);
  worlds = composed = 0, eyes.clear(), updates(10); CHECK(both() && said.find("half width: on: output 960x1080, render 640x720, screen 1920") != std::string::npos);
  config("stereo.half_width", "0"), updates(3); CHECK(widths(1920, 1280, 1920) && graph_restarts == 2);
  config("stereo.half_width", "1"), updates(3); CHECK(widths(960, 640, 1920) && graph_restarts == 3);
  in_world = false, updates(3); CHECK(widths(960, 640, 1920));  // a menu
  in_world = true, updates(3); CHECK(widths(960, 640, 1920) && graph_restarts == 3);
  // The game's own changes: settings applied again, another size, the window.
  apply(ri, block(r18).data(), 5), updates(3); CHECK(widths(960, 640, 1920));
  Settings big = r18;
  big.w = 2560, apply(ri, block(big).data(), 5), updates(3); CHECK(widths(1280, 854, 2560) && resized == 1);
  uint8_t list[2][0x20] = {};
  for (auto& e : list) at<int>(e, 0xc) = at<int>(e, 0x14) = 1920, at<int>(e, 0x10) = at<int>(e, 0x18) = 1080;
  window(nullptr, list[0], 2); CHECK(var<int>(0x3ae46b8) == 960 && var<int>(0x3ae4680) == 1920);
  apply(ri, block(r18).data(), 5), updates(3); CHECK(widths(960, 640, 1920));
  // 3D off, refused and on again: the full width with the game's own picture, one update after a refusal at the latest.
  config("stereo.mode", "off"), updates(1); CHECK(widths(1920, 1280, 1920) && shown.what[0] == shown.what[1]);
  config("stereo.mode", "sbs"), updates(3); CHECK(widths(960, 640, 1920));
  apply(ri, block(rt).data(), 5), updates(2); CHECK(widths(1920, 1280, 1920));
  with(r18); CHECK(both() && widths(960, 640, 1920));
  // With frame generation: depth and motion as wide as the picture, the one without HUD as the back buffer, a half for each eye.
  config("stereo.frame_gen", "1"), with(fg);
  CHECK(both() && generated() && widths(960, 640, 1920) && sl[1].tags[2].d3d->w == 1920 && sl[1].tags[0].d3d->w == 960 && sl[2].tags[1].d3d->w == 960 && copies_alive == 9);
  config("stereo.half_width", "0"), updates(3); CHECK(generated() && widths(1920, 1280, 1920) && sl[2].tags[0].d3d->w == 1920);
  config("stereo.half_width", "1"), updates(3); CHECK(generated() && widths(960, 640, 1920));
  // And with path tracing: each eye its own histories, none of another size.
  pt.dlss_fg = 1, config("stereo.path_tracing", "1"), fresh(), with(pt), mixed = 0, updates(5);
  CHECK(!mixed && hists == 8 && scene_fault.empty() && generated() && widths(960, 640, 1920));
  config("stereo.path_tracing", "0"), config("stereo.frame_gen", "0"), config("stereo.half_width", "0"), with(r18);
  CHECK(both() && widths(1920, 1280, 1920));

  // Blurred panels of the HUD: each eye sees its own picture through them, also while the page isn't painted, and what else is on
  // the page is the same for both.
  auto right = [&](int n) { panel_faults = widget_faults = hud_faults = 0, updates(n); return !panel_faults && !widget_faults && !hud_faults; };
  auto cost = [&] { executes = 0, updates(1); return executes; };
  CHECK(right(3) && !cost() && !taken && !unders);
  widget = 5, panel = true; CHECK(cost() == 4);  // two views, two calls each: seen, and drawn once
  config("stereo.ui_panels", "0"), panel_faults = 0, updates(2); CHECK(panel_faults == 4 && !widget_faults && !taken);  // the fault
  config("stereo.ui_panels", "1"), updates(1);
  CHECK(right(5) && cost() == 8 && taken == 3 && unders);
  widget = 6; CHECK(right(2));
  repaint = false; CHECK(right(4) && !cost());
  repaint = true, widget = 7; CHECK(right(2) && taken == 3);
  config("stereo.half_width", "1"), updates(1); CHECK(right(4) && taken == 3 && var<int>(0x3ae46b8) == 960);
  config("stereo.half_width", "0"), updates(1); CHECK(right(4) && taken == 3);
  big.w = 2560, apply(ri, block(big).data(), 5), updates(2); CHECK(right(3) && taken == 3);
  apply(ri, block(r18).data(), 5), updates(2); CHECK(right(3) && taken == 3);
  config("stereo.mode", "off"), updates(1); CHECK(right(3) && !taken && cost() == 4);
  config("stereo.mode", "sbs"), updates(3); CHECK(right(3) && taken == 3);
  // The panel goes: soon nothing runs twice. While the page isn't painted, nothing is counted.
  panel = false, widget = 8; CHECK(right(3) && cost() == 4 && taken == 3);
  repaint = false, updates(700); CHECK(taken == 3);
  repaint = true, updates(700); CHECK(!taken && right(3) && cost() == 2);
  widget = 0;

  // The pause menu's background: the pair that was up when the game took it, each eye its own, until the menu closes.
  uint8_t &asked = at<uint8_t>(ri, 0x428), &show = at<uint8_t>(ri, 0x429);
  auto same = [] { return shown.what[0] == shown.what[1]; };
  D3d paused;
  auto pause = [&] { asked = show = 1, updates(1), paused = shown, in_world = false; };
  auto still = [&](int n) {  // every update shows the kept pair
    bool ok = paused.what[0] != paused.what[1];
    while (n--) updates(1), ok &= shown.what[0] == paused.what[0] && shown.what[1] == paused.what[1];
    return ok;
  };
  auto flat = [&] { updates(1); return shown.what[0] == paused.what[0] && same(); };  // the game's background for both
  auto back = [&] { show = 0, in_world = true, updates(3); return !same() && shown.what[0] != paused.what[0] && !taken; };
  CHECK(!taken);
  config("stereo.ui_pause", "0"), pause(); CHECK(flat() && !taken && back());  // the fault
  config("stereo.ui_pause", "1"), told.clear(), pause(); CHECK(still(5) && taken == 1 && !hud_faults && told.empty());
  CHECK(back());
  // HDR: as bright as the game's, also when the player sets the menu's brightness there.
  var<uint8_t>(0x38a48d2) = 1, var<float>(0x375016c) = 2.5f, var<float>(0x375578c) = 2;
  pause(); CHECK(still(2));
  var<float>(0x375578c) = 3; CHECK(still(2) && !gain_faults);
  in_world = true; CHECK(still(1) && !gain_faults && back());
  var<uint8_t>(0x38a48d2) = 0;
  // The panels of the menu blur it: each eye its own.
  widget = 5, panel = true, updates(3), pause(), panel_faults = widget_faults = 0; CHECK(still(5) && !panel_faults && !widget_faults && taken == 4);
  panel = false, show = 0, in_world = true, updates(700), widget = 0; CHECK(!taken);
  // The world still renders behind the menu: the right eye doesn't see it either.
  pause(), in_world = true; CHECK(still(3));
  config("stereo.ui_pause", "0"), updates(1); CHECK(shown.what[1] != paused.what[1] && !taken);
  config("stereo.ui_pause", "1"); CHECK(flat());  // on again: from the next pause on
  CHECK(back());
  // Off and on in the menu; 3D off and on.
  pause(), config("stereo.ui_pause", "0"); CHECK(flat() && !taken);
  config("stereo.ui_pause", "1"); CHECK(flat() && back());
  pause(), config("stereo.mode", "off"); CHECK(flat() && !taken);
  config("stereo.mode", "sbs"); CHECK(flat() && back());
  // Taken without a pair: one picture for both, nothing of the last pause.
  pause(); CHECK(still(2));
  asked = 1, updates(1); CHECK(same() && !taken);
  updates(2); CHECK(same() && back());
  // The menu goes without a world (a load), and a background comes up that nobody asked for: the old one is gone.
  pause(), show = 0, updates(2); CHECK(!taken && same() && shown.what[0] == blank);
  show = 1, updates(2); CHECK(same() && !taken && shown.what[0] != paused.what[0] && back());
  // The game takes another texture for its own: ours is of another moment.
  pause(), delete std::exchange(at<Copy*>(ri, 0x430), new Copy{new D3d{1920, 1080, {7, 7}}, 1920, 1080, {}}), updates(1);
  CHECK(same() && shown.what[0] == 7 && !taken && back());
  // Another size, and another DLSS mode, chosen in the menu.
  pause(), apply(ri, block(big).data(), 5), updates(1); CHECK(same() && !taken);
  apply(ri, block(r18).data(), 5), updates(1); CHECK(same() && back());
  auto quality = block(r18);
  at<int>(quality.data(), 0xa8) = 960, at<int>(quality.data(), 0xac) = 540;
  pause(), apply(ri, quality.data(), 5); CHECK(flat() && !taken);
  apply(ri, block(r18).data(), 5); CHECK(flat() && back());
  config("stereo.half_width", "1"), updates(3), hud_faults = 0, pause(); CHECK(still(5) && taken == 1 && !hud_faults && var<int>(0x3ae46b8) == 960);
  CHECK(back());
  config("stereo.half_width", "0"), updates(3), hud_faults = 0; CHECK(!taken && !same());

  // Elements that stand for a place in the world lie at its depth in each eye, the rest of the page at the screen. A page of six: a line
  // at the lower edge, an icon on evidence 0.5 m away, a letter of a hint, the box of the evidence's text, a letter in it, the circle.
  static uint8_t page_size[0x50];
  at<int>(page_size, 0x40) = 1920, at<int>(page_size, 0x44) = 1080, var<void*>(0x38a4ac8) = page_size;
  at<int>(ui_view, 0x170) = 1920, at<int>(ui_view, 0x174) = 1080;
  placed = {{100, 20, -4.5f}, {100.1f, 20.02f, -4.5f}};  // in the middle; and at 0.65, 0.446
  overlap::depth_picture = {32, 80, std::vector<float>(32 * 80, 0.8f), 1};
  const double ex = 0.65 * 1920, ey = 0.446 * 1080;
  const Rect line{300, 1030, 700, 1050}, icon{ex - 16, ey - 16, ex + 16, ey + 16}, hint{1700, 1000, 1712, 1018}, text{ex + 50, ey - 60, ex + 350, ey + 60}, letter{ex + 70, ey - 40, ex + 80, ey - 24},
      circle{600 - 30, 700 - 30, 600 + 30, 700 + 30};
  rects = {line, icon, hint, text, letter, circle};
  auto shift = [](int eye, double z) { return -0.5 * 1.5 * (eye ? 0.0325 : -0.0325) * (1.01 / z - 0.25) * 1920; };  // texels
  // Every rectangle where it belongs in both eyes: z[i] its depth, 0: at the screen.
  auto lie = [&](std::vector<double> z) {
    bool ok = true;
    for (int eye = 0; eye < 2; eye++) {
      ok &= seen[eye].size() == rects.size();
      for (const Landed& l : seen[eye]) {
        const double want = rects[size_t(l.rect)].x0 + (z[size_t(l.rect)] > 0 ? shift(eye, z[size_t(l.rect)]) : 0);
        const bool good = std::fabs(l.x0 * 1920 - want) < 0.6 && std::fabs(l.y0 * 1080 - rects[size_t(l.rect)].y0) < 0.1 && l.cut0 <= l.x0 * 1920 + 0.6;
        if (!good) printf("  eye %d rectangle %d: at %.1f, wanted %.1f, cut from %.1f\n", eye, l.rect, l.x0 * 1920, want, l.cut0);
        ok &= good;
      }
    }
    return ok;
  };
  hud_faults = 0;
  config("stereo.mode", "sbs"), config("stereo.ui_markers", "0"), config("stereo.ui_circle", "0"), updates(3);
  CHECK(lie({0, 0, 0, 0, 0, 0}) && !taken && !overlap::every_pair);  // the fault: everything at the screen
  config("stereo.ui_markers", "1"), updates(3);
  CHECK(lie({0, 0.5, 0, 0, 0, 0}) && taken == 1 && !hud_faults);
  all_added = all_painted = 0, updates(5);
  CHECK(all_added == 5 && all_painted == 5 && overlap::every_pair);
  cursor_at[0] = 600 / 1920.f, cursor_at[1] = 700 / 1080.f;
  CHECK((updates(2), lie({0, 0.5, 0, 0, 0, 0})));
  config("stereo.ui_circle", "1"), updates(3);
  CHECK(lie({0, 0.5, 0, 0, 0, 0.8}));
  for (float& z : overlap::depth_picture.z) z = 0.6f;
  for (int i = 0; i < 30; i++) updates(1), Sleep(15);
  CHECK(lie({0, 0.5, 0, 0, 0, 0.6}));
  // The evidence's text comes out: all of it at the evidence's depth, at once. The hint stays.
  text_place[0] = 100.1f, text_place[1] = 20.02f, text_place[2] = -4.5f;
  text_out = true, updates(1);
  CHECK(lie({0, 0.5, 0, 0.5, 0.5, 0.6}));
  // It blurs the picture behind it: each eye its own, from where the box lies in that eye.
  blurred = 3, updates(3);
  auto behind_text = [&](int eye) {
    for (const Landed& l : seen[eye])
      if (l.rect == 3) return std::pair{l.what, l.dx};
    return std::pair{0, 0};
  };
  updates(2);
  CHECK(lie({0, 0.5, 0, 0.5, 0.5, 0.6}) && behind_text(0).first != behind_text(1).first);
  for (int eye : {0, 1}) CHECK(std::abs(behind_text(eye).second + shift(eye, 0.5)) < 1.01);
  text_out = false, blurred = -1, Sleep(300), updates(3);
  CHECK(lie({0, 0.5, 0, 0, 0, 0.6}) && !hud_faults);
  // No pair (a menu): the page is flat again, though places are still projected.
  in_world = false, updates(2);
  CHECK(lie({0, 0, 0, 0, 0, 0}) && !taken);
  in_world = true, updates(2);
  CHECK(lie({0, 0.5, 0, 0, 0, 0.6}));
  // The icon goes: after a second nothing runs twice.
  rects = {line, hint}, cursor_at[0] = -1, placed.clear(), updates(3);
  CHECK(lie({0, 0}) && taken);
  Sleep(1100), updates(700), all_added = 0, updates(3);
  CHECK(lie({0, 0}) && !taken && !all_added);
  rects.clear(), updates(2);
  CHECK(!taken && said.find("not possible") == std::string::npos);
  // A page with more than one sample: as before, one picture for both.
  panel = true, samples = 4, updates(3); CHECK(!taken && cost() == 4 && said.find("more than one sample") != std::string::npos);
  panel = false, samples = 1, widget = 0;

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
