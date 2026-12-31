#pragma once
// Alan Wake II's engine as Overlap sees it: one executable build, addresses as RVAs, read only.
// How each was established: games/alan-wake-2/feasibility.md (all "static": read in disassembly).
#include <cstddef>
#include <cstdint>
#include <string>

#include "stereo_common/rows.h"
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
constexpr uintptr_t kStorePrevious = 0x222a9d0;  // (render objects*): end of the graph, current transforms -> previous
constexpr uintptr_t kJoinJob = 0x2454100;        // (job system*, job handle*): called, not hooked
constexpr uintptr_t kRollCamera = 0x21befc0;     // (rend::View*): previous camera = current; called, not hooked
// For both eyes in one picture (STEP3.md, "Both eyes in one picture"). The UI's and the rectangle's are hooked.
constexpr uintptr_t kUiCompose = 0x24be580;    // ui::UIRenderer slot 3 (self, d3d texture*, unused, hdr): UI over the picture
constexpr uintptr_t kDrawShapes = 0x2208f70;   // (shape engine*, int when): draws the update's queued shapes of 0 the world, 1 under, 2 over the UI. Hooked
constexpr uintptr_t kViewport = 0x20404b0;     // (context*, x, y, w, h, near, far)
constexpr uintptr_t kSetRect = 0x2040900;      // (context*, D3D12 viewport*): where every viewport ends up, kViewport by a jump
constexpr uintptr_t kEndViewportReturn = 0x2239c0e;  // after the end's call of kViewport (code, in kEnd)
constexpr uintptr_t kScissor = 0x2040530;      // (context*, left, top, right, bottom)
constexpr uintptr_t kBindTargets = 0x2025540;  // (targets*, 0)
constexpr uintptr_t kCopy = 0x2367e50;         // (copy program*, d3d texture*, -, -, w, h): over the whole viewport
constexpr uintptr_t kPoolGet = 0x2227350;      // (pool*, desc*, name, pooled texture**)
constexpr uintptr_t kPoolRelease = 0x22271d0;  // (pool*, pooled texture*)
// Effects that a render uses up (STEP3.md, "Effects that only the first render draws"). Both hooked.
constexpr uintptr_t kFlares = 0x2364b10;       // (engine*, view count, List*)
constexpr uintptr_t kDrawQueries = 0x22d08f0;  // (engine*, List*): occlusion queries; empties its command list first
constexpr uintptr_t kResetBatches = 0x1356a30;  // (batch table*): empties it. Called, not hooked
constexpr uintptr_t kVideos = 0x21c18f0;        // (VideoStreamerFactory*, u8 location, float seconds): next pictures. The world's have location 1
constexpr uintptr_t kTimelineCameras = 0x1e18ca0;  // coregame::timelinecamera::update_cameras (entity*, world, world, time*, share*)
constexpr uintptr_t kClearKept = 0x22cc7b0;        // (kGraph): empties the kept list, giving its textures back; the engine does at a change of size. Called, not hooked
constexpr uintptr_t kApplySettings = 0x22368e0;    // (RI*, const settings*, u32 flags): copies them to RI+0x5d0
// Half width per eye (half.h). All hooked.
constexpr uintptr_t kSetSizes = 0x226b790;     // (RI*, x, y, output w, h, back buffer w, h, mode): puts sizes into force; from the settings, and in each world render
constexpr uintptr_t kWindowSizes = 0x23a9980;  // (-, list*, u64 count): the same, inlined, for the window's new sizes
constexpr uintptr_t kGraphSizes = 0x1f1a720;   // (query, const u8* enabled, -, sizes*, -): the effect graphs' copy of kGameSizes
constexpr uintptr_t kUiBackdrop = 0x24bf200;   // ui::UIRenderer slot 0 (self, d3d texture*): the picture behind the page; null after
constexpr uintptr_t kUiPaint = 0x24bee40;      // slot 2 (self, w, h, hdr): paints the views. Slot 1 gets kScreenW
// Blurred panels (panels.h). All hooked.
constexpr uintptr_t kUiPaintView = 0x24bf810;   // (self, view*, w, h, hdr): one view of kUiPaint
constexpr uintptr_t kUiExecute = 0x24b47e0;     // ui::UIRendererBackend slot 24 (self, lists of commands, count, constants to write first, count)
constexpr uintptr_t kUiFindTarget = 0x24b7990;  // (self, colour id, depth id, out d3d colour, out d3d depth, out u8: a view's own)
constexpr uintptr_t kUiBind = 0x24b5240;        // (self, slot, d3d texture*, u8, float): a texture for the page's shaders
// What the game knows of its own picture (places.h). All hooked, on game threads.
constexpr uintptr_t kPanning = 0x1ada170;       // bigfish::camerapanning::updateCameraPanning: once an update for the camera of the map or the case board
constexpr uintptr_t kTailCamera = 0x18b3d90;    // bigfish::tailcamera::update (refs*, world, ..): the player's camera, also while another one is shown
constexpr uintptr_t kCursorRay = 0x1a2bfe0;     // the game cursor's updateRaycast (query*, GameCursor*, ..)
constexpr uintptr_t kProject = 0x1dce4a0;       // (out {x, y} 0..1 from the top left, const float world[3], view*, u8 clamp)
constexpr uintptr_t kTooltip = 0x19d93d0;       // syncTooltipPosition (5 arguments): the text that pops up over a piece of evidence
constexpr uintptr_t kPagePosition = 0x4581d0;   // (string* out, const float texels[2]): a place on the page as text
// The page's vertices and indices, ui::UIRendererBackend: (self, id). The maps return memory to write to. Hooked.
constexpr uintptr_t kUiMapVertices = 0x24b9c40, kUiUnmapVertices = 0x24b9c10, kUiMapIndices = 0x24b9770, kUiUnmapIndices = 0x24b9740;
constexpr uintptr_t kUiFindVertices = 0x13ecb50;  // (map*, const int* id): its entry {buffer*, u64 stride}. Called, not hooked
constexpr uintptr_t kUiFindIndices = 0x13ecab0;   // the same: {buffer*}
constexpr uintptr_t kUiFindSlot = 0x13eced0;      // (map*, out {key*, value*}, const int* id): the slot of a set of constants. Called, not hooked
// Ray tracing (rays.h): the scene builder's two calls in each render's scene update (0x22584c0, twin 0x2233b20). Both hooked.
constexpr uintptr_t kRaysPrepare = 0x227ba90;  // (builder*): lists this update's builds and compactions
constexpr uintptr_t kRaysQueue = 0x227b6d0;    // (builder*, fence*): counts the update, starts the jobs that record them
// The textures its denoisers keep from frame to frame, outside the kept list: pointers to pooled ones. Every such global there
// is: each has an exit function that gives it back (0x25f6c50 to 0x2608550). A pass makes the one it misses.
constexpr uintptr_t kRayTextures[] = {
    0x3ae3bf0, 0x3ae3bf8, 0x3ae3c00, 0x3ae3c08, 0x3ae3c10,                       // 0x236c500
    0x3c23388, 0x3c23680, 0x3c23410, 0x3c23ea0, 0x3c23690, 0x3c23658,            // 0x236c500, swapped in pairs at its end
    0x3ae3c40,                                                                   // 0x233a030
    0x3ae39d0, 0x3ae39d8,                                                        // 0x2388e80
    0x3ae3a88,                                                                   // 0x22a7520
    0x3ae39c8,                                                                   // 0x2387b80, 0x2385ff0: m_pColorHistory
    0x3ae3720};                                                                  // 0x238b2f0, one variant of SSAO
