#include "fg.h"

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <utility>

#include "core/hook.h"
#include "core/log.h"
#include "engine.h"
#include "half.h"
#include "stereo_common/output.h"

namespace overlap {
namespace {

using namespace th::stereo_common;

// --- Streamline 2.7 (sl_core_types.h, sl_dlss_g.h), as the game fills them in ----------------------------------------------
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
  uint32_t top = 0, left = 0, width = 0, height = 0;
};
struct Tag {
  SlStruct base{nullptr, {0x4c6a5aad, 0x496cb445, 0xf31aff87, 0x53e65b84}};
  void* resource = nullptr;
  uint32_t type = 0, lifecycle = 0;
  Extent extent;
};
static_assert(sizeof(Tag) == 0x40);
constexpr uint32_t kTypeHudless = 2, kTypeBackBuffer = 53, kUntilPresent = 1;
struct State {
  SlStruct base{nullptr, {0xcc8ac8e1, 0x44f5a179, 0x41e7fa97, 0x61bcf912}, 3};
  uint64_t memory = 0;
  uint32_t status = 0, smallest = 0, presented = 0, most = 0;
  uint8_t reserved = 0, vsync = 0;
  void* fence = nullptr;
  uint64_t fence_value = 0;
};
static_assert(offsetof(State, fence) == 0x40 && sizeof(State) == 0x50);
struct GameOptions {  // version 3: no dynamic mode
  SlStruct base;
  uint32_t mode, frames, flags, sizes[13];
  void* on_error;
  uint32_t reserved, queues;
};
static_assert(offsetof(GameOptions, on_error) == 0x60 && sizeof(GameOptions) == 0x70);
constexpr uint32_t kOptionsType = 0xfac5f1cb;
constexpr uint32_t kModeOff = 0, kKeepWhenOff = 8;
using SetTag_t = int (*)(const Viewport&, const Tag*, uint32_t count, void* list);
using GetState_t = int (*)(const Viewport&, State&, const void*);
using SetOptions_t = int (*)(const Viewport&, GameOptions&);

// --- state: the renderer's thread, atomics are for the reporter ----------------------------------------------------------
enum Shown { kOwn, kPacked, kPair };  // the picture being presented: the game's, one in both halves, one per eye
const char* const kShown[] = {"the game's own picture", "one picture for both eyes", "two eyes"};

std::atomic<bool> g_wanted{false}, g_asked{false}, g_ready{false}, g_failed{false};
int g_eye = 0;                 // whose render this is; 0: no pair, or not one for two halves
bool g_tagging = false;        // inside the game's function that tags the pictures
uint64_t g_tagged[2]{};        // the frame token each eye's half was last tagged for
bool g_half_tagged[2]{};       // by viewport: it has had a half, so say when it is the whole again
bool g_packed = false;         // this update's picture
bool g_right_used = false;     // viewport 2 has had options
void* g_other[4]{};            // the copies of the eye that isn't rendering, as in kCopies
alignas(16) uint8_t g_stand_in[0x20];  // for the end of the frame, in place of the game's HUD-less copy
void* g_shown_copy = nullptr;  // the game's, meanwhile
Texture* g_both = nullptr;     // both eyes' HUD-less pictures side by side

std::atomic<uint32_t> g_sent[3]{}, g_status[2]{}, g_mode{0}, g_frames{0}, g_most{0}, g_released{0}, g_tag_errors{0}, g_no_hudless{0};
std::atomic<uint32_t> g_now{0};       // pictures shown for the last present, the rendered one included
std::atomic<uint32_t> g_factors[6]{};  // pairs shown with 1, 2, ... 6 pictures
std::atomic<int> g_result[2]{}, g_limit{-1};

// Copies the game makes for frame generation in every render, anew where null or of another size: without HUD, depth, motion,
// distortion. The fifth, 0x377f2e0, is what it tags as the HUD-less picture: the end of the frame draws it once per update.
constexpr uintptr_t kCopies[] = {rva::kFgHudless, rva::kFgDepth, rva::kFgMotion, rva::kFgDistortion};

void*& pointer(uintptr_t r) { return *reinterpret_cast<void**>(global_at<uint8_t>(r)); }
uint64_t token() { return global<uint64_t>(rva::kSlFrameToken); }
Viewport viewport(uint32_t value) {
  Viewport v{.value = value};
  return v;
}

// --- each eye's half -------------------------------------------------------------------------------------------------------
SetTag_t o_set_tag;
int our_set_tag(const Viewport& v, const Tag* tags, uint32_t n, void* list) {
  Tag all[8];
  const int eye = g_eye;
  bool& half = g_half_tagged[(v.value - 1) & 1];
  if (!g_tagging || n >= std::size(all) || (!eye && !half)) return o_set_tag(v, tags, n, list);
  for (uint32_t i = 0; i < n; i++) all[i] = tags[i];
  Tag& part = all[n];
  part.type = kTypeBackBuffer, part.lifecycle = kUntilPresent;
  if (eye) {  // Streamline takes a HUD-less picture only with the same extent as the back buffer's
    const int screen = half_screen();
    const Rect r = output_half(Output::hsbs, eye > 0, screen ? screen : global<int32_t>(rva::kOutputW), global<int32_t>(rva::kOutputH));
    part.extent = {uint32_t(r.y), uint32_t(r.x), uint32_t(r.w), uint32_t(r.h)};
    for (uint32_t i = 0; i < n; i++)
      if (all[i].type == kTypeHudless) all[i].extent = part.extent;
  }  // else no size: the whole back buffer
  const int r = o_set_tag(v, all, n + 1, list);
  if (r && !g_tag_errors++) TH_LOG("frame generation: Streamline didn't take viewport %u's pictures: %d", v.value, r);
  half = eye != 0;
  if (eye) g_tagged[eye > 0] = r ? 0 : token();
  return r;
}

void (*o_tag_pictures)(void*, uint8_t);
void hk_tag_pictures(void* picture, uint8_t format) {
  g_tagging = true;
  o_tag_pictures(picture, format);
  g_tagging = false;
}

// --- the options, for both viewports ---------------------------------------------------------------------------------------
GetState_t o_get_state;
SetOptions_t o_send_options;
bool g_presenting = false;  // the game asks for the state elsewhere too

int our_get_state(const Viewport& v, State& s, const void* options) {
  const int r = o_get_state(v, s, options);
  if (!r && g_presenting) g_status[0] = s.status, g_most = s.most, g_now = g_mode == kModeOff ? 1 : s.presented;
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
    TH_LOG("frame generation: %s: mode %u, %u per picture (at most %u); left: result %d, status %#x; right: result %d, status %#x",
           kShown[shown], now.mode, now.frames, g_most.load(), now.result[0], now.status[0], now.result[1], now.status[1]);
}

// Both eyes always get the same options in the same present, or neither generates.
int our_send_options(const Viewport& v, GameOptions& o) {
  if (o.base.type[0] != kOptionsType) return o_send_options(v, o);
  const uint64_t now = token();
  const bool both = now && std::exchange(g_tagged[0], 0) == now && std::exchange(g_tagged[1], 0) == now;
  g_tagged[0] = g_tagged[1] = 0;
  const Shown shown = both && g_packed ? kPair : both || g_packed ? kPacked : kOwn;
  const uint32_t mode = o.mode, flags = o.flags, frames = o.frames;
  static bool was_pair = false;
  if (const uint32_t n = g_now; was_pair && n >= 1 && n <= std::size(g_factors)) g_factors[n - 1]++;
  was_pair = shown == kPair && mode != kModeOff;
  if (shown == kPacked) o.mode = kModeOff;  // one viewport can't generate for two halves
  const uint32_t sent = o.mode;
  const int r = o_send_options(v, o);
  g_result[0] = r;
  if (shown == kPair || g_right_used) {
    // Between pairs the second viewport keeps its memory; out of 3D, or with frame generation off, it gives it back.
    const Viewport right = viewport(v.value + 1);
    const bool rest = shown == kOwn || !global<int32_t>(rva::kFgMode);
    if (shown != kPair) o.mode = kModeOff;
    if (rest) o.flags &= ~kKeepWhenOff;
    g_result[1] = o_send_options(right, o);
    g_right_used = !rest;
    State s;
    if (!o_get_state(right, s, nullptr)) g_status[1] = s.status;
    if (shown == kPair && (r || g_result[1])) {  // one eye refused: the other doesn't generate alone, not even for this present
      o.mode = kModeOff, o.frames = 1;  // 1: a count it finds too high is refused even with the mode off
      o_send_options(v, o), o_send_options(right, o);
    }
  }
  o.mode = mode, o.flags = flags, o.frames = frames;
  g_mode = sent, g_frames = frames, g_sent[shown]++;
  say_state(shown);
  if (shown == kPair && (r || g_result[1]) && !g_failed.exchange(true))
    TH_LOG("frame generation: Streamline refused it for two eyes (%d, %d): it rules out 3D again", r, g_result[1].load());
  return r;
}

// Once, with frame generation on in 3D: what Streamline says about itself, and which files it runs from.
void say_streamline() {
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
  for (const wchar_t* name : {L"sl.dlss_g.dll", L"nvngx_dlssg.dll"}) {
    wchar_t path[MAX_PATH] = L"not loaded under this name";
    if (HMODULE m = GetModuleHandleW(name)) GetModuleFileNameW(m, path, MAX_PATH);
    TH_LOG("frame generation: %ls: %ls", name, path);
  }
}

void (*o_set_options)();
void hk_set_options() {
  // Null until the game's first call, which its first present makes.
  if (void* f = pointer(rva::kFgGetState); f && f != reinterpret_cast<void*>(our_get_state)) o_get_state = reinterpret_cast<GetState_t>(f);
  if (void* f = pointer(rva::kFgSendOptions); f && f != reinterpret_cast<void*>(our_send_options)) o_send_options = reinterpret_cast<SetOptions_t>(f);
  if (o_get_state && o_send_options) {
    pointer(rva::kFgGetState) = reinterpret_cast<void*>(our_get_state);
    pointer(rva::kFgSendOptions) = reinterpret_cast<void*>(our_send_options);
  }
  g_presenting = true;
  o_set_options();
  g_presenting = false;
  g_packed = false;
}

void release(void*& copy) {
  static auto end = reinterpret_cast<void (*)(void**)>(function(rva::kFgHolderEnd));  // frees what the pointer points to, not the pointer
  if (void* t = std::exchange(copy, nullptr); t && end) end(&t);
}

}  // namespace

