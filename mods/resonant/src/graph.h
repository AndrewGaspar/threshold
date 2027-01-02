#pragma once
// An update's effect commands and the textures they use: for feedback.cpp and flames.cpp. How each was found: feasibility.md, sections 14, 18 and 20.
#include <windows.h>
// after windows.h
#include <d3d12.h>

#include <cstdint>
#include <cstring>

#include "game.h"
#include "textures.h"

namespace aberrant::graph {

template <typename T>
T get(const void* p, size_t off) {
  T v;
  memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v);
  return v;
}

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

inline uint8_t* entry(uint32_t handle) {
  auto* table = global<uint8_t*>(kGfxResources);
  const uint32_t i = handle & 0xffff;
  if (!i || !table || i >= get<uint32_t>(table, kGfxCount)) return nullptr;
  uint8_t* e = get<uint8_t*>(table, kGfxEntries) + size_t(i) * kGfxEntrySize;
  return get<uint16_t>(e, kGfxGeneration) == handle >> 16 ? e : nullptr;
}
inline bool lasting_texture(const uint8_t* e) {
  return e && get<uint8_t>(e, kGfxType) == kGfxTexture && get<uint32_t>(e, kGfxTextureLife) == 1;
}

inline uint32_t name_id(const char* text) {
  struct {
    const char* text;
    uint64_t length;
  } s{text, strlen(text)};
  uint32_t out = 0;
  target_fn<void* (*)(uint32_t*, const void*)>(kNameId)(&out, &s);
  return out;
}
inline uint32_t handle_of(const Param& p) { return p.value ? get<uint32_t>(p.value, 0) : 0; }
inline bool written(const Param& p) { return p.type == kParamTexture && global<uint32_t>(kParamKinds + 4 * uintptr_t(p.name)) == 5; }

inline Texture*& texture_of(uint8_t* e) { return *reinterpret_cast<Texture**>(e + kGfxTexturePointer); }

// The engine's texture and the state it was left in (kD3dTexture's fields; the depth reading uses the same).
struct Res {
  ID3D12Resource* r = nullptr;
  uint32_t state = 0;
  bool tracked = false;
};
inline Res resource(const Texture* t) {
  const auto& l = kD3dTexture;
  const void* d = t ? t->d3d : nullptr;
  if (!d) return {};
  const uint8_t* holder = get<uint8_t*>(d, l.holder);
  if (!holder) holder = static_cast<const uint8_t*>(d) + l.in_place;
  return {get<ID3D12Resource*>(d, l.resource), get<uint32_t>(holder, l.value),
          !(get<uint32_t>(d, l.flags) & 0x30) && !get<uint8_t>(d, l.untracked)};
}
inline void set_state(const Texture* t, uint32_t state) {  // of a tracked one
  auto* d = static_cast<uint8_t*>(t->d3d);
  uint8_t* holder = get<uint8_t*>(d, kD3dTexture.holder);
  memcpy((holder ? holder : d + kD3dTexture.in_place) + kD3dTexture.value, &state, sizeof state);
}
inline void barrier(ID3D12GraphicsCommandList* list, ID3D12Resource* r, uint32_t from, uint32_t to) {
  if (from == to) return;
  D3D12_RESOURCE_BARRIER b{};
  b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATES(from), D3D12_RESOURCE_STATES(to)};
  list->ResourceBarrier(1, &b);
}

}  // namespace aberrant::graph
