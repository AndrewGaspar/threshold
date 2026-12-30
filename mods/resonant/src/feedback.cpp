#include "feedback.h"

#include <windows.h>
// after windows.h
#include <d3d12.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "core/config.h"
#include "core/log.h"
#include "effects.h"
#include "game.h"
#include "textures.h"

namespace aberrant {
namespace {

using namespace th;

std::atomic<int> g_mode{2};
bool g_ok = false;
std::atomic<uint32_t> g_own{0}, g_own_mb{0}, g_marked{0}, g_halls{0}, g_shifted{0}, g_failed{0}, g_over{0};
std::atomic<const char*> g_why{""};
std::atomic<float> g_hiss_m{0};  // debug.hiss_mask: the Hiss' pattern lies this far away; 0: on the screen, as the game has it
std::atomic<uint32_t> g_hiss_draws{0}, g_hiss_made{0};

template <typename T>
T get(const void* p, size_t off) {
  T v;
  memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v);
  return v;
}

// --- what the update's commands say ----------------------------------------------------------------------
// A command that draws into a texture or depth buffer: its targets, the draws in it, and in each draw its parameters and view.
constexpr uintptr_t kCmdDraws = 0x5206438;
constexpr size_t kDrawsTexture = 0x290, kDrawsList = 0x90, kDrawsCount = 0x2a0, kDrawParams = 0x08, kDrawView = 0x38;
constexpr uint32_t kDrawsLimit = 64;
// Commands that draw objects of the world with an effect's shader in one of the picture's passes: their parameters.
constexpr uintptr_t kCmdObjects = 0x5206948, kCmdObject = 0x5206928;
constexpr size_t kObjectsParams = 0x110, kObjectParams = 0x90;
constexpr size_t kMainViews[] = {0x130, 0x134};  // in the resource table's object: handles of the picture's views
constexpr uint8_t kGfxPicture = 6;               // an engine texture, the picture among them; 7 is the same for depth
constexpr uint8_t kParamPointer = 0x0c;  // its value points to a pointer to the engine's texture resource
constexpr size_t kResourceD3d = 0x188;   // in that one: the d3d texture; nothing else of it is read
constexpr uint8_t kParamTexture = 0x0e, kParamPicture = 0x0f, kParamPictureDepth = 0x11;
constexpr uintptr_t kParamKinds = 0x5cd4ab0;  // u32 by name: 5 = the shader writes to it
constexpr size_t kGfxTexturePointer = 0x58;   // Texture* of a lasting one
constexpr Target kNameId{"number of a parameter's name", 0x2f98a20,  // (u32 out, {text, u64 length})
                         "48 89 5c 24 18 48 89 6c 24 20 57 48 83 ec 40 48 8b da 48 8b f9 c7 01 00 00 00 00 48 83 7a 08 00"};
constexpr Target kPoolDesc{"a graph texture's description", 0x31b57a0,  // (out: 0x2c bytes, table entry)
                           "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 48 89 7c 24 20 41 56 48 83 ec 20 48 63 42 1c 48 8b f2 48 8b f9 83 f8 3f"};

struct Param {
  uint32_t name;
  uint8_t type, pad[3];
  const void* value;
};
static_assert(sizeof(Param) == 16);
struct Params {
  const Param* p;
  uint64_t n;
  const Param* begin() const { return p; }
  const Param* end() const { return p + (p && n <= 256 ? n : 0); }
};

uint8_t* entry(uint32_t handle) {
  auto* table = global<uint8_t*>(kGfxResources);
  const uint32_t i = handle & 0xffff;
  if (!i || !table || i >= get<uint32_t>(table, kGfxCount)) return nullptr;
  uint8_t* e = get<uint8_t*>(table, kGfxEntries) + size_t(i) * kGfxEntrySize;
  return get<uint16_t>(e, kGfxGeneration) == handle >> 16 ? e : nullptr;
}
bool lasting_texture(const uint8_t* e) {
  return e && get<uint8_t>(e, kGfxType) == kGfxTexture && get<uint32_t>(e, kGfxTextureLife) == 1;
}

struct Found {
  std::set<uint32_t> eye;   // handles of textures, lasting or not, that the update makes from the picture or with its camera
  std::set<uint32_t> hall;  // those the hallway's shader draws
  std::vector<const void**> hiss;  // where the Hiss' simulation has its pattern: Param::value
};

// The hallway's shader is the only one in the game's files with this parameter. It shows the texture at half its size
// around a point: position = 2 * (own position - 1/2) + 1/2 - the surface's direction.
constexpr char kHallName[] = "g_fFeedbackDistance";
uint32_t name_id(const char* text) {
  struct {
    const char* text;
    uint64_t length;
  } s{text, strlen(text)};
  uint32_t out = 0;
  target_fn<void* (*)(uint32_t*, const void*)>(kNameId)(&out, &s);
  return out;
}
uint32_t hall_name() {
  static uint32_t id = name_id(kHallName);
  return id;
}

uint32_t handle_of(const Param& p) { return p.value ? get<uint32_t>(p.value, 0) : 0; }
bool written(const Param& p) { return p.type == kParamTexture && global<uint32_t>(kParamKinds + 4 * uintptr_t(p.name)) == 5; }
// Whether what the parameters give to read comes from the picture.
bool reads_eye(const Params& ps, const Found& f) {
  for (const Param& p : ps) {
    if (p.type == kParamPicture || p.type == kParamPictureDepth) return true;
    if (p.type == kParamTexture && !written(p) && f.eye.count(handle_of(p))) return true;
  }
  return false;
}
void look_for_hall(const Params& ps, Found& f) {
  const uint32_t name = hall_name();
  if (!name || std::none_of(ps.begin(), ps.end(), [&](const Param& p) { return p.name == name; })) return;
  for (const Param& p : ps)
    if (p.type == kParamTexture && !written(p)) f.hall.insert(handle_of(p));
}

// The Hiss' simulation (technique hiss_simulation) dissolves the flames by a pattern that it reads at the pixel's place on the
// screen, the same in both eyes: section 20. The draws that seed the flames read the same texture by a direction in the world, which is right
// in 3D; they don't have the second name.
void look_for_hiss(const Params& ps, Found& f) {
  static const uint32_t mask = name_id("g_tHissMask"), only = name_id("g_fHissCameraFadeScale");
  if (!mask || !only || std::none_of(ps.begin(), ps.end(), [&](const Param& p) { return p.name == only; })) return;
  for (const Param& p : ps)
    if (p.type == kParamPointer && p.name == mask && p.value) f.hiss.push_back(const_cast<const void**>(&p.value));
}

bool main_view(uint32_t handle) {
  auto* table = global<uint8_t*>(kGfxResources);
  if (!(handle & 0xffff) || !table) return false;
  return handle == get<uint32_t>(table, kMainViews[0]) || handle == get<uint32_t>(table, kMainViews[1]);
}

void walk(const uint8_t* c, Found& f) {
  auto out = [&](const Params& ps) {
    if (!reads_eye(ps, f)) return;
    for (const Param& p : ps)
      if (written(p)) f.eye.insert(handle_of(p));
  };
  switch (get<uintptr_t>(c, 0) - game_image().base) {
    case kCmdDispatch:
    case kCmdIndirect: out(get<Params>(c, 0x98)); break;
    case kCmdDispatches:
      for (uint32_t i = 0, n = std::min(get<uint32_t>(c, 0x290), 64u); i < n; i++)
        out(get<Params>(get<uint8_t*>(c, 0x90 + 8 * size_t(i)), 8));
      break;
    case kCmdDraws: {
      bool eye = false;
      for (uint32_t i = 0, n = std::min(get<uint32_t>(c, kDrawsCount), kDrawsLimit); i < n; i++) {
        const auto* d = get<uint8_t*>(c, kDrawsList + 8 * size_t(i));
        const Params ps = get<Params>(d, kDrawParams);
        eye |= main_view(get<uint32_t>(d, kDrawView)) || reads_eye(ps, f);
        look_for_hall(ps, f);
      }
      if (const uint32_t t = get<uint32_t>(c, kDrawsTexture); eye && t) f.eye.insert(t);
      break;
    }
    case kCmdObjects: look_for_hall(get<Params>(c, kObjectsParams), f); break;
    case kCmdObject: look_for_hall(get<Params>(c, kObjectParams), f); break;
    case kCmdSwapTexture: {  // two textures that take turns
      const uint32_t a = get<uint32_t>(c, 0x90), b = get<uint32_t>(c, 0x94);
      if (f.eye.count(a) || f.eye.count(b)) f.eye.insert(a), f.eye.insert(b);
      break;
    }
  }
}

Found look(void* renderer) {
  Found f;
  auto* engine = get<uint8_t*>(renderer, kSelfEffects);
  if (!engine) return f;
  const EngineList l = get<EngineList>(engine, kEffectLists[0]);
  auto** c = static_cast<uint8_t**>(l.list);
  for (int round = 0; round < 8; round++) {  // what is made from what was made from the picture, in any order
    const size_t before = f.eye.size();
    for (uint32_t i = 0; i < l.count; i++) walk(c[i], f);
    if (f.eye.size() == before) break;
  }
  if (g_hiss_m > 0)
    for (uint32_t i = 0; i < l.count; i++) {
      if (get<uintptr_t>(c[i], 0) - game_image().base != kCmdDraws) continue;
      for (uint32_t k = 0, n = std::min(get<uint32_t>(c[i], kDrawsCount), kDrawsLimit); k < n; k++)
        look_for_hiss(get<Params>(get<uint8_t*>(c[i], kDrawsList + 8 * size_t(k)), kDrawParams), f);
    }
  return f;
}

// --- the second eye's own textures ------------------------------------------------------------------------
struct Own {
  Texture* texture;  // the second eye's; while it renders, the first one's
  uint32_t mb;
};
std::map<uint32_t, Own> g_textures;  // by handle
std::vector<uint32_t> g_make;        // to be made after the present
struct Shift {
  uint32_t handle;
  double by[2];
};
std::vector<Shift> g_shift;
constexpr uint32_t kBudgetMb = 1024;

Texture*& texture_of(uint8_t* e) { return *reinterpret_cast<Texture**>(e + kGfxTexturePointer); }

void count() {
  uint32_t mb = 0;
  for (auto& [h, o] : g_textures) mb += o.mb;
  g_own = uint32_t(g_textures.size()), g_own_mb = mb;
}
// The engine gives an entry's texture back in the same way when a graph ends; the pool keeps it for later.
void drop(bool all) {
  if (g_textures.empty()) return;
  std::erase_if(g_textures, [&](auto& t) {
    const uint8_t* e = all ? nullptr : entry(t.first);
    if (e && lasting_texture(e)) {
      const Texture* first = get<Texture*>(e, kGfxTexturePointer);
      if (first && !memcmp(first->d3d, t.second.texture->d3d, 8)) return false;  // width and height
    }
    give(t.second.texture);
    return true;
  });
  count();
}

// --- copies on the engine's queue -----------------------------------------------------------------------
constexpr uintptr_t kQueue = 0x5ed76a8;  // object with the ID3D12CommandQueue* at +0x10
struct Slot {
  ID3D12CommandAllocator* alloc = nullptr;
  ID3D12GraphicsCommandList* list = nullptr;
  uint64_t fence = 0;
} g_slots[6];
ID3D12Device* g_dev = nullptr;
ID3D12Fence* g_fence = nullptr;
uint64_t g_last = 0;
int g_pos = 0;
bool g_dead = false;
struct Between {  // the picture on its way back into the same texture
  D3D12_RESOURCE_DESC desc;
  ID3D12Resource* r;
} g_between{};

bool no(const char* why) {
  g_why = why;
  if (!g_failed++) TH_LOG("feedback: %s", why);
  return false;
}
bool init(ID3D12CommandQueue* q) {
  if (g_dev) return true;
  if (g_dead) return false;
  g_dead = true;
  ID3D12Device* dev = nullptr;
  if (FAILED(q->GetDevice(__uuidof(ID3D12Device), (void**)&dev))) return no("no Direct3D device");
  bool ok = SUCCEEDED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&g_fence));
  for (Slot& s : g_slots)
    ok = ok && SUCCEEDED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), (void**)&s.alloc)) &&
         SUCCEEDED(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, s.alloc, nullptr, __uuidof(ID3D12GraphicsCommandList),
                                          (void**)&s.list)) &&
         SUCCEEDED(s.list->Close());
  if (!ok) return no("no Direct3D objects");
  g_dead = false, g_dev = dev;
  return true;
}