bool fg_prepare() {
  if (!g_wanted || g_asked.exchange(true)) return g_ready;
  g_ready = function(rva::kFgHolderEnd) && install(rva::kFgTagPictures, reinterpret_cast<void*>(hk_tag_pictures), reinterpret_cast<void**>(&o_tag_pictures)) &&
            install(rva::kFgSetOptions, reinterpret_cast<void*>(hk_set_options), reinterpret_cast<void**>(&o_set_options));
  TH_LOG("overlap: frame generation for both eyes: %s", g_ready ? "ready" : "not possible with this game");
  return g_ready;
}

void fg_config(const std::string& id, const std::string& v) {
  if (id == "stereo.frame_gen") g_wanted = v == "1" || v == "true" || v == "on" || v == "yes";
  if (id == "stereo.frame_gen" || id == "stereo.mode") g_failed = false;
}

std::string fg_refusal(const void* ri, char stage) {
  const std::string off = "turn it off in the game's display settings";
  if (!g_wanted) return off;
  if (!g_ready) return "its functions aren't what the mod expects: " + off;
  if (g_failed) return "Streamline refused it for two eyes: " + off;
  if (field<int32_t>(ri, kRiSettings + kSetFsrFg)) return "only DLSS's works in 3D, not FSR's: " + off;
  if (stage < 'e') return "it needs stage e";
  if (!pointer(rva::kFgGetState) || !pointer(rva::kFgSendOptions)) return "waiting for the game's first picture";
  return {};
}

