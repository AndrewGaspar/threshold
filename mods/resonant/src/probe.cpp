#include "probe.h"

#include <windows.h>
// after windows.h
#include <d3d12.h>
#include <dxgi1_4.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <utility>
#include <vector>

#include "core/config.h"
#include "core/hook.h"
#include "core/log.h"
#include "core/present.h"
#include "game.h"
#include "record.h"

namespace aberrant {
namespace {

using namespace th;

std::atomic<bool> g_on{false}, g_watch{false}, g_hooked{false}, g_ask{false};  // g_watch: the pictures only
std::mutex g_parts_mu;
Parts g_parts;

// (handle, value): one shader constant for the draws that follow, from any thread.
constexpr Target kSetConstant{"set constant", 0x1da3c10, "48 89 6c 24 10 48 89 74 24 18 57 48 83 ec 20 48 63 c1 48 8b f2 48 03 c0 48 8d 0d"};
// (program, {name, length}): the part of a shader file a pass is drawn with. (Finding the program itself is
// 0x31cbd50, which MinHook can't hook: a VEX instruction too early.)
constexpr Target kFindPart{"find shader part", 0x31dfed0, "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 57 48 83 ec 10 48 8b 41 50 8b 49 58"};
// (self, size, ?, target, bool, settings): draws the UI's views over the picture.
constexpr Target kComposite{"draw UI views", 0x353e3c0, "48 8b c4 48 89 58 08 4c 89 48 20 48 89 50 10 55 56 57 41 54 41 55 41 56 41 57 48 8d 6c 24 90"};
constexpr uintptr_t kConstants = 0x5ed7d10;  // {i32 offset, ?, i32 size, ?} by handle
constexpr uintptr_t kNames = 0x5fdf600;      // the engine's strings, 0x88 each, by handle
constexpr uintptr_t kNameCount = 0x5cf98e0;  // i32
constexpr uintptr_t kData = 0x5ca7000, kDataEnd = 0x62af944;  // .data
constexpr size_t kProgramName = 0x68;
constexpr size_t kSelfBytes = 0x700;
constexpr int kMaxHandle = 0x2000;

// --- what each render of a pair did, while it is recorded -----------------------------------------------------
struct Constant {
  uint32_t n[2];
  uint64_t all[2];  // hash of every value, in order
  uint8_t last[2][16];
};
std::atomic<int> g_eye{0};  // recording this render; 0: nothing
std::mutex g_mu;            // the two below
std::vector<Constant> g_const;
std::map<std::string, std::pair<int, int>> g_did;  // shaders and UI views: times in render 1, 2
std::vector<uint8_t> g_before[2];                  // .data and the renderer, before each render
bool g_recording = false, g_baseline = false;

bool peek(const void* from, void* to, size_t n) {
  SIZE_T got = 0;
  return from && ReadProcessMemory(GetCurrentProcess(), from, to, n, &got) && got == n;
}
void did(const std::string& what) {
  const int eye = g_eye;
  if (!eye) return;
  std::lock_guard lk(g_mu);
  auto& [a, b] = g_did[what];
  ++(eye == 1 ? a : b);
}
struct Text {
  const char* p;
  size_t n;
  std::string str() const { return p ? std::string(p, std::min<size_t>(n, 80)) : ""; }
};

void (*o_set)(int, const void*, uint64_t);
void hk_set(int handle, const void* value, uint64_t c) {
  const int eye = g_eye;
  if (eye && value && handle >= 0 && handle < kMaxHandle && global<int32_t>(kConstants + size_t(handle) * 0x10) >= 0) {
    const size_t size = size_t(std::clamp(global<int32_t>(kConstants + size_t(handle) * 0x10 + 8), 0, 0x400));
    const auto* v = static_cast<const uint8_t*>(value);
    std::lock_guard lk(g_mu);
    Constant& k = g_const[size_t(handle)];
    k.n[eye - 1]++;
    uint64_t h = k.all[eye - 1];
    for (size_t i = 0; i < size; i++) h = (h ^ v[i]) * 0x100000001b3;
    k.all[eye - 1] = h;
    memcpy(k.last[eye - 1], v, std::min<size_t>(size, 16));
  }
  o_set(handle, value, c);
}
// The engine's string at `at`: {u8 x3 + 1 sizes, u32 length, the text or a pointer to it}.
std::string string_at(const void* at) {
  uint8_t s[16];
  char t[96] = {};
  if (!peek(at, s, sizeof s)) return "";
  uint32_t cap, len;
  memcpy(&cap, s, 4), memcpy(&len, s + 4, 4);
  const uint32_t top = cap >> 24, inside = top < 0x80 ? top * 8 : top * 0x100 - 0x7c00;
  const void* p = static_cast<const uint8_t*>(at) + 8;
  if (inside < (cap & 0xffffff) * 8) memcpy(&p, s + 8, 8);
  return peek(p, t, std::min(len, 95u)) ? t : "";
}
void* (*o_part)(void*, const Text*);
void* hk_part(void* program, const Text* name) {
  if (g_eye) did("shader " + string_at(static_cast<uint8_t*>(program) + kProgramName) + " " + name->str());
  return o_part(program, name);
}
// The views are in a std::map: nodes {left, parent, right, colour, end mark at +0x19}.
void walk(const uint8_t* node, int& budget) {
  uint8_t b[0xa0];
  if (budget-- <= 0 || !peek(node, b, sizeof b) || b[0x19]) return;
  const uint8_t *left, *right;
  memcpy(&left, b, 8), memcpy(&right, b + 0x10, 8);
  walk(left, budget);
  uint32_t key, type;
  uint64_t texture;
  memcpy(&key, b + 0x20, 4), memcpy(&type, b + 0x8c, 4), memcpy(&texture, b + 0x98, 8);
  char s[120];
  snprintf(s, sizeof s, "UI view %#x: visible %d, type %u, texture %#llx", key, b[0x38], type, (unsigned long long)texture);
  did(s);
  walk(right, budget);
}
void (*o_composite)(void*, void*, void*, void*, uint64_t, void*);
void hk_composite(void* self, void* size, void* c, void* target, uint64_t e, void* settings) {
  if (g_eye) {
    did("UI drawn");
    const uint8_t *map, *head, *root;
    uint8_t s[12];
    int budget = 200;
    if (peek(static_cast<uint8_t*>(self) + 0x20, &map, 8) && peek(map, &head, 8)) {
      // `head` is the first node; go up to the end mark, whose parent is the root.
      const uint8_t* at = head;
      uint8_t n[0x20];
      for (int i = 0; i < 64 && peek(at, n, sizeof n) && !n[0x19]; i++) memcpy(&at, n + 8, 8);
      if (peek(at, n, sizeof n) && n[0x19]) memcpy(&root, n + 8, 8), walk(root, budget);
    }
    if (peek(static_cast<uint8_t*>(settings) + 0xc8, s, sizeof s)) {
      int32_t lut;
      float f[2];
      memcpy(&lut, s, 4), memcpy(f, s + 4, 8);
      char t[100];
      snprintf(t, sizeof t, "UI filter %d, %g %g", lut, f[0], f[1]);
      did(t);
    }
  }
  o_composite(self, size, c, target, e, settings);
}

std::string name_of(int handle) {
  std::string s;
  if (handle > 0 && handle < global<int32_t>(kNameCount))
    s = string_at(reinterpret_cast<const void*>(game_image().at(kNames + size_t(handle) * 0x88)));
  return s.empty() ? std::to_string(handle) : s;
}

// --- which pairs, and what is worth a line ------------------------------------------------------------------------
// Baseline: what differs between the eyes anyway, from one pair in 64 while nothing happens. A window is the pairs from
// a trigger on; there, what isn't in the baseline gets a line.
constexpr int kWindow = 60, kMaxWindow = 600, kLines = 250;
uint64_t g_pair = 0, g_window_from = 0;
int g_left = 0, g_lines = 0, g_baselines = 0;
std::atomic<uint32_t> g_windows{0};
std::set<std::string> g_usual;              // shaders, views
std::vector<uint8_t> g_usual_const, g_usual_data;  // by handle; by 4 bytes
std::map<std::string, int> g_said;
std::map<int, uint64_t> g_watched;  // constants that look like a fade: the last value logged

bool line(const std::string& key, int most) { return g_said[key]++ < most && ++g_lines <= kLines; }

std::string floats(const uint8_t* v) {
  float f[4];
  memcpy(f, v, sizeof f);
  char b[100];
  snprintf(b, sizeof b, "%.4g %.4g %.4g %.4g", f[0], f[1], f[2], f[3]);
  return b;
}
bool like_a_fade(const std::string& n) {
  std::string s = n;
  for (char& c : s) c = char(tolower(c));
  for (const char* w : {"fade", "black", "exposure", "overlay", "bright", "tint", "vignette"})
    if (s.find(w) != std::string::npos) return true;
  return false;
}

void compare() {
  const unsigned long long p = g_pair;
  std::lock_guard lk(g_mu);
  for (int h = 0; h < kMaxHandle; h++) {
    const Constant& k = g_const[size_t(h)];
    if (!k.n[0] && !k.n[1]) continue;
    const bool differs = k.n[0] != k.n[1] || k.all[0] != k.all[1];
    if (g_baseline) g_usual_const[size_t(h)] |= differs;
    else {
      const std::string name = name_of(h);
      if (differs && !g_usual_const[size_t(h)] && line("c" + std::to_string(h), 3))
        TH_LOG("probe: %llu: constant %s: %u and %u times, last %s | %s", p, name.c_str(), k.n[0], k.n[1], floats(k.last[0]).c_str(),
               floats(k.last[1]).c_str());
      if (like_a_fade(name)) {
        const uint64_t v = k.all[0] * 31 + k.all[1];
        auto [it, fresh] = g_watched.try_emplace(h, v);
        if ((fresh || it->second != v) && line("w" + std::to_string(h), 6))
          TH_LOG("probe: %llu: %s is now %s | %s", p, name.c_str(), floats(k.last[0]).c_str(), floats(k.last[1]).c_str());
        it->second = v;
      }
    }
  }
  for (const auto& [what, n] : g_did) {
    if (g_baseline) {
      if (n.first != n.second) g_usual.insert(what);
    } else if (n.first != n.second && !g_usual.count(what) && line(what, 3)) {
      TH_LOG("probe: %llu: %s: %d and %d times", p, what.c_str(), n.first, n.second);
    } else if (what.starts_with("UI ") && line("=" + what, 1)) {
      TH_LOG("probe: %llu: %s, in both", p, what.c_str());
    }
  }
  if (g_before[0].size() != g_before[1].size()) return;
  const size_t n = g_before[0].size(), data = kDataEnd - kData;
  g_usual_data.resize(n / 4);
  for (size_t at = 0; at + 64 <= n; at += 64) {
    if (!memcmp(&g_before[0][at], &g_before[1][at], 64)) continue;
    for (size_t i = at; i < at + 64; i += 4) {
      uint32_t a, b;
      memcpy(&a, &g_before[0][i], 4), memcpy(&b, &g_before[1][i], 4);
      if (a == b) continue;
      if (g_baseline) g_usual_data[i / 4] = 1;
      else if (!g_usual_data[i / 4] && line("d" + std::to_string(i), 1))
        TH_LOG("probe: %llu: %s+%#zx was %#x for the first eye, %#x for the second", p, i < data ? "exe" : "renderer",
               i < data ? i + kData : i - data, a, b);
    }
  }
}

// --- the picture itself: a few rows of the back buffer, read back without waiting ------------------------------------
constexpr int kSlots = 8, kRows = 9, kStep = 8;
std::atomic<uint32_t> g_band{1000};  // [debug] rows = FROM-TO, thousandths of the height that the rows are spread over: FROM << 16 | TO
uint32_t row_at(int i, uint32_t height) {
  const uint32_t band = g_band, from = band >> 16, to = band & 0xffff;
  return uint32_t(uint64_t(height) * (2 * kRows * from + (2 * i + 1) * (to - from)) / (2 * kRows * 1000));
}
struct Slot {
  ID3D12CommandAllocator* alloc = nullptr;
  ID3D12GraphicsCommandList* list = nullptr;
  uint64_t fence = 0, pair = 0;
  double ms = 0;
} g_slots[kSlots];
ID3D12Device* g_dev = nullptr;
ID3D12Fence* g_fence = nullptr;
ID3D12Resource* g_buf = nullptr;
const uint8_t* g_map = nullptr;
uint32_t g_width = 0, g_pitch = 0;
DXGI_FORMAT g_format{};
uint64_t g_last = 0, g_next = 1;  // fence values: the last one given out, the next one to look at
std::atomic<uint32_t> g_pictures{0}, g_missed{0};
bool g_failed = false;

struct Spell {
  uint64_t from, to;
  double ms;
  int state, pictures;
};
std::mutex g_spell_mu;
std::vector<Spell> g_spells;  // when the halves weren't both lit alike
const char* const kStates[] = {"alike", "both black", "LEFT BLACK", "RIGHT BLACK", "left darker", "right darker"};

double now_ms() {
  LARGE_INTEGER f, t;
  QueryPerformanceFrequency(&f), QueryPerformanceCounter(&t);
  return double(t.QuadPart) * 1000 / double(f.QuadPart);
}
// The brightest channel of a pixel, 0 to 1 as stored (sRGB, or PQ in HDR).
float value(const uint8_t* p) {
  if (g_format == DXGI_FORMAT_R16G16B16A16_FLOAT) {
    uint16_t h[3];
    memcpy(h, p, sizeof h);
    const int most = std::max({h[0] & 0x7fff, h[1] & 0x7fff, h[2] & 0x7fff}), e = most >> 10;
    return e ? std::ldexp(float((most & 1023) + 1024), e - 25) : std::ldexp(float(most), -24);
  }
  if (g_format == DXGI_FORMAT_R10G10B10A2_UNORM) {
    uint32_t v;
    memcpy(&v, p, 4);
    return float(std::max({v & 1023, v >> 10 & 1023, v >> 20 & 1023})) / 1023;
  }
  return float(std::max({p[0], p[1], p[2]})) / 255;
}
void picture(const Slot& s, float l, float r, float lmax, float rmax) {
  g_pictures++;
  static int state = 0, count = 0;
  static double since = 0;
  static uint64_t from = 0;
  constexpr float kBlack = 2.5f / 255;
  const bool bl = lmax < kBlack, br = rmax < kBlack;
  const int now = bl && br ? 1 : bl ? 2 : br ? 3 : l < r * .7f - .004f ? 4 : r < l * .7f - .004f ? 5 : 0;
  if (now != state) {
    TH_LOG("picture: pair %llu: %s after %d pictures, %.0f ms of %s (mean %.4f | %.4f)", (unsigned long long)s.pair, kStates[now], count,
           s.ms - since, kStates[state], l, r);
    if (state) {
      std::lock_guard lk(g_spell_mu);
      if (g_spells.size() < 64) g_spells.push_back({from, s.pair, s.ms - since, state, count});
    }
    state = now, count = 0, since = s.ms, from = s.pair;
    if (now) g_ask = true;  // look at the pairs from here on
  }
  count++;
  // The course of a fade: every picture in a window whose brightness moved.
  static float was_l = -1, was_r = -1;
  static int said = 0;
  static uint32_t window = 0;
  if (window != g_windows) window = g_windows, said = 0;
  if (s.pair >= g_window_from && g_window_from && said < 200 &&
      (std::fabs(l - was_l) > .01f + was_l * .1f || std::fabs(r - was_r) > .01f + was_r * .1f)) {
    said++, was_l = l, was_r = r;
    TH_LOG("picture: pair %llu: %.4f | %.4f", (unsigned long long)s.pair, l, r);
  }
}
void read_pictures() {
  if (!g_buf) return;
  const uint64_t done = g_fence->GetCompletedValue();
  for (; g_next <= std::min(done, g_last); g_next++)
    for (int i = 0; i < kSlots; i++) {
      Slot& s = g_slots[i];
      if (s.fence != g_next) continue;
      double sum[2]{};
      float most[2]{};
      const uint32_t texel = g_format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4;
      int n = 0;
      for (int row = 0; row < kRows; row++)
        for (uint32_t x = kStep / 2; x < g_width / 2; x += kStep, n++)
          for (int half = 0; half < 2; half++) {
            const float v = value(g_map + size_t(g_pitch) * size_t(i * kRows + row) + (x + uint32_t(half) * (g_width / 2)) * texel);
            sum[half] += v, most[half] = std::max(most[half], v);
          }
      s.fence = 0;
      record_picture({s.pair, s.ms, g_width, kRows, texel, g_pitch, uint32_t(g_format), g_map + size_t(g_pitch) * size_t(i * kRows)});
      picture(s, float(sum[0] / n), float(sum[1] / n), most[0], most[1]);
    }
}
bool make(ID3D12CommandQueue* queue) {
  if (g_dev) return true;
  if (g_failed) return false;
  g_failed = true;
  if (FAILED(queue->GetDevice(__uuidof(ID3D12Device), (void**)&g_dev))) return g_dev = nullptr, false;
  bool ok = SUCCEEDED(g_dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&g_fence));
  for (Slot& s : g_slots)
    ok = ok && SUCCEEDED(g_dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), (void**)&s.alloc)) &&
         SUCCEEDED(g_dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, s.alloc, nullptr, __uuidof(ID3D12GraphicsCommandList),
                                            (void**)&s.list)) &&
         SUCCEEDED(s.list->Close());
  if (!ok) return g_dev = nullptr, false;
  g_failed = false;
  return true;
}
bool request(IDXGISwapChain* sc) {
  auto* queue = static_cast<ID3D12CommandQueue*>(present_queue(sc));
  if (!queue || !make(queue)) return false;
  IDXGISwapChain3* sc3 = nullptr;
  if (FAILED(sc->QueryInterface(__uuidof(IDXGISwapChain3), (void**)&sc3))) return false;
  ID3D12Resource* r = nullptr;
  const HRESULT hr = sc->GetBuffer(sc3->GetCurrentBackBufferIndex(), __uuidof(ID3D12Resource), (void**)&r);
  sc3->Release();
  if (FAILED(hr)) return false;
  const D3D12_RESOURCE_DESC d = r->GetDesc();
  const uint32_t w = uint32_t(d.Width), texel = d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT ? 8 : 4;
  bool ok = d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT || d.Format == DXGI_FORMAT_R10G10B10A2_UNORM || d.Format == DXGI_FORMAT_R8G8B8A8_UNORM ||
            d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || d.Format == DXGI_FORMAT_B8G8R8A8_UNORM || d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
  if (ok && (w != g_width || d.Format != g_format)) {
    ok = g_fence->GetCompletedValue() >= g_last;
    if (ok) {
      if (g_buf) g_buf->Release(), g_buf = nullptr;
      for (Slot& s : g_slots) s.fence = 0;
      g_next = g_last + 1;
      g_pitch = (w * texel + 511) & ~511u;
      D3D12_HEAP_PROPERTIES hp{};
      hp.Type = D3D12_HEAP_TYPE_READBACK;
      D3D12_RESOURCE_DESC b{};
      b.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
      b.Width = uint64_t(g_pitch) * kRows * kSlots;
      b.Height = b.DepthOrArraySize = b.MipLevels = 1, b.SampleDesc.Count = 1, b.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
      void* map = nullptr;
      ok = SUCCEEDED(g_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &b, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                    __uuidof(ID3D12Resource), (void**)&g_buf)) &&
           SUCCEEDED(g_buf->Map(0, nullptr, &map));
      if (!ok && g_buf) g_buf->Release(), g_buf = nullptr;
      g_map = static_cast<const uint8_t*>(map), g_width = ok ? w : 0, g_format = d.Format;
    }
  }
  Slot* s = nullptr;
  int at = 0;
  for (int i = 0; ok && i < kSlots && !s; i++)
    if (!g_slots[i].fence) s = &g_slots[i], at = i;
  ok = ok && s && SUCCEEDED(s->alloc->Reset()) && SUCCEEDED(s->list->Reset(s->alloc, nullptr));
  if (ok) {
    auto barrier = [&](D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
      D3D12_RESOURCE_BARRIER b{};
      b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
      s->list->ResourceBarrier(1, &b);
    };
    barrier(D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
    D3D12_TEXTURE_COPY_LOCATION from{}, to{};
    from.pResource = r, from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    to.pResource = g_buf, to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    to.PlacedFootprint.Footprint = {d.Format, w, 1, 1, g_pitch};
    for (int i = 0; i < kRows; i++) {
      const uint32_t y = row_at(i, d.Height);
      to.PlacedFootprint.Offset = uint64_t(g_pitch) * uint32_t(at * kRows + i);
      const D3D12_BOX box{0, y, 0, w, y + 1, 1};
      s->list->CopyTextureRegion(&to, 0, 0, 0, &from, &box);
    }
    barrier(D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
    ok = SUCCEEDED(s->list->Close());
    if (ok) {
      ID3D12CommandList* list = s->list;
      queue->ExecuteCommandLists(1, &list);
      queue->Signal(g_fence, ++g_last);
      s->fence = g_last, s->pair = g_pair, s->ms = now_ms();
    }
  }
  r->Release();
  return ok;
}

void snapshot(const void* self, std::vector<uint8_t>& to) {
  const size_t data = kDataEnd - kData;
  to.resize((data + kSelfBytes + 63) & ~size_t(63));
  memcpy(to.data(), reinterpret_cast<const void*>(game_image().at(kData)), data);
  if (!peek(self, to.data() + data, kSelfBytes)) memset(to.data() + data, 0, kSelfBytes);
}

}  // namespace

