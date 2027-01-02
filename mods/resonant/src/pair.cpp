#include "pair.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <optional>
#include <utility>

#include "closeup.h"
#include "core/config.h"
#include "core/hook.h"
#include "core/hyprland.h"
#include "core/lab.h"
#include "core/log.h"
#include "core/present.h"
#include "core/quiver.h"
#include "culling.h"
#include "effects.h"
#include "feedback.h"
#include "engine.h"
#include "fg.h"
#include "half.h"
#include "markers.h"
#include "flames.h"
#include "flares.h"
#include "game.h"
#include "probe.h"
#include "rays.h"
#include "stereo_common/options.h"
#include "stereo_common/output.h"

namespace aberrant {
namespace {

using namespace th;
using namespace th::stereo_common;

// --- functions (feasibility.md section 12) -------------------------------------------------------------
// end: its clear of the back buffer, and the three ways it draws the finished picture into it.
constexpr Target kClear{"clear target", 0x1d714a0,
                        "48 89 5c 24 08 48 89 74 24 10 57 48 83 ec 30 48 83 7a 68 00 49 8b f0 48 8b da 48 8b f9 74 32"};
constexpr Target kBind{"bind targets", 0x1d70540,
                       "48 8b c4 48 89 58 08 48 89 68 10 48 89 70 18 57 41 54 41 55 41 56 41 57 48 81 ec 90 01 00 00 "
                       "48 8b 32"};
constexpr Target kDrawColour{"draw picture (SDR, colour settings)", 0x31e1180,
                             "48 83 ec 38 8b 42 04 45 33 c9 89 44 24 28 45 33 c0 8b 02 89 44 24 20 e8 ?? ?? ?? ?? "
                             "48 83 c4 38 c3"};
constexpr Target kDrawHdr{"draw full screen", 0x3085040,
                          "40 53 48 83 ec 30 e8 ?? ?? ?? ?? 48 8b 15 ?? ?? ?? ?? 48 8b d8 48 8b 08 e8"};
// Called only: the engine's device context, viewport and scissor; marks of the views already culled.
constexpr Target kContext{"device context", 0x1d9f9c0,
                          "40 53 48 83 ec 20 65 48 8b 04 25 58 00 00 00 8b 0d ?? ?? ?? ?? 48 8b 1c c8 b8 e0 e3 03 00"};
constexpr Target kViewport{"set viewport", 0x1d70ce0,
                           "48 81 ec e8 00 00 00 c5 f8 57 c0 c5 f0 57 c9 c5 fa 2a c2 c4 c1 72 2a c8 c5 fa 11 81 28 09"};
constexpr Target kScissor{"set scissor", 0x1d70c40,
                          "48 89 5c 24 08 48 89 74 24 10 57 48 81 ec b0 00 00 00 8b 84 24 e0 00 00 00 48 8d 7c 24 40"};
constexpr Target kCullReset{"forget culled views", 0x309e7d0,
                            "45 33 d2 4c 8b c9 41 8b c2 39 41 20 76 2c 66 90 49 8b 49 18 8b d0 ff c0 4c 69 c2 a0 05 00"};
// Once per update: previous object transforms (two stores), and the UI's painting of its views.
constexpr Target kStoreObjects{"updatePreviousLocalToWorld", 0x3000100,
                               "40 53 55 56 57 41 54 41 55 41 56 41 57 48 83 ec 68 48 8b f1 c6 84 24 b0 00 00 00 00"};
constexpr Target kStoreOthers{"second previous-transform store", 0x321f900,
                              "48 89 5c 24 08 44 8b 1d ?? ?? ?? ?? 33 db 44 8b d3 4d 85 db 74 4f"};
constexpr Target kPaintUi{"paint UI views", 0x353e040,
                          "48 89 5c 24 20 44 89 44 24 18 89 54 24 10 55 56 57 41 54 41 55 41 56 41 57 48 83 ec 60"};
// (self, output w, h, back buffer w, h, window mode, DLSS FG count, FSR FG). Runs when settings are applied
// and in every renderFrame before anything reads them; makes the swapchain for the frame generation asked for.
constexpr Target kSwapchainMode{"swapchain mode", 0x3018de0,
                                "48 89 5c 24 10 48 89 6c 24 18 48 89 74 24 20 57 41 54 41 55 41 56 41 57 48 83 ec 60 "
                                "41 8b f1 45 8b e0 44 8b ea 48 8b d9"};
// Checked only: the code whose data the pair keeps for the second call.
constexpr Target kKeepBuffer{"begin's per-frame constants", 0x300f020,
                             "49 8b 85 90 04 00 00 c5 f8 11 00 49 8b 85 90 04 00 00 48 89 05 df 35 16 03"};
constexpr Target kPushFence{"push frame fence", 0x1d575b0,
                            "48 89 5c 24 08 48 89 74 24 10 57 48 83 ec 50 e8 4c 06 00 00 48 89 44 24 30 33 d2 48 8d 4c 24 20 e8"};
constexpr Target kFreeFrames{"free finished frames", 0x1d57700,
                             "48 89 5c 24 10 48 89 6c 24 18 48 89 74 24 20 57 41 56 41 57 48 83 ec 20 33 f6 39 35 78 fc 17 04"};
constexpr Target kTaa{"TAA", 0x2fa9b70, "48 8b c4 4c 89 40 18 48 89 50 10 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 98 fd ff ff"};
constexpr Target kVolumeMake{"volume lighting", 0x2f20e00,
                             "48 8b c4 48 89 50 10 48 89 48 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 98 fd ff ff"};
constexpr Target kVolumeFilter{"volume lighting filter", 0x2f232d0,
                               "48 8b c4 48 89 50 10 53 56 57 41 54 41 55 41 56 41 57 48 81 ec d0 0e 00 00"};
constexpr Target kLightBlur{"volumetric light blur", 0x2f20350,
                            "48 8b c4 53 56 57 41 54 41 55 41 56 41 57 48 81 ec 10 02 00 00 c5 f8 29 70 b8"};
constexpr Target kEffectsDeclare{"declare effects", 0x31b0eb0,
                                 "48 89 54 24 10 48 89 4c 24 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8d 6c 24 e1 48 81 ec "
                                 "c8 00 00 00 4c 8b fa 4c 8b d1"};
constexpr Target kEffectsRecord{"record effects", 0x31b1380,
                                "48 8b c4 48 89 58 10 48 89 68 18 48 89 70 20 57 41 54 41 55 41 56 41 57 48 81 ec 50 01 00 "
                                "00 4c 8b fa 4c 8b e9"};
// Decode and show the next picture of the videos on things in the world, and of those in the HUD: (self, seconds of
// game time, of real time, which ones).
constexpr Target kVideosWorld{"world videos", 0x2f2cc70,
                              "40 53 48 81 ec 80 00 00 00 80 3d ?? ?? ?? ?? 00 48 8b d9 c5 f8 29 74 24 70 c5 f8 29 7c 24 60"};
constexpr Target kVideosHud{"HUD videos", 0x2f2cd90,
                            "80 3d ?? ?? ?? ?? 00 74 21 4c 8b 41 10 8b 41 18 49 8d 14 c0 4c 3b c2 74 11"};

// End empties the shape engine's queues: the shapes the update queued, such as the game's fades to and from black, and
// those each render adds.
constexpr Target kShapesClear{"clear shapes", 0x2fce650,
                              "48 89 5c 24 08 48 89 6c 24 18 48 89 74 24 20 57 41 56 41 57 48 83 ec 20 48 8d 71 78 bd 0e 00 00 00"};

// --- state ---------------------------------------------------------------------------------------------
constexpr char kLastStage = 'f', kDefaultStage = 'e';  // f hasn't run in the game yet
std::atomic<char> g_stage{kDefaultStage};
std::atomic<bool> g_ready{false};                  // hooked
std::atomic<Output> g_layout{Output::hsbs};        // what the back buffer really allows
std::atomic<uint64_t> g_pairs{0}, g_mono{0}, g_tripped_at{0};
std::atomic<uint32_t> g_first_ms{0}, g_second_ms{0};  // longest calls since the mode was chosen
std::atomic<uint32_t> g_draw_gamma{0}, g_draw_colour{0}, g_draw_hdr{0}, g_clears_skipped{0}, g_stores_skipped{0},
    g_paints{0}, g_paints_skipped{0}, g_restarts{0}, g_fences_dropped{0}, g_resets_repeated{0}, g_undrawn{0},
    g_videos_skipped{0}, g_shapes_again{0};
std::atomic<bool> g_frame_gen{false};  // DLSS or FSR frame generation is on as of this update, and 3D has to do without
std::string g_fg_reason;               // why, if stereo.frame_gen is on (the renderer's thread only)
std::atomic<uint32_t> g_fg_refused{0};
std::atomic<bool> g_no_halves{false};  // end doesn't draw the way we know: the game's own picture

std::mutex g_why_mu;
std::string g_why, g_trip;  // why the last update has no pair; why there will be none for the rest of the run

// The call in progress: 0 = the update's only one, 1 = first eye (left), 2 = second.
std::atomic<int> g_eye{0};
std::atomic<bool> g_own_state{false};  // stage d: each eye keeps its own history

// Used by the renderer's thread only.
struct EyeState {
  uint8_t previous[kViewPreviousSize];
  uint64_t jitter;
};
EyeState g_state[2];
EngineList g_other{};   // the graph's kept textures of the eye that isn't rendering: moved between eyes, never copied
void* g_other_ssao[4]{};  // and its ambient occlusion histories
constexpr size_t history_bytes() {
  size_t n = 0;
  for (const History& h : kHistories) n += h.bytes;
  return n;
}
uint8_t g_other_histories[history_bytes()];
bool g_history_reset = false;  // the first call reset the histories (settings changed)
Parts g_parts;          // of this update
uint32_t g_shapes[kShapeQueues][std::size(kShapeCounts)];  // how much the update had queued, before the first render
bool g_painted = false;  // the UI, in this pair
bool g_live = false;    // both g_state are of the update just before
bool g_was_pair = false, g_world_seen = false;
uint32_t g_sizes[5];    // of that update: output, render, upscaler
DWORD g_pair_tick = 0;  // when the last pair was done, until it is presented

constexpr DWORD kSlowMs = 2000, kStallMs = 5000;

void trip(const std::string& why) {
  std::lock_guard lk(g_why_mu);
  if (!g_trip.empty()) return;
  g_trip = why;
  TH_LOG("stereo: %s: one picture for both eyes until stereo.mode is set again", why.c_str());
}

// What the config says, read once per update: a change between the two calls waits for the next update.
struct Now {
  Options o;
  char stage = '0';
  bool pair = false;    // both eyes are wanted
  bool packed = false;  // the picture may go into halves; settle_packing decides
};
Now now_from_config() {
  Now n{options(), g_stage, false, false};
  if (!g_ready) return n;
  n.pair = n.o.mode == Mode::sbs;
  // Frame generation the game's way takes one full-width frame, so unless each eye has its own (fg.h) it gets
  // the game's own picture. A swapchain made twice as wide has no such picture: both halves, always, and
  // no frame generation (hk_swapchain_mode).
  bool halves = n.pair && n.stage >= 'b' && !g_no_halves && !g_frame_gen;
  n.packed = g_layout == Output::sbs || halves;
  return n;
}
// Tell the display (window tag) and Quiver's overlay how the picture is packed. Nothing before the first
// packed picture, so the mod leaves the window alone while 3D is off.
void announce(bool packed) {
  static bool said = false;
  if (packed == said) return;
  said = packed;
  const char* name = output_name(g_layout);
  hypr_set_window_tag(packed ? std::string("stereo-") + name : "");
  quiver_stereo_layout(packed ? name : "mono");
  if (!packed) TH_LOG("stereo: one picture again: the window's 3D tag is taken off");
}
Now g_now;  // the renderer's thread only
std::atomic<bool> g_packed{false};  // what the last update did, for the log and the lab

// Halves from the first pair on, and none as soon as 3D is off or refused: the display and Quiver are told the same
// in the same update. Between two pairs a loading screen or a menu without the world keeps them (one picture, twice),
// and so does a hiccup of a few updates. A swapchain made twice as wide is always in halves.
constexpr int kHiccup = 10;
void settle_packing(const std::string& why, bool refused) {
  static int without = 0;
  if (g_layout != Output::sbs && !why.empty()) {
    without = why == "-" ? 0 : without + 1;
    if (!g_packed || refused || without > kHiccup) g_now.packed = false;
  } else {
    without = 0;
  }
  g_packed = g_now.packed;
  announce(g_now.packed);
}

// Why this update can't be a pair; empty if it can. "-" = nothing worth a log line. `refused`: it stays that way
// until somebody changes a setting.
std::string refusal(const Frame& f, bool* refused) {
  *refused = true;
  {
    std::lock_guard lk(g_why_mu);
    if (!g_trip.empty()) return g_trip;
  }
  const bool pt = global<uint8_t>(kPathTracing), rt = global<uint8_t>(kRayTracing), rr = global<uint8_t>(kSlFlags + 7);
  if ((pt || rt || rr) && !rays_allowed()) {
    std::string what = pt ? "path tracing" : rt ? "ray tracing" : "";
    if (rr) what += what.empty() ? "Ray Reconstruction" : " with Ray Reconstruction";
    what += " is on in the game's display settings: ";
    return what + (rays_wanted() ? "the mod can't draw it for both eyes in this session (the lines before say why). For 3D, turn it off there"
                                 : "for 3D, turn on \"Ray tracing in both eyes\" in the mod's options (ray_tracing = 1 in aberrant.ini), or turn it off there");
  }
  // One instance for the whole engine (raytracing.md section 4).
  if (global<uint8_t>(kNrd) && rt) return "ray tracing uses the NRD denoiser: 3D doesn't work with that. Turn on Ray Reconstruction in the game's display settings";
  if (g_frame_gen && g_fg_reason == kFgWaits) return "frame generation is on, and the game is still starting it: 3D follows by itself";
  if (g_frame_gen)
    return g_fg_reason.empty() ? "frame generation is on in the game's display settings: for 3D, turn on \"Frame generation in 3D\" in the mod's options "
                                 "(frame_gen = 1 in aberrant.ini), or turn it off there"
                               : "frame generation is on in the game's display settings, and 3D can't go with it: " + g_fg_reason;
  *refused = false;
  if (!f.options[kOptWorld] || g_now.stage == '0' || !g_world_seen) return "-";
  if (!global<void*>(kFrameBuffer)) return "this update has no per-frame constants";
  if (!eye_ready(f.options)) return "the camera isn't one we know";
  return {};
}

void say_why(const std::string& why) {
  std::lock_guard lk(g_why_mu);
  if (why == g_why) return;
  g_why = why;
  static int said = 0;
  if (!why.empty() && why != "-" && why != g_trip && said++ < 30) TH_LOG("stereo: no 3D: %s", why.c_str());
}

template <typename T>
T field(const void* object, size_t offset) {
  T v;
  memcpy(&v, static_cast<const uint8_t*>(object) + offset, sizeof v);
  return v;
}

// --- frame generation ------------------------------------------------------------------------------------
uint32_t& field(void* self, size_t at) { return *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(self) + at); }

// The settings are known before the frame, Streamline's own switch only follows during it.
bool frame_gen_on(void* self) {
  return field(self, kSelfDlssFg) || field(self, kSelfFsrFg) || global<uint32_t>(kFgActive);
}

// While the back buffer is twice as wide, frame generation stays off, whatever the settings say: at launch
// and when it is switched on later. The game does the same itself when DLSS isn't in use.
void (*o_swapchain_mode)(void*, int, int, int, int, int, int, int);
void hk_swapchain_mode(void* self, int w, int h, int bw, int bh, int window, int dlss, int fsr) {
  if (g_layout == Output::sbs && (dlss || fsr || field(self, kSelfDlssFg) || field(self, kSelfFsrFg) || global<uint32_t>(kFgCount))) {
    dlss = fsr = 0;
    field(self, kSelfDlssFg) = field(self, kSelfFsrFg) = 0;
    set_global<uint32_t>(kFgCount, 0);
    set_global<uint8_t>(kFgDynamic, 0);
    if (!g_fg_refused++)
      TH_LOG("stereo: frame generation is on in the game's settings, but doesn't work with full side-by-side: it is kept "
             "off (for frame generation, use half side-by-side with 3D off, and restart)");
  }
  o_swapchain_mode(self, w, h, bw, bh, window, dlss, fsr);
}

// --- end: each picture into its half ---------------------------------------------------------------------
// End binds the back buffer, clears it, sets the viewport and draws once. The drawing function may bind
// the target again, which resets viewport and scissor, so the half is set before it and after each bind.
std::atomic<DWORD> g_end_tid{0};  // the thread inside a packed end
bool g_end_first, g_end_second, g_drawing, g_drawn, g_cleared;
int g_half;

bool in_end() {
  DWORD t = g_end_tid.load(std::memory_order_relaxed);
  return t && t == GetCurrentThreadId();
}

void set_half(void* ctx) {
  Rect r = output_half(g_layout, g_half, global<int32_t>(kBackBufferSize), global<int32_t>(kBackBufferSize + 4));
  target_fn<void (*)(void*, int, int, int, int, float, float)>(kViewport)(ctx, r.x, r.y, r.w, r.h, 0, 1);
  target_fn<void (*)(void*, int, int, int, int)>(kScissor)(ctx, r.x, r.y, r.x + r.w, r.y + r.h);
}

void (*o_clear)(void*, void*, const float*, bool);
void hk_clear(void* ctx, void* target, const float* colour, bool all) {
  if (in_end() && !g_cleared) {
    g_cleared = true;
    if (g_end_second) {  // the first eye is already there
      g_clears_skipped++;
      return;
    }
  }
  o_clear(ctx, target, colour, all);
}

void (*o_bind)(void*, void*, void*);
void hk_bind(void* ctx, void* targets, void* depth) {
  o_bind(ctx, targets, depth);
  if (in_end() && g_drawing) set_half(ctx);
}

// Run end's one drawing call for the half it belongs to, or for both.
template <typename Draw>
void draw_halves(std::atomic<uint32_t>& counter, Draw draw) {
  if (!in_end() || g_drawing || g_drawn) return draw();
  counter++;
  g_drawing = true;
  for (g_half = 0; g_half < 2; g_half++) {
    if ((g_end_first && g_half == 1) || (g_end_second && g_half == 0)) continue;
    set_half(*target_fn<void** (*)()>(kContext)());
    draw();
  }
  g_drawing = false;
  g_drawn = true;  // what follows is frame generation's copy, not the back buffer
}

void (*o_draw_gamma)(void*, void*, int, float, char);
void hk_draw_gamma(void* src, void* dst, int mode, float gamma, char dither) {
  draw_halves(g_draw_gamma, [&] { o_draw_gamma(src, dst, mode, gamma, dither); });
}
void (*o_draw_colour)(void*, void*);
void hk_draw_colour(void* settings, void* src) {
  draw_halves(g_draw_colour, [&] { o_draw_colour(settings, src); });
}
void (*o_draw_hdr)();
void hk_draw_hdr() {
  draw_halves(g_draw_hdr, [] { o_draw_hdr(); });
}

// --- once per update ---------------------------------------------------------------------------------------
void (*o_store_objects)(void*);
void hk_store_objects(void* self) {
  if (g_eye == 1 && g_own_state && !g_parts.stores) g_stores_skipped++;
  else o_store_objects(self);
}
void (*o_store_others)();
void hk_store_others() {
  if (g_eye == 1 && g_own_state && !g_parts.stores) g_stores_skipped++;
  else o_store_others();
}
void (*o_paint_ui)(void*, int, int, int, char);
void hk_paint_ui(void* self, int a, int b, int c, char d) {
  if (g_eye == 2 && g_painted && !g_parts.ui_paint) {  // its queue is empty: the first eye's call painted, this one only composites
    g_paints_skipped++;
    return;
  }
  g_painted = true;
  g_paints++;
  o_paint_ui(self, half_paint_width(self, a), b, c, d);
}

// The second render draws the update's shapes too, so the first one's end only takes back what its own render added.
// What is to be freed after drawing (the list at +0x70) waits for the second end.
uint8_t* shape_queue(void* engine, int i) { return static_cast<uint8_t*>(engine) + size_t(i) * kShapeQueueSize; }
void shapes_begin(void* self) {
  auto* engine = field<uint8_t*>(self, kSelfShapes);
  if (!engine) return;
  for (int i = 0; i < kShapeQueues; i++)
    for (size_t k = 0; k < std::size(kShapeCounts); k++) g_shapes[i][k] = field<uint32_t>(shape_queue(engine, i), kShapeCounts[k]);
}
void (*o_shapes_clear)(void*);
void hk_shapes_clear(void* engine) {
  if (g_eye != 1 || !g_parts.shapes) return o_shapes_clear(engine);
  for (int i = 0; i < kShapeQueues; i++) {
    uint8_t* q = shape_queue(engine, i);
    if (!q[0]) continue;
    for (size_t k = 0; k < std::size(kShapeCounts); k++)
      if (field<uint32_t>(q, kShapeCounts[k]) > g_shapes[i][k]) memcpy(q + kShapeCounts[k], &g_shapes[i][k], 4);
    if (g_shapes[i][0]) g_shapes_again++;
  }
}

// Both eyes show the same picture of a video; two steps per update would also play it at double speed.
void (*o_videos_world)(void*, float, float, uint8_t);
void hk_videos_world(void* self, float dt, float real_dt, uint8_t which) {
  if (g_eye == 2 && !g_parts.world_videos) g_videos_skipped++;
  else o_videos_world(self, dt, real_dt, which);
}
void (*o_videos_hud)(void*, float, float, uint8_t);
void hk_videos_hud(void* self, float dt, float real_dt, uint8_t which) {
  if (g_eye == 2 && !g_parts.hud_videos) g_videos_skipped++;
  else o_videos_hud(self, dt, real_dt, which);
}

// --- the pair ------------------------------------------------------------------------------------------------
uint8_t* view_previous(void* self) {
  uint8_t* view;
  memcpy(&view, static_cast<uint8_t*>(self) + kSelfView, sizeof view);
  return view + kViewPrevious;
}
void save(void* self, EyeState& s) {
  memcpy(s.previous, view_previous(self), sizeof s.previous);
  memcpy(&s.jitter, static_cast<uint8_t*>(self) + kSelfJitter, sizeof s.jitter);
}
void load(void* self, const EyeState& s) {
  memcpy(view_previous(self), s.previous, sizeof s.previous);
  memcpy(static_cast<uint8_t*>(self) + kSelfJitter, &s.jitter, sizeof s.jitter);
}
void swap_kept(void* self) {
  if (g_parts.own_kept) {
    EngineList k = global<EngineList>(kGraphKept);
    std::swap(k, g_other);
    set_global(kGraphKept, k);
  }
  if (!g_parts.own_ssao) return;
  // Ambient occlusion keeps this frame's textures and frees the last one's itself, by the frame number,
  // which both eyes share. It makes the ones it misses.
  if (auto* ssao = field<uint8_t*>(self, kSelfSsao)) {
    void* mine[4];
    memcpy(mine, ssao + kSsaoHistory, sizeof mine);
    memcpy(ssao + kSsaoHistory, g_other_ssao, sizeof mine);
    memcpy(g_other_ssao, mine, sizeof mine);
  }
}
void swap_histories(void* self, bool fresh) {
  uint8_t* other = g_other_histories;
  for (const History& h : kHistories) {
    if (auto* o = field<uint8_t*>(self, h.object)) {
      std::swap_ranges(other, other + h.bytes, o + h.at);
      if (fresh && h.bytes == 1) o[h.at] = 0;  // the volumes are of an older pair
    }
    other += h.bytes;
  }
}

// The first call's end queued "this frame is done when the fence is"; the second call still uses the
// frame's memory. Only the second call's entry may free it.
void drop_frame_fence() {
  EngineList list = global<EngineList>(kFrameFences);
  if (!list.list || !list.count) return;
  if (static_cast<FrameFence*>(list.list)[list.count - 1].frame != global<uint32_t>(kFrameNumber)) return;
  set_global<uint32_t>(kFrameFences + 8, list.count - 1);
  g_fences_dropped++;
}

bool sizes_changed() {
  uint32_t now[5] = {global<uint32_t>(kOutputSize), global<uint32_t>(kOutputSize + 4), global<uint32_t>(kRenderSize),
                     global<uint32_t>(kRenderSize + 4), global<uint32_t>(kUpscaler)};
  bool changed = memcmp(now, g_sizes, sizeof now) != 0;
  memcpy(g_sizes, now, sizeof now);
  return changed;
}

void raise(std::atomic<uint32_t>& longest, DWORD ms) {
  if (ms > longest) longest = ms;
}

uintptr_t render_pair(const Frame& f, RenderCall render) {
  Options o = g_now.o;
  const char stage = g_now.stage;
  const uint32_t upscaler = global<uint32_t>(kUpscaler);
  bool own = stage >= 'd';
  if (own && upscaler > 2) {
    static bool said = false;
    if (!std::exchange(said, true))
      TH_LOG("stereo: upscaler %u keeps one history for both eyes: histories are reset every frame (use DLSS or TAA)", upscaler);
    own = false;
  }
  // Changing between e and f in a running pair: the left eye's volumes and TAA pictures would be old.
  const bool split = own && stage >= 'f';
  static bool was_split = false;
  if (std::exchange(was_split, split) != split) g_live = false;
  const uint8_t game_cut = global<uint8_t>(kCutFlag);
  const uint32_t viewport = global<uint32_t>(kSlViewport);
  bool step = false;
  if (stage >= 'c') o.separation_mm = closeup_separation(o, f.options + kOptView, game_cut != 0, &step);
  bool cut = game_cut || !own || !g_live || step;
  markers_pair_begin(o, f.options + kOptView, game_cut != 0, stage >= 'c');
  if (own && !g_live) g_restarts++;
  bool changed = false;
  uintptr_t r = 0;
  void* const frame_buffer = global<void*>(kFrameBuffer);
  const uint8_t scene_reset = global<uint8_t>(kSceneReset);
  std::optional<Effects> effects;
  if (stage >= 'e') effects.emplace(f.self);
  if (own && effects) {
    // Where infinitely far things are, against the game's own picture, in widths of it.
    const double m00 = field<double>(f.options + kOptView, kView.view_to_clip);
    double by[2]{};
    if (o.convergence_m > 0)
      for (int i : {0, 1}) by[i] = m00 * eye_offset_m(o, i ? 1 : -1) / o.convergence_m / 2;
    feedback_begin(f.self, by, o.convergence_m);
    flames_begin(f.self, f.options + kOptView, by, o.convergence_m);
  } else {
    feedback_idle();
  }
  g_history_reset = false;
  flares_begin();
  g_own_state = own;
  g_parts = probe_parts();
  g_painted = false;
  shapes_begin(f.self);
  if (own) rays_pair_begin();
  static int was_cinematic = 0;
  const int cinematic = closeup_signal();
  probe_begin(g_pairs, game_cut || std::exchange(was_cinematic, cinematic) != cinematic);
  for (int eye : {1, 2}) {
    Frame e = f;
    uint8_t* copy = eye_copy(f.options, stage >= 'c' ? eye_offset_m(o, eye == 1 ? -1 : 1) : 0, o.convergence_m);
    if (!(g_parts.hud & eye)) copy[kOptHud] = 0;
    e.options = copy;
    if (own) {
      if (g_live && g_parts.own_view) load(f.self, g_state[eye - 1]);
      swap_kept(f.self);
      rays_swap();
      if (split) swap_histories(f.self, !g_live);
      set_global(kSlViewport, eye == 1 || !g_parts.own_viewport ? viewport : viewport + 1);
    }
    if (eye == 2) {
      void* culling;
      memcpy(&culling, static_cast<uint8_t*>(f.self) + kSelfCulling, sizeof culling);
      if (culling) target_fn<void (*)(void*)>(kCullReset)(culling);
      set_global(kFrameBuffer, frame_buffer);
      set_global(kSceneReset, scene_reset);
      if (g_history_reset) set_global<uint8_t>(kHistoryReset, 1);
      if (scene_reset || g_history_reset) g_resets_repeated++;
      if (effects) effects->again(g_parts.fx_batch);
      feedback_swap();
    }
    // The first call's end cleared the flag; if that call also met a new size, both start over.
    set_global<uint8_t>(kCutFlag, cut || changed ? 1 : game_cut);
    probe_eye(f.self, eye);
    g_eye = eye;
    DWORD t = GetTickCount();
    r = render(e);
    DWORD ms = GetTickCount() - t;
    g_eye = 0;
    if (own) save(f.self, g_state[eye - 1]);
    if (eye == 1) changed = sizes_changed();
    raise(eye == 1 ? g_first_ms : g_second_ms, ms);
    if (eye == 2 && ms > kSlowMs) trip("the second eye took " + std::to_string(ms) + " ms");
  }
  feedback_swap();
  markers_pair_end();
  probe_eye(f.self, 0);
  if (own) rays_pair_end();
  g_own_state = false;
  set_global(kSlViewport, viewport);
  g_live = own;
  g_was_pair = true;
  g_pair_tick = GetTickCount();
  if (!g_pair_tick) g_pair_tick = 1;
  g_pairs++;
  return r;
}

}  // namespace