// The engine's texture and the state it was left in (kD3dTexture's fields; the depth reading uses the same).
struct Res {
  ID3D12Resource* r = nullptr;
  uint32_t state = 0;
  bool tracked = false;
};
Res resource(const Texture* t) {
  const auto& l = kD3dTexture;
  const void* d = t ? t->d3d : nullptr;
  if (!d) return {};
  const uint8_t* holder = get<uint8_t*>(d, l.holder);
  if (!holder) holder = static_cast<const uint8_t*>(d) + l.in_place;
  return {get<ID3D12Resource*>(d, l.resource), get<uint32_t>(holder, l.value),
          !(get<uint32_t>(d, l.flags) & 0x30) && !get<uint8_t>(d, l.untracked)};
}
void set_state(const Texture* t, uint32_t state) {  // of a tracked one
  auto* d = static_cast<uint8_t*>(t->d3d);
  uint8_t* holder = get<uint8_t*>(d, kD3dTexture.holder);
  memcpy((holder ? holder : d + kD3dTexture.in_place) + kD3dTexture.value, &state, sizeof state);
}
void barrier(ID3D12GraphicsCommandList* list, ID3D12Resource* r, uint32_t from, uint32_t to) {
  if (from == to) return;
  D3D12_RESOURCE_BARRIER b{};
  b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATES(from), D3D12_RESOURCE_STATES(to)};
  list->ResourceBarrier(1, &b);
}
constexpr uint32_t kFrom = D3D12_RESOURCE_STATE_COPY_SOURCE, kTo = D3D12_RESOURCE_STATE_COPY_DEST;