// Globals
constexpr uintptr_t kTemporalFrame = 0x39271d4;  // u32, one value for all of a frame
constexpr uintptr_t kFrameCount = 0x3b6f3c0;     // u64
constexpr uintptr_t kCameraCut = 0x38a4962;      // u8
constexpr uintptr_t kPathTracing = 0x38a494e;    // u8: PathTracing::realTimePathTrace runs
constexpr uintptr_t kRtScene = 0x38a494f;        // u8: ray-tracing structures are kept up to date
constexpr uintptr_t kNrd = 0x38a4957;           // u8: the NRD denoiser runs; never with Ray Reconstruction (0x2268550)
// Modes that add up one picture over many frames, for one camera: the path tracer's (0x22c3420) and direct light's (0x22a6db0).
constexpr uintptr_t kPathReference = 0x38a493e, kLightReference = 0x38a494a;  // u8
constexpr uintptr_t kPathReservoirs = 0x3792c90;  // u8, 0 as shipped: ReSTIR GI, whose buffer lasts (RI+0x360, +8; 0x22bf3a0)
constexpr uintptr_t kDeviceCaps = 0x38a6cc8;     // pointer to bytes
constexpr uintptr_t kDirectQueue = 0x38a6ce0;    // the queue all rendering goes to (0x2047d40 gives it for type 0); ID3D12CommandQueue* at kQueueD3d
constexpr uintptr_t kDlssReady = 0x377f29e;      // u8
constexpr uintptr_t kRayRecon = 0x377f29f;       // u8: Ray Reconstruction this frame
constexpr uintptr_t kFgMode = 0x377f2c8;         // i32: 0 = the game's frame generation is off
constexpr uintptr_t kFgWanted = 0x3b6ff40;       // i32: DLSS frame generation the settings ask for; becomes kFgMode in the frame
constexpr uintptr_t kSlViewport = 0x377f250;     // u32: Streamline viewport id
// Frame generation (fg.h). The game's copies: pointers to {d3d texture*, u32 width, height, ...}.
constexpr uintptr_t kFgTagPictures = 0x205f2e0;    // (d3d texture*, u8 format): tags depth, motion and the picture without HUD, in each render
constexpr uintptr_t kFgSetOptions = 0x2062590;     // (): reads the state and sets the options, for one viewport, in each present
constexpr uintptr_t kFgMakeCopy = 0x205fcf0;       // (copy**, name, w, h, u8 format): anew where null or different; for kFgTagged
constexpr uintptr_t kFgHolderEnd = 0x11cd9f0;      // (copy**): frees the copy, leaves the pointer. Called, not hooked
constexpr uintptr_t kSlSetTag = 0x2615308;         // import of slSetTag
constexpr uintptr_t kSlFrameToken = 0x377f268;     // sl::FrameToken*: one per update
constexpr uintptr_t kFgTagged = 0x377f2e0;         // the HUD-less picture it tags; the end of the frame draws it, once per update
constexpr uintptr_t kFgHudless = 0x377f2d8, kFgDepth = 0x377f2e8, kFgMotion = 0x377f2f0, kFgDistortion = 0x377f2f8;
constexpr uintptr_t kFgGetState = 0x3bb31b8, kFgSendOptions = 0x3bb31d0;  // Streamline's functions, once the game has asked for them
constexpr uintptr_t kAaMode = 0x38a6fa8;         // i32: 0 off, 2 DLSS, 3 FSR, 4 no jitter
constexpr uintptr_t kRenderW = 0x3ae46a0, kRenderH = 0x3ae46a4;  // i32
constexpr uintptr_t kOutputW = 0x3ae46b8, kOutputH = 0x3ae46bc;  // i32
constexpr uintptr_t kScreenW = 0x3ae4680;        // i32: the back buffer's; + 4 its height
constexpr uintptr_t kPage = 0x38a4ac8;           // pointer; i32 {w, h} of the page's texels at +0x40
constexpr uintptr_t kGameSizes = 0x377e7f8;      // i32 {w, h} of render, post effects, output: the game side's own, written by 0x1f266d0
// Where the picture's shape comes from the output's width: "convert to float" with kOutputW, 8 bytes. The lens and the cinematic
// bars (0x223d930), the angle of view for wide screens (0x2237cf0). half.cpp points them to a number behind the end of .data
// (0x3c289d8), in its last page.
struct ShapeRead { uintptr_t at; uint8_t op[4]; };
constexpr ShapeRead kShapeReads[] = {
    {0x223da28, {0xc5, 0xf2, 0x2a, 0x0d}}, {0x223dd44, {0xc5, 0xfa, 0x2a, 0x05}}, {0x2237e99, {0xc5, 0xf2, 0x2a, 0x0d}}};