void probe_register() {
  cfg_listen("debug.", [](const std::string& id, const std::string& v) {
    const std::string k = id.substr(6);
    const bool on = v == "1" || v == "true" || v == "on";
    std::lock_guard lk(g_parts_mu);
    if (k == "probe") g_on = on;
    else if (k == "pictures") g_watch = on;
    else if (k == "rows") {
      unsigned from = 0, to = 0;
      const bool fine = sscanf(v.c_str(), "%u-%u", &from, &to) == 2 && from < to && to <= 1000;
      g_band = fine ? from << 16 | to : 1000;
    } else if (k == "look") g_ask = true;  // any new value: a window now
    else if (k == "ui_paint") g_parts.ui_paint = on;
    else if (k == "world_videos") g_parts.world_videos = on;
    else if (k == "hud_videos") g_parts.hud_videos = on;
    else if (k == "stores") g_parts.stores = on;
    else if (k == "shapes") g_parts.shapes = on;
    else if (k == "fx_batch") g_parts.fx_batch = on;
    else if (k == "own_kept") g_parts.own_kept = on;
    else if (k == "own_ssao") g_parts.own_ssao = on;
    else if (k == "own_view") g_parts.own_view = on;
    else if (k == "own_viewport") g_parts.own_viewport = on;
    else if (k == "hud") g_parts.hud = v == "1" ? 1 : v == "2" ? 2 : 3;
    else return;
    TH_LOG("probe: %s = %s", k.c_str(), v.c_str());
  });
}