FgEye::FgEye(int eye, int shown) {
  if (!eye || !g_ready || !global<int32_t>(rva::kFgMode)) return;
  if (!o_set_tag) {
    static void* imports;  // the exe's import, taken over at the first pair: Streamline is loaded by then
    imports = &pointer(rva::kSlSetTag);
    o_set_tag = reinterpret_cast<SetTag_t>(pointer(rva::kSlSetTag));
    if (o_set_tag) th::hook_vtable(&imports, 0, reinterpret_cast<void*>(our_set_tag));
    say_streamline();
  }
  g_eye = eye;
  if (eye == shown) return;
  swapped_ = true;
  for (size_t i = 0; i < std::size(kCopies); i++) std::swap(pointer(kCopies[i]), g_other[i]);
}
FgEye::~FgEye() {
  g_eye = 0;
  if (!swapped_) return;
  for (size_t i = 0; i < std::size(kCopies); i++) std::swap(pointer(kCopies[i]), g_other[i]);
}

// The end of the frame draws the tagged HUD-less picture from the last render's copy, with the same conversion as the back
// buffer. For a pair it gets both eyes' copies side by side instead.
void fg_end_begin(const PictureEngine& e, bool packed) {
  g_packed = packed;
  if (!g_ready) return;
  const uint64_t now = token();
  if (!packed || !now || g_tagged[0] != now || g_tagged[1] != now) {
    // The other eye's copies go once nothing generates for it. As the game's own do: when the options no longer ask.
    if (!g_right_used && g_other[0] && !g_eye) {
      for (void*& copy : g_other) release(copy);
      g_released++;
    }
    return;
  }
  void* left = pointer(rva::kFgHudless);
  if (left && g_other[0] && e.picture && *e.picture) g_both = e.make(*e.picture, 1);
  if (!g_both) {
    g_tagged[0] = g_tagged[1] = 0;  // the half extents would show an old picture: no generated ones for this present
    if (!g_no_hudless++) TH_LOG("frame generation: the pictures without HUD can't be put side by side");
    return;
  }
  // The other eye's set is the one that isn't shown; the left eye is shown.
  e.draw(g_both, 0, left);
  e.draw(g_both, 1, g_other[0]);
  memcpy(g_stand_in, left, sizeof g_stand_in);
  memcpy(g_stand_in, g_both, sizeof(void*));  // the d3d texture comes first in both
  memcpy(g_stand_in + 8, field<void*>(g_both, 0), 8);  // then its size
  g_shown_copy = std::exchange(pointer(rva::kFgHudless), static_cast<void*>(g_stand_in));
}

