// Runs src/picture_engine.cpp itself, with stand-ins for the engine's functions, pool and thread block.
// It would have caught r16's crash (the thread's block was read one pointer too deep). Build and run: test/run
#include <windows.h>

#include <intrin.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

#include "core/log.h"
#include "engine.h"
#include "picture_engine.h"

using namespace overlap;
using th::stereo_common::Output;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

struct D3d { int w, h; };                                // an engine texture starts with its size
struct Pooled { D3d* d3d; D3d own; };                    // a pooled one with a pointer to it
struct Box { int x, y, w, h; bool operator==(const Box&) const = default; };
struct Drawn { void *into, *from; Box view, clip; };
static std::vector<Drawn> drawn;
static std::vector<uint8_t> block(0xa9498), pool_mem(0x40), entries(kEntrySize * 4), ri(0x700);
static uint8_t* pool_ptr = pool_mem.data();
static Pooled tex[4];
static void* bound;
static Box view, clip;
static int wrong_context, ui_on[4], released;
static bool hook_viewport_ok;

static void check_context(void* c) { wrong_context += c != block.data() + kTlsContext; }
static void f_bind(void* t, int) {
  CHECK(field<int>(t, 0) == 1);
  bound = field<void*>(t, kTargetsTextures);
  auto* d = static_cast<D3d*>(bound);
  view = clip = {0, 0, d->w, d->h};
}
static void f_viewport(void* c, int x, int y, int w, int h, float, float) { check_context(c), view = {x, y, w, h}; }
static void f_scissor(void* c, int l, int t, int r, int b) { check_context(c), clip = {l, t, r - l, b - t}; }
static void f_copy(void* p, void* from, void*, void*, int w, int h) {
  CHECK(p == ri.data() + 1 && w == static_cast<D3d*>(from)->w && h == static_cast<D3d*>(from)->h);
  drawn.push_back({bound, from, view, clip});
}
static uint8_t* entry(int i) { return entries.data() + kEntrySize * i; }
static void f_get(void*, const void* desc, const char*, void** out) {
  for (int i = 0; i < 4; i++)
    if (!entry(i)[kEntryUsed]) {
      entry(i)[kEntryUsed] = 1, tex[i].own.w = *static_cast<const int*>(desc), *out = &tex[i];
      return;
    }
}
static void f_release(void*, void* t) {
  const int i = int(static_cast<Pooled*>(t) - tex);
  CHECK(entry(i)[kEntryUsed]);
  entry(i)[kEntryUsed] = 0, released++;
}
static void f_ui(void*, void* colour, void*, char) { for (int i = 0; i < 4; i++) ui_on[i] += colour == &tex[i].own; }

static void (*ui_detour)(void*, void*, void*, char);

namespace overlap {
const Build& build() { static Build b{0, 0, "", true}; return b; }
void* function(uintptr_t r) {
  switch (r) {
    case rva::kBindTargets: return (void*)f_bind;
    case rva::kViewport: return (void*)f_viewport;
    case rva::kScissor: return (void*)f_scissor;
    case rva::kCopy: return (void*)f_copy;
    case rva::kPoolGet: return (void*)f_get;
    case rva::kPoolRelease: return (void*)f_release;
  }
  return nullptr;
}
bool install(uintptr_t r, void* detour, void** original) {
  if (r == rva::kUiCompose) return ui_detour = (decltype(ui_detour))detour, *original = (void*)f_ui, true;
  return hook_viewport_ok;  // MinHook refuses "set viewport"
}
template <> uint8_t** global_at<uint8_t*>(uintptr_t) { return &pool_ptr; }
}  // namespace overlap
namespace th {
void logf(const char*, ...) {}
}  // namespace th

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  auto** blocks = reinterpret_cast<uint8_t**>(__readgsqword(0x58));  // this thread's list; the exe's block is the first
  uint8_t* const mine = blocks[0];
  auto as_game = [&](auto f) { blocks[0] = block.data(); auto r = f(); blocks[0] = mine; return r; };

  *reinterpret_cast<uint8_t**>(pool_ptr + kPoolList) = entries.data();
  *reinterpret_cast<uint32_t*>(pool_ptr + kPoolCount) = 4;
  *reinterpret_cast<LONG*>(pool_ptr + kPoolOwner) = -1;
  for (int i = 0; i < 4; i++) {
    tex[i].own = {1920, 1080}, tex[i].d3d = &tex[i].own;
    *reinterpret_cast<void**>(entry(i)) = &tex[i];
    *reinterpret_cast<int*>(entry(i) + kEntryDesc) = 1920;
  }

  CHECK(!picture_refusal(ri.data()).empty());  // not prepared
  CHECK(picture_prepare());                    // without the hook that MinHook refuses
  CHECK(!picture_prepare_wide());
  CHECK(picture_refusal(ri.data()) == "no copy program yet");
  *reinterpret_cast<void**>(ri.data() + kRiCopy) = ri.data() + 1;
  CHECK(as_game([] { return picture_refusal(ri.data()); }) == "no device context on this thread");
  block[kTlsReady] = 1;
  CHECK(as_game([] { return picture_refusal(ri.data()); }).empty());

  Picture p;
  const PictureEngine e = picture_engine(ri.data(), Output::hsbs);
  for (int eye : {-1, 1}) *e.picture = &tex[eye > 0], p.keep(e, eye);
  picture_ui_also(p.other(e));
  ui_detour(nullptr, &tex[1].own, nullptr, 0);
  picture_ui_also(nullptr);
  CHECK(ui_on[0] == 1 && ui_on[1] == 1 && ui_on[2] == 0);
  CHECK(as_game([&] { return p.compose(e, Output::hsbs); }));
  CHECK(*e.picture == &tex[2] && drawn.size() == 2 && !wrong_context);
  for (int half = 0; half < 2 && half < int(drawn.size()); half++) {
    const Box b{half * 960, 0, 960, 1080};
    CHECK(drawn[half].into == &tex[2].own && drawn[half].from == &tex[half].own);
    CHECK(drawn[half].view == b && drawn[half].clip == b);
  }
  p.done(e);
  CHECK(released == 3);
  for (int i = 0; i < 4; i++) CHECK(!entry(i)[kEntryUsed]);
  CHECK(field<LONG>(pool_ptr, kPoolOwner) == -1 && field<int>(pool_ptr, kPoolDepth) == 0);

  printf(fails ? "%d checks FAILED\n" : "PASSED\n", fails);
  return fails != 0;
}