Parts probe_parts() {
  std::lock_guard lk(g_parts_mu);
  return g_parts;
}

void probe_install() {
  if (!g_on) return;
  g_const.assign(kMaxHandle, {}), g_usual_const.assign(kMaxHandle, 0);
  const bool ok[] = {target_hook(kSetConstant, (void*)hk_set, (void**)&o_set), target_hook(kFindPart, (void*)hk_part, (void**)&o_part), target_hook(kComposite, (void*)hk_composite, (void**)&o_composite)};
  TH_LOG("probe: constants %d, shaders %d, UI %d", ok[0], ok[1], ok[2]);
  g_hooked = true;
}

void probe_begin(uint64_t pair, bool notable) {
  g_pair = pair;
  g_recording = false;
  if (!g_on || !g_hooked) return;
  const bool asked = g_ask.exchange(false);
  if (notable || asked) {
    if (!g_left) {
      g_windows++, g_window_from = pair, g_lines = 0;
      g_said.clear();
      TH_LOG("probe: window %u from pair %llu (%s), %d baselines", g_windows.load(), (unsigned long long)pair, notable ? "a cut or cinematic" : "asked for",
             g_baselines);
      static bool usual_said = false;
      if (!std::exchange(usual_said, true)) {
        int n = 0;
        for (const std::string& u : g_usual)
          if (n++ < 60) TH_LOG("probe: differs between the eyes anyway: %s", u.c_str());
        n = 0;
        for (int h = 0; h < kMaxHandle; h++)
          if (g_usual_const[size_t(h)] && n++ < 100) TH_LOG("probe: differs between the eyes anyway: constant %s", name_of(h).c_str());
      }
    }
    g_left = std::max(g_left, kWindow);
  }
  if (g_left) {
    if (!--g_left || pair - g_window_from >= uint64_t(kMaxWindow)) g_left = 0, TH_LOG("probe: window ends at pair %llu", (unsigned long long)pair);
    g_recording = true, g_baseline = false;
  } else if (pair % 64 == 0 && g_baselines < 1000) {
    g_recording = g_baseline = true, g_baselines++;
  }
  if (!g_recording) return;
  std::lock_guard lk(g_mu);
  std::fill(g_const.begin(), g_const.end(), Constant{});
  g_did.clear();
}