constexpr uintptr_t kShapeWidth = 0x3c28ff0;
// Globals the two-eye render uses (STEP3.md)
constexpr uintptr_t kHistoryReset = 0x3b6f3cb;  // u8: this render resets DLSS and its like, then clears it
constexpr uintptr_t kModeChanged = 0x3b6f7e7;   // u8: anti-aliasing mode or size changed; the render uses it up
constexpr uintptr_t kNoShapeText = 0x38a4932;   // u8: 1 = kDrawShapes adds no debug text of its own
// The pause menu's background is kept divided by the first and drawn times the second, both with HDR only (0x223b1e1, 0x223b571).
constexpr uintptr_t kPaperWhite = 0x375016c, kMenuWhite = 0x375578c;  // float: RI+0x658, +0x65c of the settings (0x22368e0)
constexpr uintptr_t kHdrOn = 0x38a48d2;         // u8
constexpr uintptr_t kGraph = 0x3ae3a58;         // the render graph
constexpr uintptr_t kKeptTextures = kGraph + 0x18;  // {pointer, u32 count, u32 capacity}
constexpr uintptr_t kJobSystem = 0x392f370;     // pointer
constexpr uintptr_t kLodJob = 0x38a6fb8;        // job handle
constexpr uintptr_t kTexturePool = 0x38a6f90;   // pointer
constexpr uintptr_t kEffectEngine = 0x3927248;  // rend::GfxGraphEngine*
constexpr uintptr_t kNameKinds = 0x377f450;     // u32 by shader name: 5 = a texture the shader writes
// Vtables of the effect engine's commands
constexpr uintptr_t kCmdDispatch = 0x332d0d8, kCmdDispatches = 0x332d138, kCmdSwapTexture = 0x332ceb8, kCmdSwapDepth = 0x332ccd8,
                    kCmdClearTexture = 0x332ced8, kCmdClearDepth = 0x332cd88, kCmdDrawToTexture = 0x332cfa0;
}  // namespace rva