int pair_eye() { return g_eye; }
Output pair_output() { return g_layout; }
bool pair_packed() { return g_packed; }
bool pair_half_width() { return g_packed && g_layout == Output::hsbs && half_wanted(); }

bool pair_render(const Frame& f, RenderCall render, uintptr_t* result) {
  half_render();
  const bool fg = frame_gen_on(f.self) && g_layout != Output::sbs;
  g_frame_gen = !fg_takes(f.self, fg, g_stage >= 'd' && probe_parts().own_viewport, g_layout == Output::hsbs, &g_fg_reason) && fg;
  g_now = now_from_config();
  bool refused = false;
  std::string why = g_now.pair ? refusal(f, &refused) : "";
  settle_packing(why, refused);
  if (g_now.pair) {
    say_why(why);
    if (why.empty()) {
      *result = render_pair(f, render);
      return true;
    }
    g_mono++;
  }
  g_live = false;
  feedback_idle();
  if (f.options[kOptWorld]) {
    g_world_seen = true;
    // The histories the engine holds are the second eye's: start over once.
    if (std::exchange(g_was_pair, false)) set_global<uint8_t>(kCutFlag, 1);
  }
  return false;
}

static uintptr_t end_in_half(void* self, End_t original) {
  if (!g_now.packed) return original(self);
  int eye = g_eye;
  g_end_first = eye == 1, g_end_second = eye == 2;
  g_drawing = g_drawn = g_cleared = false;
  g_end_tid = GetCurrentThreadId();
  uintptr_t r = original(self);
  g_end_tid = 0;
  // With SDR, a gamma of 1 and a frame already rendered into the back buffer, end has nothing to draw
  // (0x3012220): then there are no halves either.
  static int in_a_row = 0;
  in_a_row = g_drawn ? 0 : in_a_row + 1;
  if (!g_drawn) g_undrawn++;
  if (in_a_row >= 10 && !g_no_halves.exchange(true)) trip("the game doesn't draw its picture the way the mod knows");
  return r;
}

