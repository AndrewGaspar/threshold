#pragma once
// Alan Wake II's engine as Overlap sees it: one executable build, addresses as RVAs, read only.
// How each was established: games/alan-wake-2/feasibility.md (all "static": read in disassembly).
#include <cstddef>
#include <cstdint>
#include <string>

#include "stereo_common/view.h"

namespace overlap {

// The RVAs belong to one build (Epic 1.2.11). Signatures guard the hooks, but a global variable has
// none, so everything needs this exact image as well.
struct Build {
  uint32_t timestamp = 0;
  uint32_t image_size = 0;
  std::string version;  // the exe's version resource
  bool known = false;
};
const Build& build();
void log_build();

namespace rva {
// Functions (signatures in engine.cpp). None returns a value its callers use.
constexpr uintptr_t kFrame = 0x223b870;    // rt_renderFrame(RI*, params*, m::View*, captures*)
constexpr uintptr_t kWorld = 0x2267230;    // (RI*, const m::View*, DirectionalLight*, FrameCapture*)
constexpr uintptr_t kHud = 0x223aa00;      // (RI*)
constexpr uintptr_t kEnd = 0x2239730;      // (RI*)
constexpr uintptr_t kPresent = 0x204b4e0;  // (d3d swapchain object*)
// Globals
constexpr uintptr_t kTemporalFrame = 0x39271d4;  // u32, one value for all of a frame
constexpr uintptr_t kFrameCount = 0x3b6f3c0;     // u64
constexpr uintptr_t kCameraCut = 0x38a4962;      // u8
constexpr uintptr_t kPathTracing = 0x38a494e;    // u8: PathTracing::realTimePathTrace runs
constexpr uintptr_t kRtScene = 0x38a494f;        // u8: ray-tracing structures are kept up to date
constexpr uintptr_t kDlssReady = 0x377f29e;      // u8
constexpr uintptr_t kRayRecon = 0x377f29f;       // u8: Ray Reconstruction this frame
constexpr uintptr_t kFgMode = 0x377f2c8;         // i32: 0 = the game's frame generation is off
constexpr uintptr_t kSlViewport = 0x377f250;     // u32: Streamline viewport id
constexpr uintptr_t kAaMode = 0x38a6fa8;         // i32: 0 off, 2 DLSS, 3 FSR, 4 no jitter
constexpr uintptr_t kRenderW = 0x3ae46a0, kRenderH = 0x3ae46a4;  // i32
constexpr uintptr_t kOutputW = 0x3ae46b8, kOutputH = 0x3ae46bc;  // i32
}  // namespace rva

// rend::RendererInterface members
constexpr size_t kRiTlasBuilder = 0x310;  // rend::RaytracingTopLevelBuilder*
constexpr size_t kRiMainView = 0x598;     // rend::View*, which starts with an m::View
// rend::RaytracingTopLevelBuilder members, as the last scene update left them
constexpr size_t kTlasStaticBuilds = 0x308;   // u32
constexpr size_t kTlasCompactions = 0x318;    // u32
constexpr size_t kTlasSkinnedBuilds = 0x4c0;  // u32
constexpr size_t kTlasUpdates = 0x520;        // u64, counts updates (compaction is timed in these)
// rt_renderFrame's params
constexpr size_t kParamsWorld = 8, kParamsHud = 9;  // u8

// m::View: Control's layout. The engine's setViewToWorld (0x12bb580) belongs to the larger rend::View
// (it writes up to +0x768): never call it on a copy of an m::View.
constexpr size_t kViewSize = 0x2e0;
constexpr th::stereo_common::MViewLayout kView{0x10, 0x70, 0xd0, 0x150, 0x1d0, 0x250, int(kViewSize)};

template <typename T>
inline T field(const void* p, size_t off) {
  return *reinterpret_cast<const T*>(static_cast<const uint8_t*>(p) + off);
}
template <typename T>
T global(uintptr_t rva);  // T{} unless build().known

// Hook a function above once the build and its signature match. Logs the result either way.
bool install(uintptr_t rva, void* detour, void** original);

// "sl.interposer.dll+0x1234" for an address in a loaded module, else the bare address.
std::string module_of(const void* p);

}  // namespace overlap