// rend::RendererInterface members
constexpr size_t kRiTlasBuilder = 0x310;  // rend::RaytracingTopLevelBuilder*
constexpr size_t kRiMainView = 0x598;     // rend::View*, which starts with an m::View
constexpr size_t kRiShadowHistory = 0x438;  // pooled texture*, last frame's filtered shadows
constexpr size_t kRiVolumetric = 0x110;     // rend::VolumetricLight*; its history, a pooled texture*, is at +0x10
constexpr size_t kVolumetricHistory = 0x10, kVolumetricCamera = 0x40;
constexpr size_t kRiPicture = 0x448;        // pooled texture*: the finished picture; the HUD and the end of the frame use it
constexpr size_t kRiPauseAsked = 0x428, kRiPauseShow = 0x429, kRiPauseKept = 0x430;  // u8, u8, pooled texture*: the pause menu's background
constexpr size_t kRiPictureFormat = 0x488;  // u8: of the picture the HUD call makes without a world
constexpr size_t kRiPictureOwned = 0x460;   // u8: the HUD made it (no world), the end of the frame gives it back
constexpr size_t kRiCopy = 0x130;           // the copy program's object
constexpr size_t kCopyObject = 0x20, kCopyColour = 0x08;  // of it kCopy reads {program, float[4] the picture is multiplied by, float}

