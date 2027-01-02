#pragma once
// CONTROL Resonant's build 27132321: where things are, and how to check it before touching them.
// steam:3669870, exe sha256 b8993da5edbc77d379a90e2c557d55b0dcf926d40a5086aaee9a9023af770180.
// All addresses are RVAs; how each was found is in feasibility.md.
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "core/module.h"
#include "stereo_common/rows.h"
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
constexpr uintptr_t kFgCount = 0x611a228;       // u32: DLSS frames per rendered one the settings ask for, 0 = off
constexpr uintptr_t kFgDynamic = 0x611975a;     // u8: that count is "dynamic" (6)
constexpr uintptr_t kRayTracing = 0x61190f3;    // u8: any ray tracing this frame (set by begin)
constexpr uintptr_t kNrd = 0x61190ff;           // u8: NRD denoises this frame (set by begin; never with Ray Reconstruction)
constexpr uintptr_t kPathTracing = 0x6119109;   // u8: path tracing this frame (set by begin)
constexpr uintptr_t kGraphKept = 0x6119610;     // {pointer, u32 count, u32 capacity}: textures the graph keeps

// Made or raised once per update and used up by the first render (feasibility.md section 13).
constexpr uintptr_t kFrameBuffer = 0x6172618;   // pointer: begin's per-frame constants; renderFrame's tail clears it
constexpr uintptr_t kSceneReset = 0x611975b;    // u8: set by begin, cleared by the scene and HUD pass
constexpr uintptr_t kHistoryReset = 0x611975d;  // u8: settings changed; renderFrame's tail clears it
constexpr uintptr_t kFrameFences = 0x5ed7390;   // {FrameFence*, u32 count, u32 capacity}: frames the GPU works on
constexpr uintptr_t kFrameNumber = 0x5ed7400;   // u32: one per update
struct FrameFence {  // when the fence is done, everything allocated under the frame's number is freed
  uint64_t frame;
  uint8_t fence[16];
};

// RendererInterface
constexpr size_t kSelfEffects = 0xe8;    // GfxGraphEngine*
constexpr size_t kSelfShapes = 0xa8;     // the shape engine: a queue per thread that queues shapes
constexpr int kShapeQueues = 14;
constexpr size_t kShapeQueueSize = 0xe8;                      // u8 at +0: in use
constexpr size_t kShapeCounts[] = {0x88, 0x68, 0x98, 0xa8};  // u32: commands, instances, vertices, indices
constexpr size_t kSelfSsao = 0x108;      // rend::SSAO*
constexpr size_t kSelfJitter = 0x498;    // f32 x2: the last jitter, the next frame's previous one
constexpr size_t kSelfView = 0x580;      // rend::View*
constexpr size_t kSelfDlssFg = 0x61c;    // u32: DLSS frame generation of the applied settings, 0 = off
constexpr size_t kSelfFsrFg = 0x620;     // u32: the same for FSR's
constexpr size_t kSelfCulling = 0xc8;    // per-view culling results
constexpr size_t kViewPrevious = 0x3b0;  // in rend::View: two matrices and, at +0x490, a valid byte
constexpr size_t kViewPreviousSize = 0x491 - kViewPrevious;
constexpr size_t kSsaoHistory = 0x148;  // in rend::SSAO: two pairs of textures, indexed by the frame number's last bit
// Histories the engine keeps in objects of its own rather than in the graph (feasibility.md section 14):
// `bytes` at `at` in the object the renderer points to at `object`. A null texture is one it makes anew.
struct History {
  size_t object, at, bytes;
};
constexpr History kHistories[] = {
    {0x168, 0x20, 0x2d0},          // rend::SSAA (TAA): three frames by frame number, each a view and,
    {0x168, 0x20 + 0x2d8, 0x2d0},  // after it, the picture's texture; the views' vtables stay
    {0x168, 0x20 + 0x5b0, 0x2d0},
    {0x110, 0x10, 0x08},  // VolumetricLight: the last blurred picture
    {0x110, 0x38, 0x30},  //   and the camera it was made with
    {0x1b0, 0x00, 0x20},  // ViewVolumeLighting: the four filtered volumes the next frame blends with
    {0x1b0, 0x81, 0x01},  //   and whether they hold anything
};
// In GfxGraphEngine: {pointer, u32 count, u32 capacity} of command pointers, filled by the update's
// messages, emptied by the first render: all commands, those that draw in a pass, particle draws.
constexpr size_t kEffectLists[] = {0x28, 0x38, 0x48};
constexpr size_t kEffectBatch = 0x58;  // the same: particles drawn into textures
constexpr size_t kParticleCount = 0x648;  // u32 in a particle command: recording it appends up to here

