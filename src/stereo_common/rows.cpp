#include "rows.h"

#include <windows.h>
// after windows.h
#include <d3d12.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace th::stereo_common {
namespace {

constexpr int kSlots = 6, kMaxRows = 96;
struct Slot {
  ID3D12CommandAllocator* alloc = nullptr;
  ID3D12GraphicsCommandList* list = nullptr;
  uint64_t fence = 0, tag = 0;  // fence 0: nothing to read
  uint32_t width = 0, texel = 0;
  int rows = 0;
} g_slots[kSlots];
ID3D12Device* g_dev = nullptr;
ID3D12Fence* g_fence = nullptr;
ID3D12Resource* g_buf = nullptr;
uint8_t* g_map = nullptr;
uint32_t g_pitch = 0;
uint64_t g_last = 0;  // fence value
int g_pos = 0;
bool g_failed = false;
const char* g_why = "";

bool no(const char* why) {
  g_why = why;
  return false;
}
bool done(uint64_t v) { return g_fence->GetCompletedValue() >= v; }

// The engine's memory may not be what we think: read it so that a bad address is an error, not a crash.
bool peek(const void* from, void* to, size_t n) {
  SIZE_T got = 0;
  return from && ReadProcessMemory(GetCurrentProcess(), from, to, n, &got) && got == n;
}
// A COM object has its vtable in a module.
bool is_object(const void* p) {
  static const void* good = nullptr;
  const void* vt;
  if (!peek(p, &vt, sizeof vt)) return false;
  if (vt == good) return true;
  HMODULE m;
  if (!vt || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                 static_cast<const wchar_t*>(vt), &m))
    return false;
  good = vt;
  return true;
}

bool init(ID3D12CommandQueue* queue) {
  if (g_dev) return true;
  if (g_failed) return no("no Direct3D objects");
  g_failed = true;
  if (FAILED(queue->GetDevice(__uuidof(ID3D12Device), (void**)&g_dev))) return no("no Direct3D device");
  bool ok = SUCCEEDED(g_dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&g_fence));
  for (Slot& s : g_slots) {
    ok = ok && SUCCEEDED(g_dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator),
                                                       (void**)&s.alloc)) &&
         SUCCEEDED(g_dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, s.alloc, nullptr,
                                            __uuidof(ID3D12GraphicsCommandList), (void**)&s.list)) &&
         SUCCEEDED(s.list->Close());
  }
  if (!ok) {
    g_dev = nullptr;
    return no("no Direct3D objects");
  }
  g_failed = false;
  return true;
}

bool make_buffer(uint32_t pitch) {
  if (g_buf && g_pitch >= pitch) return true;
  if (!done(g_last)) return no("the GPU still writes the smaller buffer");
  if (g_buf) g_buf->Release(), g_buf = nullptr;
  for (Slot& s : g_slots) s.fence = 0;
  D3D12_HEAP_PROPERTIES hp{};
  hp.Type = D3D12_HEAP_TYPE_READBACK;
  D3D12_RESOURCE_DESC d{};
  d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  d.Width = uint64_t(pitch) * kMaxRows * kSlots;
  d.Height = d.DepthOrArraySize = d.MipLevels = 1;
  d.SampleDesc.Count = 1;
  d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  void* map = nullptr;
  if (FAILED(g_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                            __uuidof(ID3D12Resource), (void**)&g_buf)))
    return g_buf = nullptr, no("no buffer");
  if (FAILED(g_buf->Map(0, nullptr, &map))) return g_buf->Release(), g_buf = nullptr, no("no buffer");
  g_map = static_cast<uint8_t*>(map);
  g_pitch = pitch;
  return true;
}

float half(uint16_t h) {
  const int e = h >> 10 & 31, m = h & 1023;
  const float v = e == 31 ? (m ? NAN : INFINITY) : e ? std::ldexp(float(m + 1024), e - 25) : std::ldexp(float(m), -24);
  return h & 0x8000 ? -v : v;
}

}  // namespace

const char* rows_why() { return g_why; }