ID3D12Resource* between(D3D12_RESOURCE_DESC d) {
  d.Flags = D3D12_RESOURCE_FLAG_NONE;
  const auto& b = g_between.desc;
  if (g_between.r && b.Width == d.Width && b.Height == d.Height && b.MipLevels == d.MipLevels && b.Format == d.Format) return g_between.r;
  if (g_between.r) {
    if (g_fence->GetCompletedValue() < g_last) return nullptr;  // still in use: next time
    g_between.r->Release(), g_between.r = nullptr;
  }
  D3D12_HEAP_PROPERTIES hp{};
  hp.Type = D3D12_HEAP_TYPE_DEFAULT;
  if (FAILED(g_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, __uuidof(ID3D12Resource),
                                            (void**)&g_between.r)))
    return g_between.r = nullptr;
  g_between.desc = d;
  return g_between.r;
}

// Everything in the texture moves right by `by` of its width, to the nearest texel. The strip at the edge keeps what it had.
bool shift(ID3D12GraphicsCommandList* list, const Texture* t, double by) {
  const Res x = resource(t);
  if (!x.r || !x.tracked) return no("the hallway's texture isn't tracked");
  const D3D12_RESOURCE_DESC d = x.r->GetDesc();
  if (d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || d.DepthOrArraySize != 1 || d.SampleDesc.Count != 1) return no("another kind of texture");
  if (!std::lround(by * double(d.Width))) return true;
  ID3D12Resource* m = between(d);
  if (!m) return no("no texture in between");
  barrier(list, x.r, x.state, kFrom);
  list->CopyResource(m, x.r);
  barrier(list, x.r, kFrom, kTo), barrier(list, m, kTo, kFrom);
  for (UINT i = 0; i < d.MipLevels; i++) {
    const long w = std::max(1l, long(d.Width >> i)), h = std::max(1l, long(d.Height >> i)), k = std::lround(by * double(d.Width >> i));
    if (!k || std::labs(k) >= w) continue;
    D3D12_TEXTURE_COPY_LOCATION from{}, to{};
    from.pResource = m, to.pResource = x.r;
    from.Type = to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    from.SubresourceIndex = to.SubresourceIndex = i;
    const D3D12_BOX box{UINT(std::max(-k, 0l)), 0, 0, UINT(w - std::max(k, 0l)), UINT(h), 1};
    list->CopyTextureRegion(&to, UINT(std::max(k, 0l)), 0, 0, &from, &box);
  }
  barrier(list, m, kFrom, kTo), barrier(list, x.r, kTo, x.state);
  g_shifted++;
  return true;
}