// rend::Flare. Its function (0x31c90f0) puts one visibility sample per render into a ring and draws with the ring's mean. It
// empties the ring if the flare wasn't seen at the update before: kUpdateNumber - 1, whatever the eye.
constexpr uintptr_t kUpdateNumber = 0x6172590;  // u64: begin counts it up (0x300b7eb), once per update
constexpr size_t kFlareRing = 0x48;    // u64 x2: next index, samples held (samples at +0x58)
constexpr size_t kFlareFade = 0x68;    // u32 on, f32 fade
constexpr size_t kFlareSeen = 0x80;    // u64: kUpdateNumber when last drawn
constexpr size_t kFlareVisible = 0x38, kFlareTotal = 0x40;  // rend::OcclusionQuery*: pixels of the light seen, and in all
// rend::OcclusionQuery: results in flight are at +0x10, by number modulo 4.
constexpr size_t kQueryDrawn = 0x00, kQueryRead = 0x08;  // u64: how many were drawn, and read back
constexpr size_t kQueryPixels = 0x80;                    // u32: the last one read
constexpr size_t kQueryPolled = 0x88;                    // u64: kUpdateNumber when last polled; other results count as 0

// GfxGraph: the resource table, {entries, u32 count}, and in an entry its type and generation.
constexpr uintptr_t kGfxResources = 0x61727f8;
constexpr size_t kGfxEntries = 0x88, kGfxCount = 0x90, kGfxEntrySize = 0x1c0, kGfxType = 0x1a0, kGfxGeneration = 0x1b0;
constexpr uint8_t kGfxBuffer = 2, kGfxTexture = 3, kGfxDepth = 4;   // the engine's own ones are 5 to 7
constexpr size_t kGfxTextureLife = 0x18, kGfxDepthLife = 0x08;      // u32: 1 = kept from frame to frame, 0 = this render's
constexpr size_t kCmdHandles = 0x08, kCmdHandleCount = 0x88;  // what a command declares, inputs and outputs
constexpr uint32_t kCmdHandleLimit = 32;
// A dispatch parameter's type: up to 0x0a numbers and vectors, 0x0b a 4x4 matrix, 0x0c a texture by pointer, then handles.
constexpr uint8_t kParamLastVector = 0x0a, kParamFirstHandle = 0x0d, kParamLastHandle = 0x14;
// Vtables of its commands (feasibility.md section 14).
constexpr uintptr_t kCmdDispatch = 0x52065a8, kCmdDispatches = 0x52065d0, kCmdIndirect = 0x52065f0, kCmdSwapTexture = 0x5206498,
                    kCmdSwapDepth = 0x52064b8, kCmdClearTexture = 0x5206458, kCmdClearDepth = 0x5206478;

// An entry of the graph's kept list, and the engine's texture in it: `texture` points to an object whose
// first pointer is the d3d one.
constexpr size_t kKeptSize = 0x68, kKeptName = 0x00, kKeptType = 0x4c, kKeptTexture = 0x58;
constexpr uint64_t kLinearDepthName = 0xca970354dafdca24;  // FNV-1a of "lineardepthcopy"
constexpr th::stereo_common::RowsTexture kD3dTexture{.width = 0x00, .height = 0x04, .flags = 0x2c, .untracked = 0x40, .resource = 0x58,
                                                     .holder = 0x30, .in_place = 0x30, .value = 8};

// Used by more than one file.
// The queue the engine renders on. The swapchain's may be another: Streamline makes the swapchain when frame generation is on.
constexpr uintptr_t kQueue = 0x5ed76a8;  // object with the ID3D12CommandQueue* at +0x10
inline ID3D12CommandQueue* engine_queue() {
  ID3D12CommandQueue* queue = nullptr;
  if (auto* holder = global<const uint8_t*>(kQueue)) memcpy(&queue, holder + 0x10, sizeof queue);
  return queue;
}
// rend::RendererInterface, "apply these settings" (self, settings, force the output mode). The game sends the settings as a packet
// to the renderer's thread; its handler (0x3247850) only calls this, as begin's, renderFrame's and present's do with theirs.
constexpr Target kApply{"apply settings", 0x30174f0, "48 8b c4 55 41 56 48 8d a8 98 fe ff ff 48 81 ec 58 02 00 00"};
constexpr size_t kSelfSettings = 0x5b0, kSettingsSize = 0xdc;  // the ones applied last
constexpr size_t kSelfOutput = 0x654, kSelfRender = 0x664;  // u32 x2 each, in them
// The SDR way to draw a picture: (texture, texture to draw into, 0 = as it is, gamma, dither). `end` uses it.
constexpr Target kDrawGamma{"draw picture (SDR)", 0x3085b20,
                            "48 89 5c 24 08 48 89 74 24 10 c5 fa 11 5c 24 20 57 41 56 41 57 48 81 ec 70 01 00 00 "
                            "41 8b f0 4c 8b f1"};
// (texture): back to the engine's pool
constexpr Target kGiveBack{"give back a texture", 0x2ff9600,
                           "48 85 c9 0f 84 7f 00 00 00 48 89 5c 24 10 48 89 6c 24 18 48 89 74 24 20 57 41 56 41 57 48 83 ec 20 48 8b f1 4c 8b 3d"};

// RenderFrameOptions: 0x2e8 bytes, copied by value into the renderer thread's packet.
constexpr size_t kOptionsSize = 0x2e8;
constexpr size_t kOptWorld = 8, kOptHud = 9, kOptView = 0x10;
// m::View inside it.
constexpr th::stereo_common::MViewLayout kView{0x08, 0x68, 0xc8, 0x148, 0x1c8, 0x248, 0x2d0};
static_assert(kOptView + kView.size <= kOptionsSize);

}  // namespace aberrant