constexpr size_t kRiSettings = 0x5d0;       // the applied settings
// i32 but Ray Reconstruction (u8); 0 = off. Named by the writer of renderer.ini (0x12c38e0): m_ePTQuality, m_eSSAAMethod,
// m_eHdrQuality, m_DLSSRR, m_eDLSSFGMode, m_eFSRFGMode.
constexpr size_t kSettingsSize = 0xbc, kSetPathTracing = 0x60, kSetUpscaler = 0x68, kSetHdr = 0x74, kSetRayRecon = 0x7c, kSetDlssFg = 0x80,
                 kSetFsrFg = 0x84;
constexpr size_t kSetOutputW = 0xa0, kSetRenderW = 0xa8;  // u32, each followed by its height
constexpr size_t kWindowEntry = 0x20, kWindowOutput = 0x0c, kWindowBuffer = 0x14;  // i32 widths in a list of kWindowSizes

// A pooled texture: {d3d texture*, u32 width, height, mips, u8 format}. The d3d one starts with its size and has its format too.
constexpr size_t kPooledW = 0x08, kPooledH = 0x0c, kPooledFormat = 0x14, kD3dFormat = 0x18;
// ui::UIRenderer's views, a std::map. Of a node: is it the end; is the view shown; its kind (0 = over the whole screen); its texture.
constexpr size_t kUiViews = 0x20, kNodeEnd = 0x19, kNodeShown = 0x38, kNodeKind = 0x8c, kNodeTexture = 0x98;

constexpr size_t kNodeView = 0x28;  // the view inside its node, which kUiPaintView gets
// ui::UIRendererBackend: the picture behind the page and the id the page knows it by (0x24b4ee0); pipeline, stencil value, size of
// the target, what to resolve.
constexpr size_t kBackendBackdrop = 0xcb8, kBackendBackdropId = 0xcc0, kBackendState = 0x20, kBackendStateSize = 0x5c - 0x20;

// Its buffers: the maps kUiFindVertices and kUiFindIndices look in; in a buffer u64 {size of an element, bytes}. The map of kUiFindSlot.
constexpr size_t kBackendVertices = 0x150, kBackendIndices = 0x178, kBufferElement = 0x08, kBufferBytes = 0x10, kBackendSlots = 0x1a0;

// tailcamera::update's refs {.., CameraView*, .., u64 index}; a CameraView is 0x40 bytes, floats {right, up, forward, position}.
constexpr size_t kTailViews = 0x08, kTailIndex = 0x18, kCameraViewSize = 0x40, kCameraViewPos = 0x24;
// GameCursor: float {x, y} 0..1; the thing under it {u8, float world[3], float metres}; u8: it is shown.
constexpr size_t kCursorX = 0x04, kCursorHit = 0x64, kCursorHitPlace = 0x68, kCursorOn = 0x10c;
constexpr size_t kPageW = 0x40;

// An entry of the kept list; its texture is a pooled one, whose first word is the d3d texture.
constexpr size_t kKeptSize = 0x70, kKeptKind = 0x54, kKeptTexture = 0x60;  // kind u32, 0 = a texture; +0 the name's hash
constexpr uint64_t kLinearDepthName = 0xca970354dafdca24;                  // FNV-1a of "lineardepthcopy"
constexpr th::stereo_common::RowsTexture kD3dTexture{.width = 0x00, .height = 0x04, .flags = 0x28, .untracked = 0x50, .resource = 0x70,
                                                     .holder = 0x40, .in_place = 0x30, .value = 0x18};
// The timeline camera's entity: an array of {cameras*, u32 count}, and which one is this player's.
constexpr size_t kTimelineCameras = 0x10, kTimelineIndex = 0x20;

