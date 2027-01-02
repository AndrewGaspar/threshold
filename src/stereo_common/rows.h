#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

struct ID3D12CommandQueue;

// Rows of one of the engine's depth textures (R16 or R32 float), read back without waiting for the GPU.
// All calls on one thread, the one that renders: not in the swapchain's Present if frame generation may call that on another.
namespace th::stereo_common {

// Byte offsets in the engine's d3d texture, which each game's build has elsewhere.
struct RowsTexture {
  size_t width, height, flags;  // u32
  size_t untracked;             // u8
  size_t resource;              // ID3D12Resource*
  size_t holder;                // pointer to the block with the state; null: that block is in place, ...
  size_t in_place;              // ... here
  size_t value;                 // u32 in that block: the state the texture was left in
};

// Copy `rows` evenly spread rows of the engine's d3d texture on its own queue, after what
// was submitted so far. False: not the texture we expect (width x height), or the GPU is too far behind.
bool rows_request(const RowsTexture& layout, const void* texture, uint32_t width, uint32_t height, ID3D12CommandQueue* queue, int rows,
                  uint64_t tag);
// The newest copy that is done: every `step`th value of each row. False: none since the last call.
bool rows_result(std::vector<float>& out, int step, uint64_t* tag);
const char* rows_why();  // why the last request failed

}  // namespace th::stereo_common
