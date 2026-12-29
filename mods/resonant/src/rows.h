#pragma once
#include <cstdint>
#include <vector>

struct ID3D12CommandQueue;

// Rows of one of the engine's depth textures (R16 or R32 float), read back without waiting for the GPU.
// All calls on the thread that presents.
namespace aberrant {

// Copy `rows` evenly spread rows of the engine's d3d texture (game.h, D3dTexture) on its own queue, after what
// was submitted so far. False: not the texture we expect (width x height), or the GPU is too far behind.
bool rows_request(const void* texture, uint32_t width, uint32_t height, ID3D12CommandQueue* queue, int rows, uint64_t tag);
// The newest copy that is done: every `step`th value of each row. False: none since the last call.
bool rows_result(std::vector<float>& out, int step, uint64_t* tag);
const char* rows_why();  // why the last request failed

}  // namespace aberrant