// A texture like the entry's, with the same contents.
bool make(ID3D12GraphicsCommandList* list, uint32_t handle) {
  uint8_t* e = entry(handle);
  if (!lasting_texture(e) || g_textures.count(handle)) return false;
  Texture* first = texture_of(e);
  const Res a = resource(first);
  if (!a.r || !a.tracked) return no("a graph's texture isn't tracked");
  const D3D12_RESOURCE_DESC d = a.r->GetDesc();
  UINT64 bytes = 0;
  g_dev->GetCopyableFootprints(&d, 0, d.MipLevels * d.DepthOrArraySize, 0, nullptr, nullptr, nullptr, &bytes);
  const uint32_t mb = uint32_t(bytes >> 20) + 1;
  if (g_own_mb + mb > kBudgetMb) {
    if (!g_over++) TH_LOG("feedback: more than %u MB of textures would be needed: the rest stays shared", kBudgetMb);
    return false;
  }
  uint8_t desc[0x2c];
  target_fn<void* (*)(void*, const void*)>(kPoolDesc)(desc, e);
  Texture* second = take_like(desc, "Aberrant:Feedback");
  const Res b = resource(second);
  const D3D12_RESOURCE_DESC got = b.r ? b.r->GetDesc() : D3D12_RESOURCE_DESC{};
  if (!b.r || !b.tracked || b.r == a.r || got.Width != d.Width || got.Height != d.Height || got.Format != d.Format || got.MipLevels != d.MipLevels) {
    give(second);
    return no("the pool gave another kind of texture");
  }
  barrier(list, a.r, a.state, kFrom), barrier(list, b.r, b.state, kTo);
  list->CopyResource(b.r, a.r);
  barrier(list, a.r, kFrom, a.state), barrier(list, b.r, kTo, b.state);
  g_textures[handle] = {second, mb};
  count();
  TH_LOG("feedback: texture %u (%llu x %u, format %d, %u levels, %u MB) is one per eye now", handle & 0xffff, (unsigned long long)d.Width,
         d.Height, int(d.Format), d.MipLevels, mb);
  return true;
}