void probe_eye(const void* self, int eye) {
  g_eye = 0;
  if (!g_recording) return;
  if (eye) {
    snapshot(self, g_before[eye - 1]);
    g_eye = eye;
  } else {
    compare();
  }
}

void probe_present(IDXGISwapChain* sc) {
  if (!g_on && !g_watch) return;
  read_pictures();
  if (request(sc)) return;
  record_missed();
  if (!g_missed++) TH_LOG("probe: the picture can't be read");
}

std::string probe_json() {
  std::string s = "{\"on\":" + std::string(g_on ? "true" : "false") + ",\"windows\":" + std::to_string(g_windows) + ",\"pictures\":" +
                  std::to_string(g_pictures) + ",\"missed\":" + std::to_string(g_missed) + ",\"spells\":[";
  std::lock_guard lk(g_spell_mu);
  char b[160];
  for (const Spell& x : g_spells) {
    snprintf(b, sizeof b, "%s{\"pair\":%llu,\"to\":%llu,\"ms\":%.0f,\"pictures\":%d,\"what\":\"%s\"}", &x == g_spells.data() ? "" : ",",
             (unsigned long long)x.from, (unsigned long long)x.to, x.ms, x.pictures, kStates[x.state]);
    s += b;
  }
  return s + "],\"record\":" + record_json() + "}";
}

}  // namespace aberrant
