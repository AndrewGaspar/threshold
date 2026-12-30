#pragma once
#include <cstddef>
#include <cstdint>

// Textures of the engine's pool, for the HUD's pictures. The renderer's thread.
namespace aberrant {

// The engine's texture, a handle to the d3d one: {d3d texture, u32 width, u32 height, .., u8 format at 0x14}.
struct Texture {
  void* d3d;
  uint32_t width, height, unknown;
  uint8_t format;
};
static_assert(offsetof(Texture, format) == 0x14);
constexpr size_t kD3dFormat = 0x14;  // in the d3d one, which starts with its u32 width and height

bool textures_ok();  // the functions are where they should be
Texture* take(uint32_t w, uint32_t h, uint8_t format, const char* name);  // null: none
Texture* take_like(const void* desc, const char* name);  // the engine's own description of one, 0x2c bytes
void give(Texture* t);  // back; null is fine
// All of `from` (a d3d texture) over all of `to`: binds, samples between texels.
void stretch(void* from, Texture* to);
uint32_t textures_taken();

}  // namespace aberrant