// --- the Hiss' pattern, one per eye ------------------------------------------------------------------------
// The game's own texture is read back once and written, moved sideways and wrapped around, into two textures of the pool.
constexpr uint32_t kHissWidth = 1024, kR8 = 4;  // the engine's number for the format
struct Hiss {
  ID3D12Resource* source = nullptr;  // only compared: which one `pattern` is of
  std::vector<uint8_t> pattern;
  uint32_t w = 0, h = 0;
  ID3D12Resource *back = nullptr, *up = nullptr;
  uint64_t read = 0;  // the fence of the reading; 0: none under way
  Texture* eye[2]{};
  double by[2]{};  // what is in them
  bool full = false;
  // This update:
  const Texture* resource_seen = nullptr;
  double want[2]{};
  std::vector<std::pair<const void**, const void*>> places;  // the game's value of each, to put back
  uint8_t fake[2][kResourceD3d + 8]{};
  const void* slot[2]{};
  int now = 0;
} g_hiss;

void hiss_point(int eye) {  // 0, 1; -1: the game's own again
  for (auto& [at, was] : g_hiss.places) *at = eye < 0 ? was : &g_hiss.slot[eye];
  if (eye < 0) g_hiss.places.clear();
}
void hiss_drop() {
  hiss_point(-1);
  for (Texture*& t : g_hiss.eye) give(std::exchange(t, nullptr));
  g_hiss.full = false, g_hiss.resource_seen = nullptr;
}