// The texture pool: an SRW lock with owner thread and depth, then the list.
constexpr size_t kPoolLock = 8, kPoolOwner = 0x10, kPoolDepth = 0x14, kPoolList = 0x18, kPoolCount = 0x20;
constexpr size_t kEntrySize = 0x68, kEntryDesc = 8, kDescSize = 0x30, kEntryUsed = 0x38;
// What kBindTargets takes: a count, then the d3d textures, and the depth.
constexpr size_t kTargetsSize = 0x118, kTargetsTextures = 0xc8, kTargetsDepth = 0x108;
// The renderer's thread-local block: the exe's TLS slot 0. The device context is inside it.
constexpr size_t kTlsReady = 0x70, kTlsContext = 0x467f0;
constexpr size_t kContextDepth = 0xaf0;  // d3d texture*: the bound depth
constexpr size_t kContextRect = 0xa84;  // float x, y, w, h, near, far: the viewport

// rend::GfxGraphEngine: lists {pointer, u32 count, u32 capacity} of commands. All of them; those that draw into a
// render pass; particle draws. The declaration empties the first, the recording the other two.
constexpr size_t kEffectLists[] = {0x28, 0x38, 0x48};
constexpr size_t kParticleCount = 0x938;  // u32 of a particle draw: handles so far, the recording adds to it
// Its draw list, filled by the recording and used by the declaration's pass: {batch table*, first entry*, u32 count, ?, u32}.
// The entries live in a scratch allocator that the next render reuses; the engine empties such a list with the three zeros
// and kResetBatches (0x22d0926, 0x2340e60).
constexpr size_t kParticleDraws = 0x330, kDrawsFirst = 0x08, kDrawsCount = 0x10, kDrawsOther = 0x20;
// Its table of textures; a handle is {u16 index, u16 generation}, index 0 = none.
constexpr size_t kGfxEntries = 0x78, kGfxCount = 0x80, kGfxEntrySize = 0x78, kGfxType = 0x68, kGfxGeneration = 0x70;
constexpr uint8_t kGfxTexture = 1, kGfxDepth = 2;               // 4 and 5 are the engine's own; 3 isn't read
constexpr size_t kGfxTextureLife = 0x18, kGfxDepthLife = 0x08;  // u32: 1 = kept from frame to frame
constexpr int32_t kNameLimit = 0x2400;

// A lens flare: ring of brightness samples {u64 index, u64 held}, {int on, float fade}, the frame it was last seen in,
// and its two occlusion queries.
constexpr size_t kFlareRing = 0x48, kFlareFade = 0x68, kFlareSeen = 0x8c, kFlareQueries[] = {0x38, 0x40};
// An occlusion query: results drawn and read so far (u64), four in flight; the last result and the update that read it (u32).
constexpr size_t kQueryDrawn = 0x00, kQueryRead = 0x08, kQueryPixels = 0x80, kQueryPolled = 0x84;

// Owners of jobs that the end of the frame joins, and the handle in each
constexpr struct { size_t owner, handle; } kRiJobs[] = {{0x200, 0x2a8}, {0x1a8, 0x628}, {0x1e8, 0x60}};
// rend::RaytracingTopLevelBuilder members, as the last scene update left them
constexpr size_t kTlasStaticBuilds = 0x308;   // u32
constexpr size_t kTlasCompactions = 0x318;    // u32
constexpr size_t kTlasSkinnedBuilds = 0x4c0;  // u32
constexpr size_t kTlasUpdates = 0x520;        // u64, counts updates (compaction is timed in these)
constexpr size_t kQueueD3d = 0x10;            // 0x2047d00 signals it, 0x2047cc0 waits on it
constexpr size_t kCapsClusters = 0xaf;        // u8 of kDeviceCaps: NVIDIA's cluster structures are in use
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

template <typename T>
T* global_at(uintptr_t rva);  // null unless build().known

// A function above to call: its address if the build and its signature match, else null (logged).
void* function(uintptr_t rva);

// Hook a function above once the build and its signature match. Logs the result either way.
bool install(uintptr_t rva, void* detour, void** original);

// "sl.interposer.dll+0x1234" for an address in a loaded module, else the bare address.
std::string module_of(const void* p);

}  // namespace overlap
