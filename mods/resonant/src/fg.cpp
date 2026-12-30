#include "fg.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "core/config.h"
#include "core/hook.h"
#include "core/log.h"
#include "game.h"
#include "pair.h"
#include "stereo_common/output.h"

namespace aberrant {
namespace {

using namespace th;
using namespace th::stereo_common;

// --- the game's side (feasibility.md section 15) ----------------------------------------------------------
// (size and texture of the picture, format): in each render, tags depth, motion and the picture without HUD for the viewport.
constexpr Target kTagPictures{"tag frame generation's pictures", 0x1d9d240,
                              "48 89 5c 24 08 57 48 81 ec 50 02 00 00 83 3d ?? ?? ?? ?? 00 0f b6 fa 48 8b d9 0f 86"};
// (): at each present, reads the state and sets the options, for one viewport.
constexpr Target kSetOptions{"frame generation's options", 0x1d9d5f0,
                             "48 89 5c 24 08 55 48 8d 6c 24 a9 48 81 ec 00 01 00 00 33 db 38 1d ?? ?? ?? ?? 0f 84"};
// (where it is kept, name, width, height, format): makes the picture without HUD anew if it is of another size. End draws into it.
constexpr Target kMakePicture{"make the picture without HUD", 0x1d9e580,
                              "48 89 5c 24 18 48 89 54 24 10 55 56 57 41 56 41 57 48 83 ec 50 41 8b f1 45 8b f0 4c 8b fa 48 8b d9 48 8b 09 0f b6 ac 24"};
// Called only: the import of slSetTagForFrame, and how the game lets go of a texture.
constexpr Target kTagImport{"slSetTagForFrame", 0x3a35ca2, "ff 25 90 65 15 00"};
constexpr Target kTextureEnd{"end a texture", 0x1d4d3b0, "40 53 48 83 ec 20 48 8b d9 80 79 1c 00 74 07 48 c7 01 00 00 00 00 48 83 c1 30 e8"};
constexpr Target kTextureFree{"free a texture", 0x3304140, "48 85 c9 74 1d 53 48 83 ec 20 48 8b d9 e8"};
constexpr uintptr_t kFrameToken = 0x5cd49e0;                              // sl::FrameToken*: one per update
constexpr uintptr_t kGetState = 0x5ed7938, kSendOptions = 0x5ed7940;      // Streamline's functions, once the game has asked for them
// The game's copies for frame generation: without HUD, the same as shown, depth, motion, distortion. Made anew where null or
// of another size.
constexpr uintptr_t kPictures[] = {0x5cd4a38, 0x5cd4a40, 0x5cd4a48, 0x5cd4a50, 0x5cd4a58};
constexpr uintptr_t kWithoutHud = 0x5cd4a40;  // the one Streamline gets

// --- Streamline 2.12 (sl_core_types.h, sl_dlss_g.h) ----------------------------------------------------------
struct SlStruct {
  void* next = nullptr;
  uint32_t type[4];
  uint64_t version = 1;
};
struct Viewport {
  SlStruct base{nullptr, {0x171b6435, 0x4fc89b3c, 0xe5fb9499, 0xa4aa6925}};
  uint32_t value;
};
struct Extent {
  uint32_t top, left, width, height;
};
struct Tag {
  SlStruct base{nullptr, {0x4c6a5aad, 0x496cb445, 0xf31aff87, 0x53e65b84}};
  void* resource = nullptr;
  uint32_t type, lifecycle;
  Extent extent;
};
static_assert(sizeof(Tag) == 0x40);
constexpr uint32_t kTypeBackBuffer = 53, kUntilPresent = 1;
struct State {
  SlStruct base{nullptr, {0xcc8ac8e1, 0x44f5a179, 0x41e7fa97, 0x61bcf912}, 4};
  uint64_t memory = 0;
  uint32_t status = 0, smallest = 0, presented = 0, most = 0;
  uint8_t reserved = 0, vsync = 0;
  void* fence = nullptr;
  uint64_t fence_value = 0;
  uint8_t dynamic = 0;
};
static_assert(sizeof(State) == 0x58);
struct GameOptions {  // sl::DLSSGOptions, version 5; named: what we read or change
  SlStruct base;
  uint32_t mode, frames, flags, sizes[13];
  void* on_error;
  uint32_t reserved, queues, own_hud;
  float target;  // dynamic mode: pictures per second to aim at; 0: the monitor's refresh rate
};
static_assert(offsetof(GameOptions, target) == 0x74 && sizeof(GameOptions) == 0x78);
constexpr uint32_t kOptionsType = 0xfac5f1cb;
constexpr uint32_t kModeOff = 0, kModeDynamic = 3, kOnlyGenerated = 1, kKeepWhenOff = 8;
using SetTag_t = int (*)(const void* token, const void* viewport, const Tag*, uint32_t count, void* list);
using GetState_t = int (*)(const Viewport&, State&, const void*);
using SetOptions_t = int (*)(const Viewport&, GameOptions&);

// --- state ---------------------------------------------------------------------------------------------------
enum Shown { kOwn, kPacked, kPair };  // the picture being presented: the game's, one in both halves, one per eye
const char* const kShown[] = {"the game's own picture", "one picture for both eyes", "two eyes"};

std::atomic<bool> g_installed{false}, g_failed{false}, g_only_generated{false};
std::atomic<bool> g_running{false};       // this update may be a pair with frame generation
std::atomic<const void*> g_tagged[2]{};   // the frame each eye's half was last tagged for
std::atomic<bool> g_half_tagged{false};   // viewport 1 has had a half: say so when it is the whole again
void* g_other[std::size(kPictures)]{};    // the set of the eye that isn't rendering
bool g_right_used = false;                // viewport 2 has had options
std::atomic<uint32_t> g_sent[3]{}, g_released{0}, g_tag_errors{0};
std::atomic<uint32_t> g_status[2]{}, g_presented[2]{}, g_mode{0}, g_frames{0}, g_most{0}, g_memory_mb{0};
std::atomic<int> g_result[2]{};
// What Streamline made of it. The count is one for the whole back buffer (feasibility.md section 15), so there is none per eye.
std::atomic<uint32_t> g_now{0};         // pictures shown for the last present, the rendered one included: the factor
std::atomic<uint32_t> g_factors[6]{};   // pairs shown with 1, 2, ... 6 pictures
std::atomic<uint32_t> g_changes{0};     // times that differed from the pair before
std::atomic<bool> g_dynamic{false};     // Streamline can do dynamic mode here
// [debug] fg_target: dynamic mode's aim in 3D instead of the game's; "A/B": each for 30 pairs in turn, so that the factor changes.
std::atomic<float> g_target[2]{};
std::atomic<float> g_target_sent{0};
std::atomic<int> g_limit{-1};  // viewports Streamline says it takes; -1: not asked, or no answer

Viewport viewport(uint32_t value) {
  Viewport v{.value = value};
  return v;
}

// --- each eye's half ---------------------------------------------------------------------------------------------
void tag_part(uint32_t view, const void* token, Extent e) {
  const Viewport v = viewport(view);
  const Tag t{.type = kTypeBackBuffer, .lifecycle = kUntilPresent, .extent = e};
  if (int r = target_fn<SetTag_t>(kTagImport)(token, &v, &t, 1, nullptr); r && !g_tag_errors++)
    TH_LOG("frame generation: Streamline didn't take viewport %u's part of the picture: %d", view, r);
}

Rect eye_half(int eye) {
  return output_half(pair_output(), eye - 1, global<int32_t>(kBackBufferSize), global<int32_t>(kBackBufferSize + 4));
}

// Streamline ignores a picture without HUD that isn't of the size of the part it generates for. At full width the game makes it as
// wide as the output, and an eye has half of that: made as wide as the half, end's own draw squeezes the picture into it, as it does
// the one with HUD.
// [debug] without_hud = 0 leaves it to the game, to compare the two in one scene.
std::atomic<bool> g_fit_without_hud{true};
std::atomic<uint32_t> g_without_hud{0};  // the width of the last one asked for, for an eye; 0: none yet
void (*o_make_picture)(void**, const void*, uint32_t, uint32_t, uint8_t);
void hk_make_picture(void** kept, const void* name, uint32_t w, uint32_t h, uint8_t format) {
  const int eye = pair_eye();
  if (eye && g_running && global<uint32_t>(kFgActive) && reinterpret_cast<uintptr_t>(kept) == uintptr_t(game_image().at(kWithoutHud))) {
    const Rect r = eye_half(eye);
    if (g_fit_without_hud && r.w > 0 && r.h > 0) w = uint32_t(r.w), h = uint32_t(r.h);
    g_without_hud = w;
  }
  o_make_picture(kept, name, w, h, format);
}

void (*o_tag_pictures)(void*, uint8_t);
void hk_tag_pictures(void* picture, uint8_t format) {
  o_tag_pictures(picture, format);
  if (!global<uint32_t>(kFgActive)) return;
  const void* token = global<const void*>(kFrameToken);
  const uint32_t view = global<uint32_t>(kSlViewport);
  const int eye = pair_eye();
  if (eye && g_running) {
    const Rect r = eye_half(eye);
    tag_part(view, token, {uint32_t(r.y), uint32_t(r.x), uint32_t(r.w), uint32_t(r.h)});
    g_tagged[eye - 1] = token, g_half_tagged = true;
  } else if (!eye && g_half_tagged) {
    tag_part(view, token, {});  // no size: the whole back buffer
  }
}

// --- the options, for both viewports --------------------------------------------------------------------------------
GetState_t o_get_state;
SetOptions_t o_send_options;

// Pictures shown for the last present. Its own options come after both questions; with those off Streamline repeats an old number.
uint32_t shown_last(const State& s) { return g_mode == kModeOff ? 1 : s.presented; }

int our_get_state(const Viewport& v, State& s, const void* options) {
  const int r = o_get_state(v, s, options);
  if (!r) g_status[0] = s.status, g_presented[0] += g_now = shown_last(s), g_most = s.most, g_dynamic = s.dynamic != 0;
  return r;
}

void say_state(Shown shown) {
  struct Now {
    int shown, result[2];
    uint32_t mode, frames, status[2];
    bool operator==(const Now&) const = default;
  } now{shown, {g_result[0], g_result[1]}, g_mode, g_frames, {g_status[0], g_status[1]}};
  static Now was{-1, {}, 0, 0, {}};
  static int said = 0;
  if (now == was) return;
  was = now;
  if (said++ < 60)
    TH_LOG("frame generation: %s: mode %u, %u per picture; left: result %d, status %#x; right: result %d, status %#x", kShown[shown],
           now.mode, now.frames, now.result[0], now.status[0], now.result[1], now.status[1]);
}

// The present before this one was a pair with frame generation on: with which factor? The game has just asked for the state.
void count_factor(bool pair) {
  static bool was_pair = false;
  static uint32_t was = 0;
  if (std::exchange(was_pair, pair)) {
    const uint32_t n = g_now;
    if (n >= 1 && n <= std::size(g_factors)) g_factors[n - 1]++;
    if (was && n != was) g_changes++;
    was = n;
  } else {
    was = 0;
  }
}

// Both eyes always get the same options in the same present, or neither generates. Streamline then takes one count for the
// whole back buffer, in dynamic mode too, where it chooses one per present.
int our_send_options(const Viewport& v, GameOptions& o) {
  if (o.base.type[0] != kOptionsType) return o_send_options(v, o);
  const void* token = global<const void*>(kFrameToken);
  const bool both = token && g_tagged[0].exchange(nullptr) == token;
  const Shown shown = g_tagged[1].exchange(nullptr) == token && both ? kPair : pair_packed() ? kPacked : kOwn;
  const uint32_t mode = o.mode, flags = o.flags, frames = o.frames;
  const bool aims = o.base.version >= 5 && o.mode == kModeDynamic;
  const float target = aims ? o.target : 0;
  if (const float t = g_target[g_sent[kPair] / 30 % 2]; aims && shown == kPair && t > 0) o.target = t;
  g_target_sent = aims ? o.target : 0;
  count_factor(shown == kPair && mode != kModeOff);
  if (shown == kPacked) o.mode = kModeOff;  // one viewport can't generate for two halves
  if (shown == kPair && g_only_generated) o.flags |= kOnlyGenerated;
  const uint32_t sent = o.mode;
  const int r = o_send_options(v, o);
  g_result[0] = r;
  if (shown == kPair || g_right_used) {
    // Out of 3D the second viewport is off and gives its memory back; between pairs it keeps it.
    const Viewport right = viewport(v.value + 1);
    if (shown != kPair) o.mode = kModeOff;
    if (shown == kOwn) o.flags &= ~kKeepWhenOff;
    g_result[1] = o_send_options(right, o);
    g_right_used = shown != kOwn;
    State s;
    if (!o_get_state(right, s, nullptr)) g_status[1] = s.status, g_presented[1] += shown_last(s);
    if (shown == kPair && (r || g_result[1])) {  // one eye refused: the other doesn't generate alone, not even for this present
      o.mode = kModeOff, o.frames = 1;  // 1: a count it finds too high is refused even with the mode off
      o_send_options(v, o), o_send_options(right, o);
    }
  }
  o.mode = mode, o.flags = flags, o.frames = frames;
  if (aims) o.target = target;
  g_mode = sent, g_frames = o.frames, g_sent[shown]++;
  say_state(shown);
  if (shown == kPair && (r || g_result[1]) && !g_failed.exchange(true))
    TH_LOG("frame generation: Streamline refused it for two eyes (%d, %d): 3D goes on refusing it", r, g_result[1].load());
  return r;
}

void ask_limit() {
  struct Requirements {
    SlStruct base{nullptr, {0x66714097, 0x4bc6ac6d, 0x0f1e1589, 0x1fb6a655}, 2};
    uint32_t flags = 0, threads = 0, viewports = 0;
    uint8_t rest[0x200]{};
  } q;
  HMODULE sl = GetModuleHandleW(L"sl.interposer.dll");
  auto ask = sl ? reinterpret_cast<int (*)(uint32_t, Requirements&)>(reinterpret_cast<void*>(GetProcAddress(sl, "slGetFeatureRequirements"))) : nullptr;
  const int r = ask ? ask(1000, q) : -1;
  if (!r) g_limit = int(q.viewports);
  TH_LOG("frame generation: Streamline says it takes %u viewports (result %d)", q.viewports, r);
}

void (*o_set_options)();
void hk_set_options() {
  // Null until the game's first call; fg_takes waits for them, so the picture of that present is the game's own.
  if (auto f = global<GetState_t>(kGetState); f && f != our_get_state) o_get_state = f;
  if (auto f = global<SetOptions_t>(kSendOptions); f && f != our_send_options) o_send_options = f;
  if (o_get_state && o_send_options) {
    set_global(kGetState, our_get_state), set_global(kSendOptions, our_send_options);
    static bool asked = false;
    if (g_running && !std::exchange(asked, true)) ask_limit();
  }
  o_set_options();
}

}  // namespace

void fg_register() {
  cfg_listen("stereo.", [](const std::string& id, const std::string&) {
    if (id == "stereo.frame_gen" || id == "stereo.mode") g_failed = false;
  });
  cfg_listen("debug.", [](const std::string& id, const std::string& v) {
    if (id == "debug.without_hud") g_fit_without_hud = v != "0";
    if (id == "debug.only_generated") g_only_generated = v == "1";
    if (id == "debug.fg_target") {
      const size_t slash = v.find('/');
      auto rate = [](const char* s) { return std::clamp(float(atof(s)), 0.f, 1000.f); };
      g_target[0] = rate(v.c_str());
      g_target[1] = slash == std::string::npos ? g_target[0].load() : rate(v.c_str() + slash + 1);
    }
  });
}

bool fg_wanted() { return cfg_bool("stereo.frame_gen", false); }

bool fg_install() {
  for (const Target* t : {&kTagPictures, &kSetOptions, &kTagImport, &kTextureEnd, &kTextureFree})
    if (!target_ok(*t)) return false;
  g_installed = target_hook(kTagPictures, (void*)hk_tag_pictures, (void**)&o_tag_pictures) &&
                target_hook(kSetOptions, (void*)hk_set_options, (void**)&o_set_options);
  if (g_installed && !target_hook(kMakePicture, (void*)hk_make_picture, (void**)&o_make_picture))
    TH_LOG("frame generation: the picture without HUD stays as wide as the output: Streamline ignores it at full width");
  return g_installed;
}

bool fg_takes(const void* self, bool on, bool own_viewports, bool half_width, std::string* reason) {
  if (!on) return g_running = false;
  uint32_t fsr;
  memcpy(&fsr, static_cast<const uint8_t*>(self) + kSelfFsrFg, sizeof fsr);
  if (!fg_wanted()) reason->clear();
  else if (!g_installed) *reason = "its functions aren't what the mod expects";
  else if (g_failed) *reason = "Streamline refused it for two eyes";
  else if (fsr) *reason = "only DLSS frame generation works for two eyes, not FSR's";
  else if (!global<uint32_t>(kUpscaler)) *reason = kFgWaits;  // the logos: the game chooses it only after them
  else if (global<uint32_t>(kUpscaler) != 2 || !own_viewports) *reason = "it needs DLSS as the upscaler, and stage d or later";
  else if (!half_width) *reason = "not yet with full side-by-side";
  // Or a first pair would get the options for one eye only. In the game they are there from its first present on.
  else if (!global<void*>(kGetState) || !global<void*>(kSendOptions)) *reason = kFgWaits;
  else return g_running = true;
  return g_running = false;
}

FgPictures::FgPictures(int eye) {
  if (!eye || !g_installed) return;
  if (eye == 1) {
    // The game has let go of its set (a new size, a new swapchain): so does the other.
    bool gone = true, kept = false;
    for (uintptr_t p : kPictures) gone &= !global<void*>(p);
    for (void* p : g_other) kept |= p != nullptr;
    if (gone && kept) {
      for (void*& p : g_other)
        if (void* t = std::exchange(p, nullptr)) target_fn<void (*)(void*)>(kTextureEnd)(t), target_fn<void (*)(void*)>(kTextureFree)(t);
      g_released++;
    }
    return;
  }
  if (!g_running) return;
  swapped_ = true;
  for (size_t i = 0; i < std::size(kPictures); i++) {
    void* mine = global<void*>(kPictures[i]);
    set_global(kPictures[i], std::exchange(g_other[i], mine));
  }
}
FgPictures::~FgPictures() {
  if (!swapped_) return;
  for (size_t i = 0; i < std::size(kPictures); i++) {
    void* second = global<void*>(kPictures[i]);
    set_global(kPictures[i], std::exchange(g_other[i], second));
  }
}

void fg_trace(std::vector<std::string>& kv) {
  if (!g_installed) return;
  char b[300];
  snprintf(b, sizeof b, "fg=%s, mode %u, %u per picture (most %u), factor now %u, status %#x %#x, presented %u %u, sent own %u packed %u pair %u",
           g_failed ? "refused" : g_running ? "running" : "waiting", g_mode.load(), g_frames.load(), g_most.load(), g_now.load(),
           g_status[0].load(), g_status[1].load(), g_presented[0].load(), g_presented[1].load(), g_sent[0].load(), g_sent[1].load(), g_sent[2].load());
  kv.push_back(b);
}

std::string fg_json() {
  char b[700];
  snprintf(b, sizeof b,
           "{\"wanted\":%s,\"hooked\":%s,\"running\":%s,\"refused\":%s,\"mode\":%u,\"frames\":%u,\"most\":%u,\"viewports\":%d,\"status\":[%u,%u],"
           "\"results\":[%d,%d],\"presented\":[%u,%u],\"sent\":{\"own\":%u,\"packed\":%u,\"pair\":%u},\"tag_errors\":%u,\"released\":%u,"
           "\"now\":%u,\"factors\":[%u,%u,%u,%u,%u,%u],\"changes\":%u,\"target\":%.1f,\"dynamic\":%s,\"without_hud\":%u}",
           fg_wanted() ? "true" : "false", g_installed ? "true" : "false", g_running ? "true" : "false", g_failed ? "true" : "false", g_mode.load(),
           g_frames.load(), g_most.load(), g_limit.load(), g_status[0].load(), g_status[1].load(), g_result[0].load(), g_result[1].load(),
           g_presented[0].load(), g_presented[1].load(), g_sent[0].load(), g_sent[1].load(), g_sent[2].load(), g_tag_errors.load(), g_released.load(),
           g_now.load(), g_factors[0].load(), g_factors[1].load(), g_factors[2].load(), g_factors[3].load(), g_factors[4].load(), g_factors[5].load(),
           g_changes.load(), double(g_target_sent.load()), g_dynamic ? "true" : "false", g_without_hud.load());
  return b;
}

}  // namespace aberrant