uintptr_t pair_end(void* self, End_t original) {
  uintptr_t r = end_in_half(self, original);
  if (g_eye == 1) {
    drop_frame_fence();
    g_history_reset = global<uint8_t>(kHistoryReset);  // renderFrame's tail clears it next
  }
  return r;
}

void pair_presented() {
  DWORD done = std::exchange(g_pair_tick, 0);
  if (done && GetTickCount() - done > kStallMs) trip("a present after a pair took more than 5 s");
}

void pair_register() {
  effects_register();
  feedback_register();
  flames_register();
  probe_register();
  cfg_listen("stereo.", [](const std::string& id, const std::string& v) {
    if (id == "stereo.stage") {
      bool ok = v.size() == 1 && (v[0] == '0' || (v[0] >= 'a' && v[0] <= kLastStage));
      if (!ok && !v.empty()) TH_LOG("stereo: stage \"%s\" doesn't exist: %c", v.c_str(), kDefaultStage);
      g_stage = ok ? v[0] : kDefaultStage;
    } else if (id == "stereo.mode") {
      std::lock_guard lk(g_why_mu);
      g_trip.clear(), g_why.clear();
      g_first_ms = g_second_ms = 0;
      g_no_halves = false;
    }
  });
}

bool pair_install() {
  bool ok = true;
  for (const Target* t : {&kClear, &kBind, &kDrawGamma, &kDrawColour, &kDrawHdr, &kContext, &kViewport, &kScissor,
                          &kCullReset, &kStoreObjects, &kStoreOthers, &kPaintUi, &kKeepBuffer, &kPushFence, &kFreeFrames,
                          &kEffectsDeclare, &kEffectsRecord, &kTaa, &kVolumeMake, &kVolumeFilter, &kLightBlur, &kSwapchainMode,
                          &kVideosWorld, &kVideosHud, &kShapesClear})
    ok &= target_ok(*t);
  ok &= flares_ok();
  if (!ok) return false;
  closeup_install();
  probe_install();
  feedback_install();
  flames_install();
  return target_hook(kSwapchainMode, (void*)hk_swapchain_mode, (void**)&o_swapchain_mode) &&
       target_hook(kClear, (void*)hk_clear, (void**)&o_clear) && target_hook(kBind, (void*)hk_bind, (void**)&o_bind) &&
       target_hook(kDrawGamma, (void*)hk_draw_gamma, (void**)&o_draw_gamma) &&
       target_hook(kDrawColour, (void*)hk_draw_colour, (void**)&o_draw_colour) &&
       target_hook(kDrawHdr, (void*)hk_draw_hdr, (void**)&o_draw_hdr) &&
       target_hook(kStoreObjects, (void*)hk_store_objects, (void**)&o_store_objects) &&
       target_hook(kStoreOthers, (void*)hk_store_others, (void**)&o_store_others) &&
       target_hook(kPaintUi, (void*)hk_paint_ui, (void**)&o_paint_ui) &&
       target_hook(kShapesClear, (void*)hk_shapes_clear, (void**)&o_shapes_clear) &&
       target_hook(kVideosWorld, (void*)hk_videos_world, (void**)&o_videos_world) &&
       target_hook(kVideosHud, (void*)hk_videos_hud, (void**)&o_videos_hud) && flares_install();
}