uint8_t bc4(const uint8_t* b, int x, int y) {
  const int a = b[0], c = b[1];
  uint64_t bits = 0;
  memcpy(&bits, b + 2, 6);
  const int k = int(bits >> (3 * (4 * y + x))) & 7;
  if (k < 2) return uint8_t(k ? c : a);
  if (a > c) return uint8_t(((8 - k) * a + (k - 1) * c + 3) / 7);
  return k == 6 ? 0 : k == 7 ? 255 : uint8_t(((6 - k) * a + (k - 1) * c + 2) / 5);
}
ID3D12Resource* buffer(D3D12_HEAP_TYPE heap, UINT64 bytes, D3D12_RESOURCE_STATES state) {
  D3D12_HEAP_PROPERTIES hp{};
  hp.Type = heap;
  D3D12_RESOURCE_DESC d{};
  d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  d.Width = bytes, d.Height = d.DepthOrArraySize = d.MipLevels = 1, d.SampleDesc.Count = 1;
  ID3D12Resource* r = nullptr;
  return SUCCEEDED(g_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, __uuidof(ID3D12Resource), (void**)&r)) ? r : nullptr;
}
D3D12_TEXTURE_COPY_LOCATION whole(ID3D12Resource* texture) {
  D3D12_TEXTURE_COPY_LOCATION l{};
  l.pResource = texture, l.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  return l;
}
D3D12_TEXTURE_COPY_LOCATION whole(ID3D12Resource* buffer, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& f) {
  D3D12_TEXTURE_COPY_LOCATION l{};
  l.pResource = buffer, l.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, l.PlacedFootprint = f;
  return l;
}
constexpr uint32_t kShaders = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

