#include "picture_engine.h"

#include <windows.h>

#include <intrin.h>

#include <cstring>
#include <mutex>

#include "core/log.h"
#include "engine.h"

namespace overlap {
namespace {

using namespace th::stereo_common;

void (*o_ui)(void* self, void* colour, void* depth, char hdr);
void (*o_viewport)(void* ctx, int x, int y, int w, int h, float zn, float zf);
void (*g_scissor)(void* ctx, int left, int top, int right, int bottom);
void (*g_bind)(void* targets, int);
void (*g_copy)(void* program, void* d3d, void*, void*, int w, int h);
void (*g_get)(void* pool, const void* desc, const char* name, Texture** out);
void (*g_release)(void* pool, Texture* t);
bool g_ready = false;

// The renderer's thread only.
Texture* g_also = nullptr;
DWORD g_wide_end = 0;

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
  o_viewport(ctx, r.x, r.y, r.w, r.h, 0, 1);
  g_scissor(ctx, r.x, r.y, r.x + r.w, r.y + r.h);  // binding set both to the whole target
  g_copy(copy_program, source, nullptr, nullptr, field<int>(source, 0), field<int>(source, 4));
}

void ui_hook(void* self, void* colour, void* depth, char hdr) {
  o_ui(self, colour, depth, hdr);
  // It only composites: the views were painted before, once (slot 2).
  if (g_also) o_ui(self, d3d_of(g_also), depth, hdr);
}

void viewport_hook(void* ctx, int x, int y, int w, int h, float zn, float zf) {
  if (!g_wide_end || g_wide_end != GetCurrentThreadId()) return o_viewport(ctx, x, y, w, h, zn, zf);
  o_viewport(ctx, x * 2, y, w * 2, h, zn, zf);
  g_scissor(ctx, x * 2, y, (x + w) * 2, y + h);  // binding the target set it to the width the game knows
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
              find(rva::kPoolGet, g_get) && find(rva::kPoolRelease, g_release) && find(rva::kViewport, o_viewport) &&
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
    // MinHook refuses it so far: the function starts with VEX instructions, which its decoder doesn't know
    // (run r15: MH_ERROR_UNSUPPORTED_FUNCTION).
    void* original = nullptr;
    ready = install(rva::kViewport, reinterpret_cast<void*>(viewport_hook), &original);
    if (ready) o_viewport = reinterpret_cast<decltype(o_viewport)>(original);
  });
  return ready;
}

std::string picture_refusal(void* ri) {
  if (!g_ready) return "a function it needs wasn't recognised";
  if (!pool()) return "no texture pool yet";
  if (!field<void*>(ri, kRiCopy)) return "no copy program yet";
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
    *reinterpret_cast<int*>(desc) *= width_scale;
    Texture* t = nullptr;
    g_get(pool(), desc, "Overlap::both eyes", &t);
    return t && d3d_of(t) ? t : nullptr;
  };
  e.draw = [ri, layout](Texture* into, int half, Texture* from) {
    draw_half(field<void*>(ri, kRiCopy), layout, into, half, from);
  };
  return e;
}

void picture_ui_also(Texture* t) { g_also = t; }
void picture_wide_end(bool on) { g_wide_end = on ? GetCurrentThreadId() : 0; }

}  // namespace overlap