void pair_hooked() {
  present_log_faults();
  g_ready = true;
}

void pair_start() {
  Output want = options_latch_output();
  if (want != Output::sbs) return;
  if (!g_ready || g_stage.load() < 'b') {
    TH_LOG("stereo: full side-by-side needs stereo.mode = sbs at launch: half side-by-side until the next one");
    return;
  }
  if (hypr_display_stereo_now() == 2) {
    TH_LOG("stereo: this display's 3D mode takes half side-by-side only: output hsbs");
    return;
  }
  g_layout = Output::sbs;
  present_set_width_scale(output_width_scale(Output::sbs));
  TH_LOG("stereo: full side-by-side: the back buffer is twice as wide (needs a Proton with larger swapchains)");
}

void pair_trace(std::vector<std::string>& kv) {
  if (!g_ready) return;
  std::string why;
  {
    std::lock_guard lk(g_why_mu);
    why = g_why;
  }
  char b[400];
  snprintf(b, sizeof b,
           "pair=stage %c, output %s%s, pairs %llu, single %llu, longest %u + %u ms, restarts %u, viewport now %u", g_stage.load(),
           output_name(g_layout), g_packed ? "" : " (not used)", (unsigned long long)g_pairs.load(),
           (unsigned long long)g_mono.load(), g_first_ms.load(), g_second_ms.load(), g_restarts.load(),
           global<uint32_t>(kSlViewport));
  kv.push_back(b);
  snprintf(b, sizeof b,
           "pair.hooks=drawn gamma %u colour %u hdr %u, clears skipped %u, transform stores skipped %u, UI painted %u skipped %u",
           g_draw_gamma.load(), g_draw_colour.load(), g_draw_hdr.load(), g_clears_skipped.load(), g_stores_skipped.load(),
           g_paints.load(), g_paints_skipped.load());
  kv.push_back(b);
  snprintf(b, sizeof b, "pair.once=frame fences held %u, resets repeated %u, video steps skipped %u, ends without a draw %u, "
           "frame generation %s, kept off %u times",
           g_fences_dropped.load(), g_resets_repeated.load(), g_videos_skipped.load(), g_undrawn.load(),
           g_frame_gen ? "on" : "off", g_fg_refused.load());
  kv.push_back(b);
  kv.push_back("pair.flares=" + flares_json());
  kv.push_back("pair.effects=" + effects_json());
  kv.push_back("pair.closeup=" + closeup_json());
  fg_trace(kv);
  half_trace(kv);
  markers_trace(kv);
  if (!why.empty() && why != "-") kv.push_back("pair.why=" + why);
}