// Ends with the pattern in memory, some updates later.
bool hiss_read(ID3D12GraphicsCommandList* list) {
  Hiss& s = g_hiss;
  const Res x = resource(s.resource_seen);
  if (!x.r) return no("the Hiss' pattern has no texture");
  D3D12_RESOURCE_DESC d = x.r->GetDesc();
  if (x.r != s.source) {
    if (s.read && g_fence->GetCompletedValue() < s.read) return false;
    s.source = x.r, s.pattern.clear(), s.read = 0, s.full = false;
  }
  if (!s.pattern.empty()) return false;
  if (d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || (d.Format != DXGI_FORMAT_BC4_UNORM && d.Format != DXGI_FORMAT_BC4_TYPELESS) || d.Width % 4 || d.Height % 4)
    return no("the Hiss' pattern is another kind of texture");
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT f;
  UINT64 bytes = 0;
  g_dev->GetCopyableFootprints(&d, 0, 1, 0, &f, nullptr, nullptr, &bytes);
  if (s.read) {
    if (g_fence->GetCompletedValue() < s.read) return false;
    void* map = nullptr;
    if (FAILED(s.back->Map(0, nullptr, &map))) return no("the Hiss' pattern can't be read");
    s.w = uint32_t(d.Width), s.h = d.Height, s.pattern.resize(size_t(s.w) * s.h);
    for (uint32_t y = 0; y < s.h; y++)
      for (uint32_t i = 0; i < s.w; i++)
        s.pattern[size_t(y) * s.w + i] = bc4(static_cast<uint8_t*>(map) + size_t(y / 4) * f.Footprint.RowPitch + size_t(i / 4) * 8, int(i % 4), int(y % 4));
    s.back->Unmap(0, nullptr), s.back->Release(), s.back = nullptr, s.read = 0;
    return false;
  }
  if (!(s.back = buffer(D3D12_HEAP_TYPE_READBACK, bytes, D3D12_RESOURCE_STATE_COPY_DEST))) return no("no buffer for the Hiss' pattern");
  // What comes from the game's files may have no state kept: such a texture is for shaders to read.
  const uint32_t state = x.tracked ? x.state : kShaders;
  const auto to = whole(s.back, f), from = whole(x.r);
  barrier(list, x.r, state, kFrom);
  list->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
  barrier(list, x.r, kFrom, state);
  s.read = g_last + 1;  // the list's
  return true;
}
bool hiss_write(ID3D12GraphicsCommandList* list) {
  Hiss& s = g_hiss;
  if (s.pattern.empty() || (s.full && std::abs(s.by[0] - s.want[0]) + std::abs(s.by[1] - s.want[1]) < .5 / kHissWidth)) return false;
  static uint64_t written = 0;
  if (written > g_fence->GetCompletedValue()) return false;
  Res to[2];
  D3D12_RESOURCE_DESC d{};
  for (int e : {0, 1}) {
    if (s.eye[e] && s.eye[e]->height != s.h) give(std::exchange(s.eye[e], nullptr));
    if (!s.eye[e]) s.eye[e] = take(kHissWidth, s.h, kR8, "Aberrant:Hiss");
    to[e] = resource(s.eye[e]);
    if (!to[e].r) return no("no texture for the Hiss' pattern");
    d = to[e].r->GetDesc();
    if (!to[e].tracked || d.Width != kHissWidth || d.Height != s.h || d.MipLevels != 1 || (d.Format != DXGI_FORMAT_R8_UNORM && d.Format != DXGI_FORMAT_R8_TYPELESS)) {
      g_hiss_m = 0;  // not this time
      return no("the pool gave another kind of texture for the Hiss' pattern");
    }
  }
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT f;
  UINT64 bytes = 0;
  g_dev->GetCopyableFootprints(&d, 0, 1, 0, &f, nullptr, nullptr, &bytes);
  const UINT64 each = (bytes + 511) & ~511ull;
  static UINT64 room = 0;
  if (s.up && room < 2 * each) s.up->Release(), s.up = nullptr;
  if (!s.up && !(s.up = buffer(D3D12_HEAP_TYPE_UPLOAD, room = 2 * each, D3D12_RESOURCE_STATE_GENERIC_READ))) return no("no buffer for the Hiss' patterns");
  uint8_t* map = nullptr;
  if (FAILED(s.up->Map(0, nullptr, (void**)&map))) return no("the Hiss' patterns can't be written");
  for (int e : {0, 1}) {
    for (uint32_t i = 0; i < kHissWidth; i++) {
      double x = ((i + .5) / kHissWidth - s.want[e]) * s.w - .5;
      x -= std::floor(x / s.w) * s.w;
      const uint32_t a = uint32_t(x) % s.w, b = (a + 1) % s.w;
      const double k = x - std::floor(x);
      for (uint32_t y = 0; y < s.h; y++) {
        const uint8_t* row = &s.pattern[size_t(y) * s.w];
        map[each * unsigned(e) + size_t(y) * f.Footprint.RowPitch + i] = uint8_t(row[a] * (1 - k) + row[b] * k + .5);
      }
    }
    f.Offset = each * unsigned(e);
    const auto from = whole(s.up, f), into = whole(to[e].r);
    barrier(list, to[e].r, to[e].state, kTo);
    list->CopyTextureRegion(&into, 0, 0, 0, &from, nullptr);
    barrier(list, to[e].r, kTo, kShaders);
    set_state(s.eye[e], kShaders);
    memcpy(s.fake[e] + kResourceD3d, &s.eye[e]->d3d, 8);
    s.slot[e] = s.fake[e];
    s.by[e] = s.want[e];
  }
  s.up->Unmap(0, nullptr);
  written = g_last + 1;
  if (!g_hiss_made++) TH_LOG("feedback: the Hiss' pattern (%u x %u) has a copy per eye, moved by %.4f and %.4f of the width", s.w, s.h, s.by[0], s.by[1]);
  return s.full = true;
}
void hiss_begin(const Found& f, const double by[2], double convergence) {
  Hiss& s = g_hiss;
  hiss_point(-1);
  const double m = g_hiss_m;
  if (!(m > 0)) return hiss_drop();
  g_hiss_draws = uint32_t(f.hiss.size());
  s.resource_seen = nullptr;
  if (f.hiss.empty()) return;
  const auto* res = get<const uint8_t*>(*f.hiss[0], 0);
  static Texture seen;  // resource() takes the engine's kind of texture: a pointer to the d3d one first
  if (!res || !(seen.d3d = get<void*>(res, kResourceD3d))) return;
  s.resource_seen = &seen;
  for (int e : {0, 1}) s.want[e] = by[e] * (1 - convergence / m);
  if (!s.full) return;
  for (const void** at : f.hiss) s.places.push_back({at, *at});
  hiss_point(s.now = 0);
}

}  // namespace

void feedback_register() {
  cfg_listen("stereo.", [](const std::string& id, const std::string& v) {
    if (id == "stereo.feedback") g_mode = v == "0" ? 0 : v == "1" ? 1 : 2;
  });
  cfg_listen("debug.hiss_mask", [](const std::string&, const std::string& v) {
    const double m = atof(v.c_str());
    g_hiss_m = m > 0 && m <= 1e6 ? float(m) : 0.f;
  });
}