void fg_end_done(const PictureEngine& e) {
  if (!g_both) return;
  pointer(rva::kFgHudless) = std::exchange(g_shown_copy, nullptr);
  e.release(std::exchange(g_both, nullptr));
}

std::string fg_status() {
  if (!g_asked) return {};
  char b[480];
  snprintf(b, sizeof b,
           "{\"state\":\"%s\",\"mode\":%u,\"frames\":%u,\"most\":%u,\"now\":%u,\"status\":[%u,%u],\"results\":[%d,%d],\"own\":%u,\"packed\":%u,\"pair\":%u,"
           "\"factors\":[%u,%u,%u,%u,%u,%u],\"tag_errors\":%u,\"no_hudless\":%u,\"released\":%u,\"viewports\":%d}",
           !g_ready ? "not possible" : g_failed ? "refused" : g_wanted ? "allowed" : "off", g_mode.load(), g_frames.load(), g_most.load(), g_now.load(),
           g_status[0].load(), g_status[1].load(), g_result[0].load(), g_result[1].load(), g_sent[0].load(), g_sent[1].load(), g_sent[2].load(),
           g_factors[0].load(), g_factors[1].load(), g_factors[2].load(), g_factors[3].load(), g_factors[4].load(), g_factors[5].load(),
           g_tag_errors.load(), g_no_hudless.load(), g_released.load(), g_limit.load());
  return b;
}

bool fg_lab_frames(int count) {
  auto* wanted = global_at<uint32_t>(rva::kFgWanted);
  if (!g_ready || !wanted || count < 0 || count > 3) return false;
  return *wanted = uint32_t(count), true;
}

}  // namespace overlap
