#include "picture_engine.h"

#include <windows.h>

#include <intrin.h>

#include <cmath>
#include <cstring>
#include <mutex>

#include "core/log.h"
#include "engine.h"
#include "half.h"
#include "panels.h"

namespace overlap {
namespace {

using namespace th::stereo_common;

void (*o_ui)(void* self, void* colour, void* depth, char hdr);
void (*o_shapes)(void* engine, int when);
void (*g_viewport)(void* ctx, int x, int y, int w, int h, float zn, float zf);
void (*o_rect)(void* ctx, const float* rect);  // x, y, w, h, near, far
void (*g_scissor)(void* ctx, int left, int top, int right, int bottom);
void (*g_bind)(void* targets, int);
void (*g_copy)(void* program, void* d3d, void*, void*, int w, int h);
void (*g_get)(void* pool, const void* desc, const char* name, Texture** out);
void (*g_release)(void* pool, Texture* t);
bool g_ready = false;

// The renderer's thread only.
Texture* g_also = nullptr;
void* g_under = nullptr;  // the shape engine, while its shapes under the UI are missing on the other picture
void* g_depth = nullptr;  // what the HUD call binds with the picture
float g_under_rect[6];
DWORD g_wide_end = 0;
float g_wide_scale = 0;
void* g_copy_program = nullptr;

void* d3d_of(Texture* t) { return *static_cast<void**>(t); }
uint8_t* pool() { return *global_at<uint8_t*>(rva::kTexturePool); }
void* context() {
  // gs:58 is the thread's list of blocks; the exe's is the first. The game reads it the same way (0x2025567).
  uint8_t* block = *reinterpret_cast<uint8_t**>(__readgsqword(0x58));
  return block && block[kTlsReady] ? block + kTlsContext : nullptr;
}

// The pool's own lock, held the way its functions do: they may be called inside it by the same thread.
class PoolLock {
 public:
  explicit PoolLock(uint8_t* p) : p_(p) {
    const LONG me = LONG(GetCurrentThreadId());
    if (at<LONG>(kPoolOwner) != me) {
      AcquireSRWLockExclusive(&at<SRWLOCK>(kPoolLock));
      at<LONG>(kPoolOwner) = me;
    }
    at<int>(kPoolDepth)++;
  }
  ~PoolLock() {
    if (--at<int>(kPoolDepth)) return;
    InterlockedExchange(&at<LONG>(kPoolOwner), -1);
    ReleaseSRWLockExclusive(&at<SRWLOCK>(kPoolLock));
  }
  uint8_t* entry(const Texture* t) {
    uint8_t* list = at<uint8_t*>(kPoolList);
    for (uint32_t i = 0, n = at<uint32_t>(kPoolCount); i < n; i++, list += kEntrySize)
      if (field<const Texture*>(list, 0) == t) return list;
    return nullptr;
  }

