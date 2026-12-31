#include "places.h"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <iterator>
#include <mutex>

#include "core/log.h"
#include "engine.h"

namespace overlap {
namespace {

using markers::Anchor;

std::atomic<uint32_t> g_ticks{0};
std::mutex g_mu;  // what follows
struct Tail {
  float pos[3];
  uint64_t at;
} g_tail[8]{};
unsigned g_tails = 0;
Cursor g_cursor;
uint64_t g_cursor_at = 0;
Popup g_popup;
uint64_t g_popup_at = 0;
std::vector<Anchor> g_anchors;
std::atomic<uint64_t> g_pair{0}, g_until{0};
thread_local bool g_in_tooltip = false;
thread_local Anchor g_tooltip{};

constexpr uint64_t kCameraMs = 250, kCursorMs = 150, kPopupMs = 250;  // the text fades for 150 ms
constexpr float kAway = 0.35f;  // metres: the player's camera is less than that behind or ahead of the picture

// These take 4 to 9 arguments, pointers all of them (their callers: 0x5b5a5e for the nine). Always twelve are passed on: those a
// function doesn't have are whatever the caller's stack holds, and nobody reads them.
using P = void*;
using Fn = uint64_t (*)(P, P, P, P, P, P, P, P, P, P, P, P);
#define REST P c, P d, P e, P f, P g, P h, P i, P j, P k, P l
#define PASS c, d, e, f, g, h, i, j, k, l

Fn o_panning, o_tail, o_cursor, o_tooltip;
uint64_t hk_panning(P a, P b, REST) { return g_ticks++, o_panning(a, b, PASS); }
uint64_t hk_tail(P refs, P b, REST) {
  const auto* view = field<const uint8_t*>(refs, kTailViews);
  if (view) view += field<uint64_t>(refs, kTailIndex) * kCameraViewSize;
  const uint64_t r = o_tail(refs, b, PASS);
  if (!view) return r;
  std::lock_guard lk(g_mu);
  Tail& t = g_tail[g_tails++ % std::size(g_tail)];
  memcpy(t.pos, view + kCameraViewPos, sizeof t.pos), t.at = GetTickCount64();
  return r;
}
uint64_t hk_cursor(P a, P cursor, REST) {
  const uint64_t r = o_cursor(a, cursor, PASS);
  Cursor now;
  now.on = field<uint8_t>(cursor, kCursorOn) != 0;
  now.x = field<float>(cursor, kCursorX), now.y = field<float>(cursor, kCursorX + 4);
  now.has_hit = field<uint8_t>(cursor, kCursorHit) != 0;
  memcpy(now.hit, static_cast<const uint8_t*>(cursor) + kCursorHitPlace, sizeof now.hit);
  now.on &= now.x >= 0 && now.x <= 1 && now.y >= 0 && now.y <= 1;
  std::lock_guard lk(g_mu);
  g_cursor = now, g_cursor_at = GetTickCount64();
  return r;
}

uintptr_t (*o_project)(float*, const float*, const uint8_t*, uint8_t);
uintptr_t hk_project(float* out, const float* world, const uint8_t* view, uint8_t clamp) {
  Anchor a{{world[0], world[1], world[2]}, 0, 0, 0, g_pair};
  const uintptr_t r = o_project(out, world, view, clamp);
  if (GetTickCount64() >= g_until) return r;
  double m[16];
  memcpy(m, view + kView.world_to_clip, sizeof m);
  a.x = out[0], a.y = out[1], a.z = float(a.world[0] * m[3] + a.world[1] * m[7] + a.world[2] * m[11] + m[15]);
  if (!(a.z > 0.05f && a.z < 1e5f && a.x > -0.05f && a.x < 1.05f && a.y > -0.05f && a.y < 1.05f)) return r;
  if (g_in_tooltip) g_tooltip = a;
  std::lock_guard lk(g_mu);
  if (g_anchors.size() < 1024) g_anchors.push_back(a);
  return r;
}

uint64_t hk_tooltip(P a, P b, REST) {
  g_in_tooltip = true, g_tooltip = {};
  const uint64_t r = o_tooltip(a, b, PASS);
  g_in_tooltip = false;
  return r;
}
void* (*o_position)(void*, const float*);
void* hk_position(void* out, const float* texels) {
  if (g_in_tooltip && g_tooltip.z > 0)
    if (const uint8_t* page = global<const uint8_t*>(rva::kPage)) {
      const int w = field<int>(page, kPageW), h = field<int>(page, kPageW + 4);
      if (w > 0 && h > 0) {
        std::lock_guard lk(g_mu);
        g_popup = {true, g_tooltip, texels[0] / float(w), texels[1] / float(h)}, g_popup_at = GetTickCount64();
      }
    }
  return o_position(out, texels);
}

bool recent(uint64_t at, uint64_t ms) { return at && GetTickCount64() - at < ms; }

}  // namespace

void places_prepare() {
  static const bool once = [] {
    auto take = [](uintptr_t r, auto hook, auto& original) { return install(r, reinterpret_cast<void*>(hook), reinterpret_cast<void**>(&original)); };
    const bool board = take(rva::kPanning, hk_panning, o_panning), tail = take(rva::kTailCamera, hk_tail, o_tail), cursor = take(rva::kCursorRay, hk_cursor, o_cursor);
    const bool project = take(rva::kProject, hk_project, o_project);
    const bool text = project && take(rva::kPagePosition, hk_position, o_position) && take(rva::kTooltip, hk_tooltip, o_tooltip);
    TH_LOG("overlap: the game tells: map and case board %d, the player's camera %d, the cursor %d, places %d, evidence text %d", board, tail, cursor, project, text);
    return true;
  }();
  (void)once;
}

uint32_t places_board_ticks() { return g_ticks; }

Whose places_camera(const double pos[3]) {
  std::lock_guard lk(g_mu);
  bool known = false;
  for (const Tail& t : g_tail) {
    if (!recent(t.at, kCameraMs)) continue;
    known = true;
    double d = 0;
    for (int k = 0; k < 3; k++) d += (t.pos[k] - pos[k]) * (t.pos[k] - pos[k]);
    if (d < kAway * kAway) return Whose::player;
  }
  return known ? Whose::other : Whose::unknown;
}

Cursor places_cursor() {
  std::lock_guard lk(g_mu);
  Cursor c = g_cursor;
  c.on &= recent(g_cursor_at, kCursorMs);
  return c;
}
Popup places_popup() {
  std::lock_guard lk(g_mu);
  Popup p = g_popup;
  p.on &= recent(g_popup_at, kPopupMs);
  return p;
}

void places_record(uint64_t pair) {
  const uint64_t now = GetTickCount64();
  std::lock_guard lk(g_mu);
  if (g_until.exchange(now + 1000) <= now) g_anchors.clear();
  g_pair = pair;
  std::erase_if(g_anchors, [&](const Anchor& a) { return a.pair + 4 < pair; });
}
std::vector<Anchor> places_anchors() {
  std::lock_guard lk(g_mu);
  return g_anchors;
}

}  // namespace overlap
