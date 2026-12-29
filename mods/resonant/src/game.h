#pragma once
// CONTROL Resonant's build 27132321: where things are, and how to check it before touching them.
// steam:3669870, exe sha256 b8993da5edbc77d379a90e2c557d55b0dcf926d40a5086aaee9a9023af770180.
// All addresses are RVAs; how each was found is in feasibility.md.
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "core/module.h"
#include "stereo_common/view.h"

namespace aberrant {

// A function, with the bytes it must start with before it is hooked or called.
struct Target {
  const char* name;
  uintptr_t rva;
  const char* sig;
};
bool target_ok(const Target& t);  // logs a mismatch
bool target_hook(const Target& t, void* detour, void** original);

template <typename F>
F target_fn(const Target& t) {
  return reinterpret_cast<F>(th::game_image().at(t.rva));
}
template <typename T>
T global(uintptr_t rva) {
  T v;
  memcpy(&v, reinterpret_cast<const void*>(th::game_image().at(rva)), sizeof v);
  return v;
}
template <typename T>
void set_global(uintptr_t rva, T v) {
  memcpy(reinterpret_cast<void*>(th::game_image().at(rva)), &v, sizeof v);
}

constexpr uintptr_t kViewVtable = 0x49d6460;    // m::View
constexpr uintptr_t kCutFlag = 0x6172561;       // u8: camera cut, temporal history is reset; end clears it
constexpr uintptr_t kRenderThread = 0x5cfa230;  // u32: the engine's id of its renderer thread
constexpr uintptr_t kBackBufferSize = 0x6172538, kOutputSize = 0x6172540, kRenderSize = 0x6172548;  // u32 x2
constexpr uintptr_t kUpscaler = 0x6117cd4;      // i32: 0 none, 1 TAA, 2 DLSS, 3 and 4 the other vendors'
constexpr uintptr_t kSlFlags = 0x5cd49f0;       // u8 x8: DLSS, Reflex, PCL, DLSS-G, ?, ?, RR, RR in use
constexpr uintptr_t kSlViewport = 0x5cd49d0;    // u32: value of the one Streamline viewport handle
constexpr uintptr_t kFgActive = 0x5cd4a24;      // u32: frame generation on when not 0
constexpr uintptr_t kRayTracing = 0x61190f3;    // u8: any ray tracing this frame (set by begin)
constexpr uintptr_t kPathTracing = 0x6119109;   // u8: path tracing this frame (set by begin)
constexpr uintptr_t kGraphKept = 0x6119610;     // {pointer, u32 count, u32 capacity}: textures the graph keeps

// RendererInterface
constexpr size_t kSelfJitter = 0x498;    // f32 x2: the last jitter, the next frame's previous one
constexpr size_t kSelfView = 0x580;      // rend::View*
constexpr size_t kSelfCulling = 0xc8;    // per-view culling results
constexpr size_t kViewPrevious = 0x3b0;  // in rend::View: two matrices and, at +0x490, a valid byte
constexpr size_t kViewPreviousSize = 0x491 - kViewPrevious;

// RenderFrameOptions: 0x2e8 bytes, copied by value into the renderer thread's packet.
constexpr size_t kOptionsSize = 0x2e8;
constexpr size_t kOptWorld = 8, kOptHud = 9, kOptView = 0x10;
// m::View inside it.
constexpr th::stereo_common::MViewLayout kView{0x08, 0x68, 0xc8, 0x148, 0x1c8, 0x248, 0x2d0};
static_assert(kOptView + kView.size <= kOptionsSize);

}  // namespace aberrant