uint64_t pair_count() { return g_pairs; }

std::string pair_json() {
  std::string why, trip;
  {
    std::lock_guard lk(g_why_mu);
    why = g_why == "-" ? "" : g_why, trip = g_trip;
  }
  char b[800];
  snprintf(b, sizeof b,
           "{\"hooked\":%s,\"stage\":\"%c\",\"output\":\"%s\",\"packed\":%s,\"pairs\":%llu,\"single\":%llu,"
           "\"longest_ms\":[%u,%u],\"restarts\":%u,\"drawn\":{\"gamma\":%u,\"colour\":%u,\"hdr\":%u},\"clears_skipped\":%u,"
           "\"stores_skipped\":%u,\"ui_painted\":%u,\"ui_skipped\":%u,\"fences_held\":%u,\"resets_repeated\":%u,"
           "\"videos_skipped\":%u,\"shapes_again\":%u,\"undrawn\":%u,\"frame_generation\":%s,\"fg_kept_off\":%u,\"stopped\":%s,\"why\":",
           g_ready ? "true" : "false", g_stage.load(), output_name(g_layout), g_packed ? "true" : "false",
           (unsigned long long)g_pairs.load(), (unsigned long long)g_mono.load(), g_first_ms.load(), g_second_ms.load(),
           g_restarts.load(), g_draw_gamma.load(), g_draw_colour.load(), g_draw_hdr.load(), g_clears_skipped.load(),
           g_stores_skipped.load(), g_paints.load(), g_paints_skipped.load(), g_fences_dropped.load(), g_resets_repeated.load(),
           g_videos_skipped.load(), g_shapes_again.load(), g_undrawn.load(), g_frame_gen ? "true" : "false", g_fg_refused.load(), trip.empty() ? "false" : "true");
  return b + json_str(why) + ",\"flares\":" + flares_json() + ",\"effects\":" + effects_json() + ",\"feedback\":" + feedback_json() + ",\"flames\":" + flames_json() + ",\"culling\":" + culling_json() + ",\"closeup\":" + closeup_json() +
         ",\"fg\":" + fg_json() + ",\"half\":" + half_json() + ",\"markers\":" + markers_json() + ",\"probe\":" + probe_json() + ",\"rays\":" + rays_json() +
         ",\"display\":" + hypr_status() + "}";
}

}  // namespace aberrant