bool rows_request(const RowsTexture& l, const void* texture, uint32_t width, uint32_t height, ID3D12CommandQueue* queue, int rows,
                  uint64_t tag) {
  uint8_t t[0x100];
  const size_t size = std::max({l.width + 4, l.height + 4, l.flags + 4, l.untracked + 1, l.resource + 8, l.holder + 8, l.in_place + l.value + 4});
  uint32_t w, h, flags;
  const void* holder;
  ID3D12Resource* r;
  if (!queue || rows < 1 || rows > kMaxRows) return no("no queue");
  if (size > sizeof t || !peek(texture, t, size)) return no("no texture");
  memcpy(&w, t + l.width, 4), memcpy(&h, t + l.height, 4), memcpy(&flags, t + l.flags, 4);
  memcpy(&holder, t + l.holder, 8), memcpy(&r, t + l.resource, 8);
  if (w != width || h != height || !w || !h) return no("another size");
  if (!is_object(r)) return no("no resource");
  // The state it was left in, in a block of its own or in place, if the engine tracks it.
  const bool tracked = !(flags & 0x30) && !t[l.untracked];
  uint32_t state;
  if (!holder) memcpy(&state, t + l.in_place + l.value, 4);
  else if (!peek(static_cast<const uint8_t*>(holder) + l.value, &state, 4)) return no("no state");
  const D3D12_RESOURCE_DESC d = r->GetDesc();
  const uint32_t texel = d.Format == DXGI_FORMAT_R16_FLOAT ? 2 : d.Format == DXGI_FORMAT_R32_FLOAT ? 4 : 0;
  if (!texel || d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || d.SampleDesc.Count != 1 || d.Width != w || d.Height != h)
    return no("another format");
  if (!init(queue)) return false;
  // Each row is a footprint of its own, which starts at a multiple of 512 bytes.
  if (!make_buffer((w * texel + 511) & ~511u)) return false;
  Slot& s = g_slots[g_pos];
  if (s.fence && !done(s.fence)) return no("the GPU is behind");
  s.fence = 0;
  if (FAILED(s.alloc->Reset()) || FAILED(s.list->Reset(s.alloc, nullptr))) return no("no command list");
  auto barrier = [&](uint32_t from, uint32_t to) {
    if (!tracked || from == to) return;
    D3D12_RESOURCE_BARRIER b{};
    b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATES(from), D3D12_RESOURCE_STATES(to)};
    s.list->ResourceBarrier(1, &b);
  };
  barrier(state, D3D12_RESOURCE_STATE_COPY_SOURCE);
  D3D12_TEXTURE_COPY_LOCATION from{}, to{};
  from.pResource = r;
  from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  to.pResource = g_buf;
  to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
  to.PlacedFootprint.Footprint = {d.Format, w, 1, 1, g_pitch};
  for (int i = 0; i < rows; i++) {
    const uint32_t y = uint32_t((2 * i + 1) * uint64_t(h) / (2 * rows));
    to.PlacedFootprint.Offset = uint64_t(g_pitch) * uint32_t(g_pos * kMaxRows + i);
    const D3D12_BOX box{0, y, 0, w, y + 1, 1};
    s.list->CopyTextureRegion(&to, 0, 0, 0, &from, &box);
  }
  barrier(D3D12_RESOURCE_STATE_COPY_SOURCE, state);
  if (FAILED(s.list->Close())) return no("no command list");
  ID3D12CommandList* list = s.list;
  queue->ExecuteCommandLists(1, &list);
  queue->Signal(g_fence, ++g_last);
  s.fence = g_last, s.tag = tag, s.width = w, s.texel = texel, s.rows = rows;
  g_pos = (g_pos + 1) % kSlots;
  g_why = "";
  return true;
}

bool rows_result(std::vector<float>& out, int step, uint64_t* tag) {
  if (!g_buf) return false;
  const Slot* best = nullptr;
  for (const Slot& s : g_slots)
    if (s.fence && done(s.fence) && (!best || s.fence > best->fence)) best = &s;
  if (!best) return false;
  out.clear();
  for (int i = 0; i < best->rows; i++) {
    const uint8_t* p = g_map + size_t(g_pitch) * size_t((best - g_slots) * kMaxRows + i);
    for (uint32_t x = uint32_t(step) / 2; x < best->width; x += uint32_t(step)) {
      uint16_t h;
      float f;
      if (best->texel == 2) memcpy(&h, p + x * 2, 2), f = half(h);
      else memcpy(&f, p + x * 4, 4);
      out.push_back(f);
    }
  }
  if (tag) *tag = best->tag;
  const uint64_t newest = best->fence;
  for (Slot& s : g_slots)
    if (s.fence <= newest) s.fence = 0;  // it and the older ones are done with
  return true;
}

}  // namespace th::stereo_common
