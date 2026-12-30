#include "textures.h"

#include <atomic>

#include "game.h"

namespace aberrant {
namespace {

constexpr uintptr_t kPool = 0x61176b0;  // pointer: the engine's texture pool
struct TextureDesc {
  uint32_t width, height, depth = 1, mips = 1;
  uint8_t format;
  uint32_t flags = 1;
  uint32_t clear[4]{};
  uint32_t last = ~0u;
};
static_assert(sizeof(TextureDesc) == 0x2c);
constexpr Target kTake{"take a texture", 0x2ff9af0,  // (pool, desc, name, out: null before)
                       "48 89 5c 24 20 4c 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8d 6c 24 d9 48 81 ec d0 00 00 00 4d 8b e9 49 8b f0"};
constexpr Target kToTarget{"barrier to render target", 0x1d6d830,
                           "48 89 5c 24 08 57 48 83 ec 40 65 48 8b 04 25 58 00 00 00 48 8b f9 8b 15 ?? ?? ?? ?? 48 8b 1c d0"};
constexpr Target kToShader{"barrier to shader resource", 0x1d6d580,
                           "48 89 5c 24 08 57 48 83 ec 40 65 48 8b 04 25 58 00 00 00 48 8b d9 8b 15 ?? ?? ?? ?? 48 8b 3c d0"};

std::atomic<uint32_t> g_textures{0};

}  // namespace

bool textures_ok() {  // the drawing one is the pair's: checked and hooked there
  bool ok = true;
  for (const Target* t : {&kTake, &kGiveBack, &kToTarget, &kToShader}) ok &= target_ok(*t);
  return ok;
}
uint32_t textures_taken() { return g_textures; }

Texture* take(uint32_t w, uint32_t h, uint8_t format, const char* name) {
  const TextureDesc d{.width = w, .height = h, .format = format};
  return take_like(&d, name);
}
Texture* take_like(const void* desc, const char* name) {
  Texture* t = nullptr;
  target_fn<void (*)(void*, const void*, const char*, Texture**)>(kTake)(global<void*>(kPool), desc, name, &t);
  if (t) g_textures++;
  return t;
}
void give(Texture* t) {
  if (t) target_fn<void (*)(void*)>(kGiveBack)(t), g_textures--;
}
void stretch(void* from, Texture* to) {
  Texture source{.d3d = from};
  auto to_target = target_fn<void (*)(void*)>(kToTarget), to_shader = target_fn<void (*)(void*)>(kToShader);
  to_shader(from), to_target(to->d3d);
  target_fn<void (*)(void*, void*, int, float, char)>(kDrawGamma)(&source, to, 0, 1.f, 0);
  to_shader(to->d3d);
}

}  // namespace aberrant
