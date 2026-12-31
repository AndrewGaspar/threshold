#pragma once
#include <cstddef>
#include <cstdint>

// What the UI library hands to the game to draw (rva::kUiExecute): lists of commands and the constants they use.
namespace overlap {

struct Commands {
  const uint32_t (*list)[2];  // kind, offset of its arguments in `data`
  const uint8_t* data;
  uint32_t count, unused;
};
static_assert(sizeof(Commands) == 0x18);
struct Constants {
  int32_t id;
  uint32_t unused;
  const uint8_t* data;
  uint64_t unused2;
};
static_assert(sizeof(Constants) == 0x18);

enum : uint32_t {
  kSetConstants = 3,   // {id, offset into its data}: into the slot the id belongs to; slot 0 is the transform, 64 bytes
  kVertexBuffer = 4,   // {id}
  kIndexBuffer = 5,    // {id}
  kDraw = 6,           // {count, start, base vertex}
  kDrawEffect = 7,     // the same and a texture, a transform, ..
  kSetTarget = 8,      // {colour id, depth id}: viewport and cut become all of it
  kClear = 9,
  kScissor = 0xa,      // {u8 on, float x, y, w, h} in texels
  kResolve = 0xc,
  kTextures = 0xe,     // {slot, count, ids..}
  kBeginPass = 0x18,   // {colour id, ..}
};
constexpr size_t kEffectTexture = 0x10, kEffectTransform = 0x80, kEffectSize = 0xe8, kPassResolves = 0x2c;

using Execute = void (*)(void*, const Commands*, uint32_t, const Constants*, uint32_t);

}  // namespace overlap
