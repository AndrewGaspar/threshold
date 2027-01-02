#include "pause.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <utility>

#include "core/log.h"
#include "engine.h"
#include "panels.h"
#include "picture_engine.h"

namespace overlap {
namespace {

std::atomic<bool> g_wanted{true};
bool g_ready = false;
std::atomic<uint32_t> g_kept_n{0}, g_single{0}, g_shown{0};
std::atomic<bool> g_up{false};

struct Shape {
  int w = 0, h = 0;
  uint8_t format = 0;
  bool operator==(const Shape&) const = default;
};
Shape pooled(const void* t) { return {field<int>(t, kPooledW), field<int>(t, kPooledH), field<uint8_t>(t, kPooledFormat)}; }
void* d3d_of(const Texture* t) { return field<void*>(t, 0); }

// What the player can change in the menu. The kept picture goes with any of it.
struct Settings {
  int output_w, output_h, render_w, render_h, upscaler;
  bool operator==(const Settings&) const = default;
};
Settings settings(const void* ri) {
  return {global<int32_t>(rva::kOutputW), global<int32_t>(rva::kOutputH), global<int32_t>(rva::kRenderW), global<int32_t>(rva::kRenderH),
          field<int32_t>(ri, kRiSettings + kSetUpscaler)};
}

// With HDR the game keeps its background relative to the world's white and draws it with the menu's: the player can set both.
float white(uintptr_t which) {
  const float v = global<uint8_t>(rva::kHdrOn) ? global<float>(which) : 1;
  return v > 0 ? v : 1;
}

// The renderer's thread only.
void* g_ri = nullptr;          // during the HUD call
Texture* g_right = nullptr;    // the right eye's background
Shape g_shape;
Settings g_settings{};
float g_white = 1;             // what the game divided its own by
const void* g_game = nullptr;  // the game's, taken at the same moment
Texture* g_lent = nullptr;     // the right eye's picture of an update that has none
Texture* g_on = nullptr;       // the right eye's picture of this update
enum class Do { nothing, keep, show, show_game } g_do = Do::nothing;
bool g_took = false, g_filled = false;

void drop() {
  pool_release(std::exchange(g_right, nullptr));
  g_game = nullptr, g_up = false;
}

}  // namespace

void pause_config(const std::string& id, const std::string& v) {
  if (id == "stereo.ui_pause") g_wanted = !(v == "0" || v == "false" || v == "off" || v == "no");
}

bool pause_prepare() {
  static const bool ready = [] {
    g_ready = build().known && panels_prepare();
    TH_LOG("overlap: the pause menu's background for each eye: %s", g_ready ? "ready" : "not possible with this game");
    return g_ready;
  }();
  return ready;
}

Texture* pause_hud_begin(void* ri, Texture* other, bool on) {
  g_ri = ri, g_on = other, g_do = Do::nothing, g_took = g_filled = false;
  if (!on || !g_ready || !g_wanted) return drop(), other;
  // The HUD call's own decisions (0x223af9a): it takes a copy when asked, or when the one to show is missing or has another shape,
  // and lets it go once it is neither asked for nor shown.
  const bool asked = field<uint8_t>(ri, kRiPauseAsked) != 0, show = field<uint8_t>(ri, kRiPauseShow) != 0;
  if (!asked && !show) return drop(), other;
  const void* const game = field<const void*>(ri, kRiPauseKept);
  const Texture* const picture = field<const Texture*>(ri, kRiPicture);
  Shape now{global<int32_t>(rva::kOutputW), global<int32_t>(rva::kOutputH), field<uint8_t>(ri, kRiPictureFormat)};  // the HUD call makes one
  if (picture) {
    const void* d = d3d_of(picture);
    now = {field<int>(d, 0), field<int>(d, 4), field<uint8_t>(d, kD3dFormat)};
  }
  if (asked || !game || pooled(game) != now) {
    drop();
    g_took = true;
    if (other) g_do = Do::keep;
    g_shape = now, g_settings = settings(ri);
    return other;
  }
  if (g_right && (game != g_game || now != g_shape || settings(ri) != g_settings)) drop();
  if (!g_right) {
    if (other) g_do = Do::show_game;  // the left eye's background is up, so not the world behind it for the right
    return other;
  }
  if (!other) g_on = g_lent = picture_take(now.w, now.h, now.format, "Overlap::right eye under the menu");
  if (g_on) g_do = Do::show;
  return g_on;
}

void pause_background() {
  const Do what = std::exchange(g_do, Do::nothing);
  if (what == Do::nothing) return;
  picture_under_now();  // the game has drawn its shapes under the UI before its own step
  if (what == Do::keep) {
    g_white = white(rva::kPaperWhite);
    g_right = picture_take(g_shape.w, g_shape.h, g_shape.format, "Overlap::right eye's pause background");
    if (g_right) picture_stretch(g_right, d3d_of(g_on));
    if (!g_right || !field<uint8_t>(g_ri, kRiPauseShow)) return;
    // The game draws its own at once as well: with HDR that may change the brightness.
  }
  const void* const from = what != Do::show_game ? g_right : field<const void*>(g_ri, kRiPauseKept);
  if (!from) return;
  picture_stretch(g_on, d3d_of(from), white(rva::kMenuWhite) / (what != Do::show_game ? g_white : 1));
  g_filled = true;
  if (what != Do::show_game) g_shown++;
}

Texture* pause_hud_end() {
  if (g_took) {
    g_game = field<const void*>(g_ri, kRiPauseKept);
    if (g_right && !g_game) drop();
    g_up = g_right != nullptr;
    const uint32_t n = g_right ? ++g_kept_n : ++g_single;
    if (n <= 10)
      TH_LOG("stereo: the pause menu's background: %s (%dx%d)", g_right ? "each eye its own" : "one picture for both, there was no pair to keep", g_shape.w, g_shape.h);
  }
  g_do = Do::nothing, g_on = nullptr, g_ri = nullptr;
  Texture* const lent = std::exchange(g_lent, nullptr);
  if (lent && !g_filled) return pool_release(lent), nullptr;  // the page never asked for the picture: nothing is in ours
  return lent;
}

std::string pause_status() {
  char b[160];
  snprintf(b, sizeof b, "%s, kept %u times, %u times one picture for both, shown for %u updates",
           !g_ready ? "not possible" : !g_wanted ? "off" : g_up ? "each eye its own now" : "none now", g_kept_n.load(), g_single.load(), g_shown.load());
  return b;
}

}  // namespace overlap
