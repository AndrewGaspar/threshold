// Runs src/picture_engine.cpp itself, with stand-ins for the engine's functions, pool and thread block.
// It would have caught r16's crash (the thread's block was read one pointer too deep). Build and run: test/run
#include <windows.h>

#include <intrin.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

#include "MinHook.h"
#include "core/hook.h"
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
static void check_context(void* c) { wrong_context += c != block.data() + kTlsContext; }

// Code of our own behind the first bytes of the game's functions, so that the real MinHook decides:
// set viewport's (VEX) then a jump, and set rectangle's then a call of f_rect.
static uint8_t* code;
static uint8_t *c_viewport, *c_rect, *c_end;
static Box last_rect;
static void f_rect(void* c, const float* r) { check_context(c), last_rect = {int(r[0]), int(r[1]), int(r[2]), int(r[3])}; }
static uint8_t* put(uint8_t* p, std::initializer_list<int> b) { for (int x : b) *p++ = uint8_t(x); return p; }
static uint8_t* put64(uint8_t* p, void* v) { memcpy(p, &v, 8); return p + 8; }
static void make_code() {
  code = static_cast<uint8_t*>(VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
  c_rect = code;  // mov r11, rsp; sub rsp, 0xf8; mov rax, f_rect; call rax; add rsp, 0xf8; ret
  uint8_t* p = put(c_rect, {0x4c, 0x8b, 0xdc, 0x48, 0x81, 0xec, 0xf8, 0, 0, 0, 0x48, 0xb8});
  p = put(put64(p, (void*)f_rect), {0xff, 0xd0, 0x48, 0x81, 0xc4, 0xf8, 0, 0, 0, 0xc3});
  c_viewport = code + 0x100;  // the VEX start; then rect pointer (in r8 here) to rdx and a jump, as the game's tail
  p = put(c_viewport, {0xc5, 0xf8, 0x57, 0xc0, 0xc5, 0xfa, 0x2a, 0xc2, 0x4c, 0x89, 0xc2, 0x48, 0xb8});
  put(put64(p, c_rect), {0xff, 0xe0});
  c_end = code + 0x200;  // sub rsp, 0x28; mov rax, c_viewport; call rax; add rsp, 0x28; ret
  p = put(c_end, {0x48, 0x83, 0xec, 0x28, 0x48, 0xb8});
  put(put64(p, c_viewport), {0xff, 0xd0, 0x48, 0x83, 0xc4, 0x28, 0xc3});
}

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
  return r == rva::kSetRect && th::hook_fn(c_rect, detour, original, "set rectangle");
}
template <> uint8_t* global_at<uint8_t>(uintptr_t r) { return r == rva::kEndViewportReturn ? c_end + 16 : nullptr; }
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

  make_code();
  CHECK(th::hook_init());
  CHECK(!picture_refusal(ri.data()).empty());  // not prepared
  CHECK(picture_prepare());                    // without the hook that MinHook refuses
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

  // Side by side at full size: only the end's own viewport becomes twice as wide, and only inside the end.
  void* none = nullptr;
  CHECK(MH_CreateHook(c_viewport, (void*)f_viewport, &none) == MH_ERROR_UNSUPPORTED_FUNCTION);  // why the hook sits behind it (r15)
  CHECK(picture_prepare_wide());
  const float rect[6] = {0, 0, 1920, 1080, 0, 1};
  void* ctx = block.data() + kTlsContext;
  auto from_end = [&] { reinterpret_cast<void (*)(void*, int, const float*)>(c_end)(ctx, 0, rect); };
  auto from_elsewhere = [&] { reinterpret_cast<void (*)(void*, const float*)>(c_rect)(ctx, rect); };
  const Box one{0, 0, 1920, 1080}, two{0, 0, 3840, 1080};
  from_end();
  CHECK(last_rect == one);
  picture_wide_end(true);
  clip = {};
  from_elsewhere();
  CHECK(last_rect == one && clip == Box{});
  from_end();
  CHECK(last_rect == two && clip == two);
  picture_wide_end(false);
  from_end();
  CHECK(last_rect == one && !wrong_context);

  printf(fails ? "%d checks FAILED\n" : "PASSED\n", fails);
  return fails != 0;
}