 private:
  template <typename T>
  T& at(size_t off) { return *reinterpret_cast<T*>(p_ + off); }
  uint8_t* p_;
};

void draw_half(void* copy_program, Output layout, Texture* into, int half, Texture* from) {
  void* target = d3d_of(into);
  void* source = d3d_of(from);
  alignas(16) uint8_t targets[kTargetsSize] = {};
  *reinterpret_cast<int*>(targets) = 1;
  memcpy(targets + kTargetsTextures, &target, sizeof target);
  g_bind(targets, 0);
  const int w = field<int>(target, 0), h = field<int>(target, 4);
  const Rect r = output_half(layout, half, w / int(output_width_scale(layout)), h);
  void* ctx = context();
  g_viewport(ctx, r.x, r.y, r.w, r.h, 0, 1);
  g_scissor(ctx, r.x, r.y, r.x + r.w, r.y + r.h);  // binding set both to the whole target
  g_copy(copy_program, source, nullptr, nullptr, field<int>(source, 0), field<int>(source, 4));
}

void bind_also() {
  alignas(16) uint8_t targets[kTargetsSize] = {};
  *reinterpret_cast<int*>(targets) = 1;
  *reinterpret_cast<void**>(targets + kTargetsTextures) = d3d_of(g_also);
  *reinterpret_cast<void**>(targets + kTargetsDepth) = g_depth;
  g_bind(targets, 0);  // and the whole picture as viewport
}

void shapes_under() {
  if (!g_under) return;
  bind_also();
  const float* r = g_under_rect;
  g_viewport(context(), int(r[0]), int(r[1]), int(r[2]), int(r[3]), r[4], r[5]);
  o_shapes(g_under, 1);
  g_under = nullptr;
}

// The HUD call draws the shapes the update queued, once under and once over the UI, on the shown eye's picture only.
// The game's fade to and from black is one over the UI (0x1f0ab90). The queues are emptied by the end of the frame, so
// a second draw finds the same shapes.
void shapes_hook(void* engine, int when) {
  void* ctx = when == 1 && g_also ? context() : nullptr;
  if (ctx) memcpy(g_under_rect, static_cast<uint8_t*>(ctx) + kContextRect, sizeof g_under_rect), g_depth = field<void*>(ctx, kContextDepth);
  o_shapes(engine, when);
  if (!g_also) return;
  if (ctx) g_under = engine;  // its turn on the other picture comes just before the UI's
  if (when != 2) return;
  shapes_under();  // no UI was there
  bind_also();
  uint8_t* no_text = global_at<uint8_t>(rva::kNoShapeText);
  const uint8_t was = *no_text;
  *no_text = 1;  // the first draw has queued it
  o_shapes(engine, 2);
  *no_text = was;
  // Nothing more is drawn before the end of the frame, which binds its own targets.
}

void ui_hook(void* self, void* colour, void* depth, char hdr) {
  {
    const HalfViews views(self);
    o_ui(self, colour, depth, hdr);
  }
  if (!g_also) return;
  g_depth = depth;
  shapes_under();
  // It only composites: the views were painted before (slot 2).
  const RightPanels panels(self);
  const HalfViews views(self);
  o_ui(self, d3d_of(g_also), depth, hdr);
}

// Every viewport passes here. "Set viewport" gets here by a jump, so the return address is its caller's: the end of
// the frame has one such call, for the back buffer.
__attribute__((noinline)) void rect_hook(void* ctx, const float* rect) {
  if (!g_wide_end || g_wide_end != GetCurrentThreadId() || __builtin_return_address(0) != global_at<uint8_t>(rva::kEndViewportReturn))
    return o_rect(ctx, rect);
  const float wide[6] = {rect[0] * g_wide_scale, rect[1], rect[2] * g_wide_scale, rect[3], rect[4], rect[5]};
  o_rect(ctx, wide);
  // Binding the target set the scissor to the width the game knows.
  g_scissor(ctx, int(wide[0]), int(wide[1]), int(wide[0] + wide[2]), int(wide[1] + wide[3]));
}

template <typename F>
bool find(uintptr_t rva, F& f) {
  f = reinterpret_cast<F>(function(rva));
  return f != nullptr;
}

}  // namespace

void pool_release(Texture* t) {
  static void (*release)(void*, Texture*) = reinterpret_cast<decltype(release)>(function(rva::kPoolRelease));
  if (release && t) release(pool(), t);
}

bool picture_prepare() {
  static std::once_flag once;
  std::call_once(once, [] {
    g_ready = find(rva::kScissor, g_scissor) && find(rva::kBindTargets, g_bind) && find(rva::kCopy, g_copy) &&
              find(rva::kPoolGet, g_get) && find(rva::kPoolRelease, g_release) && find(rva::kViewport, g_viewport) &&
              install(rva::kDrawShapes, reinterpret_cast<void*>(shapes_hook), reinterpret_cast<void**>(&o_shapes)) &&
              install(rva::kUiCompose, reinterpret_cast<void*>(ui_hook), reinterpret_cast<void**>(&o_ui));
    TH_LOG("overlap: both eyes in one picture: %s", g_ready ? "ready" : "not possible with this game");
  });
  return g_ready;
}

bool picture_prepare_wide() {
  static std::once_flag once;
  static bool ready = false;
  if (!picture_prepare()) return false;
  std::call_once(once, [] {
    ready = install(rva::kSetRect, reinterpret_cast<void*>(rect_hook), reinterpret_cast<void**>(&o_rect));
  });
  return ready;
}

std::string picture_refusal(void* ri) {
  if (!g_ready) return "a function it needs wasn't recognised";
  if (!pool()) return "no texture pool yet";
  if (!(g_copy_program = field<void*>(ri, kRiCopy))) return "no copy program yet";
  if (!context()) return "no device context on this thread";
  return {};
}

PictureEngine picture_engine(void* ri, Output layout) {
  PictureEngine e;
  e.picture = reinterpret_cast<Texture**>(static_cast<uint8_t*>(ri) + kRiPicture);
  e.owned = static_cast<uint8_t*>(ri) + kRiPictureOwned;
  e.known = [](Texture* t) { return PoolLock(pool()).entry(t) != nullptr; };
  e.hold = [](Texture* t) {
    PoolLock l(pool());
    uint8_t* x = l.entry(t);
    if (!x || x[kEntryUsed]) return false;
    x[kEntryUsed] = 1;
    return true;
  };
  e.release = [](Texture* t) { g_release(pool(), t); };
  e.make = [](Texture* like, int width_scale) -> Texture* {
    alignas(16) uint8_t desc[kDescSize];
    {
      PoolLock l(pool());
      uint8_t* x = l.entry(like);
      if (!x) return nullptr;
      memcpy(desc, x + kEntryDesc, sizeof desc);
    }
    int& w = *reinterpret_cast<int*>(desc);
    w = half_screen() ? half_screen() : w * width_scale;
    Texture* t = nullptr;
    g_get(pool(), desc, "Overlap::both eyes", &t);
    return t && d3d_of(t) ? t : nullptr;
  };
  e.draw = [ri, layout](Texture* into, int half, Texture* from) {
    draw_half(field<void*>(ri, kRiCopy), layout, into, half, from);
  };
  return e;
}

void picture_ui_also(Texture* t) { g_also = t, g_under = nullptr, g_depth = nullptr; }
Texture* picture_ui_other() { return g_also; }
void picture_under_now() { shapes_under(); }
void picture_wide_end(float scale) { g_wide_scale = scale, g_wide_end = scale > 0 ? GetCurrentThreadId() : 0; }

Texture* picture_take(int w, int h, unsigned char format, const char* name) {
  if (!g_ready) return nullptr;
  alignas(16) uint8_t desc[kDescSize] = {};
  const int size[4] = {w, h, 1, 1}, flags = 1, none = -1;  // as in the engine's own calls for a picture to draw on
  memcpy(desc, size, sizeof size), desc[0x10] = format, memcpy(desc + 0x14, &flags, 4), memcpy(desc + 0x2c, &none, 4);
  Texture* t = nullptr;
  g_get(pool(), desc, name, &t);
  return t && d3d_of(t) ? t : nullptr;
}
void picture_stretch(Texture* into, void* from, float gain) {
  void* target = d3d_of(into);
  alignas(16) uint8_t targets[kTargetsSize] = {};
  *reinterpret_cast<int*>(targets) = 1;
  memcpy(targets + kTargetsTextures, &target, sizeof target);
  g_bind(targets, 0);  // viewport and scissor: the whole target
  alignas(16) uint8_t brighter[kCopyObject];
  void* program = g_copy_program;
  if (gain != 1) {
    memcpy(brighter, program, sizeof brighter), program = brighter;
    for (int i = 0; i < 3; i++) reinterpret_cast<float*>(brighter + kCopyColour)[i] *= gain;
  }
  g_copy(program, from, nullptr, nullptr, field<int>(from, 0), field<int>(from, 4));
}

void picture_shift(Texture* into, void* from, float dx) {
  picture_stretch(into, from);  // so that the strip at the edge isn't empty
  const int w = field<int>(into, kPooledW), h = field<int>(into, kPooledH);
  g_viewport(context(), int(std::lround(dx)), 0, w, h, 0, 1);
  g_copy(g_copy_program, from, nullptr, nullptr, field<int>(from, 0), field<int>(from, 4));
}

}  // namespace overlap