void feedback_install() {
  g_ok = target_ok(kNameId) && target_ok(kPoolDesc) && textures_ok();
  if (!g_ok) TH_LOG("feedback: not on this build: effects keep one picture for both eyes");
}

void feedback_idle() {
  g_make.clear(), g_shift.clear();
  drop(true), hiss_drop();
}

void feedback_begin(void* renderer, const double by[2], double convergence) {
  const int mode = g_mode;
  if (!mode || !g_ok) return feedback_idle();
  drop(false);
  g_make.clear(), g_shift.clear();
  const Found f = look(renderer);
  g_marked = uint32_t(f.eye.size()), g_halls = uint32_t(f.hall.size());
  hiss_begin(f, by, convergence);
  // The hallway's first: it may be the last that fits.
  auto want = [&](uint32_t h) {
    if (lasting_texture(entry(h)) && texture_of(entry(h)) && !g_textures.count(h)) g_make.push_back(h);
  };
  for (uint32_t h : f.hall)
    if (f.eye.count(h)) want(h);
  for (uint32_t h : f.eye)
    if (!f.hall.count(h)) want(h);
  // Only what this update writes anew is moved: anything else was moved already.
  if (mode == 2)
    for (uint32_t h : f.hall)
      if (f.eye.count(h) && g_textures.count(h)) g_shift.push_back({h, {by[0], by[1]}});
}

void feedback_swap() {
  for (auto& [h, o] : g_textures)
    if (uint8_t* e = entry(h)) std::swap(texture_of(e), o.texture);
  hiss_point(g_hiss.now ? -1 : 1), g_hiss.now ^= 1;
}

void feedback_presented() {
  if (g_make.empty() && g_shift.empty() && !g_hiss.resource_seen) return;
  const auto make_these = std::exchange(g_make, {});
  const auto shift_these = std::exchange(g_shift, {});
  auto* holder = global<uint8_t*>(kQueue);
  auto* queue = holder ? get<ID3D12CommandQueue*>(holder, 0x10) : nullptr;
  if (!queue || !init(queue)) return;
  Slot& s = g_slots[g_pos];
  if (s.fence > g_fence->GetCompletedValue()) return void(no("the GPU is behind"));
  if (FAILED(s.alloc->Reset()) || FAILED(s.list->Reset(s.alloc, nullptr))) return void(no("no command list"));
  bool any = false;
  for (const Shift& x : shift_these) {
    const auto own = g_textures.find(x.handle);
    const uint8_t* e = entry(x.handle);
    if (!e || own == g_textures.end()) continue;
    any |= shift(s.list, get<Texture*>(e, kGfxTexturePointer), x.by[0]);
    any |= shift(s.list, own->second.texture, x.by[1]);
  }
  for (uint32_t h : make_these) any |= make(s.list, h);
  if (g_hiss.resource_seen) any |= hiss_read(s.list), any |= hiss_write(s.list);
  g_hiss.resource_seen = nullptr;
  if (FAILED(s.list->Close()) || !any) return;
  ID3D12CommandList* l = s.list;
  queue->ExecuteCommandLists(1, &l);
  queue->Signal(g_fence, s.fence = ++g_last);
  g_pos = (g_pos + 1) % int(std::size(g_slots));
}

std::string feedback_json() {
  char b[400];
  snprintf(b, sizeof b,
           "{\"mode\":%d,\"textures\":%u,\"mb\":%u,\"of_the_picture\":%u,\"hallway\":%u,\"shifts\":%u,\"failed\":%u,\"why\":\"%s\",\"over\":%u,\"hiss_m\":%g,\"hiss_draws\":%u,\"hiss_made\":%u}",
           g_mode.load(), g_own.load(), g_own_mb.load(), g_marked.load(), g_halls.load(), g_shifted.load(), g_failed.load(), g_why.load(),
           g_over.load(), double(g_hiss_m), g_hiss_draws.load(), g_hiss_made.load());
  return b;
}

}  // namespace aberrant
