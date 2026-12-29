// The depth reading (rows.cpp) on a real Direct3D 12 device (mods/*/test/run: Wine's own, on the integrated GPU if
// there is one): a texture with known rows, described the way the engine describes its textures.
#include <windows.h>
#include <d3d12.h>

#include <cstdio>
#include <cstring>
#include <vector>

#include "stereo_common/rows.h"

using namespace th::stereo_common;
// CONTROL Resonant's, and another one.
static constexpr RowsTexture kLayouts[] = {{.width = 0x00, .height = 0x04, .flags = 0x2c, .untracked = 0x40, .resource = 0x58, .holder = 0x30, .in_place = 0x30, .value = 0x08},
                                           {.width = 0x00, .height = 0x04, .flags = 0x28, .untracked = 0x50, .resource = 0x70, .holder = 0x40, .in_place = 0x30, .value = 0x18}};
static RowsTexture layout;

static int fails = 0;
#define CHECK(c) \
  do { \
    bool ok_ = (c); \
    printf("%s line %d: %s\n", ok_ ? "ok  " : "FAIL", __LINE__, #c); \
    fails += !ok_; \
  } while (0)

static ID3D12Device* dev;
static ID3D12CommandQueue* queue;
static ID3D12Resource* make(D3D12_HEAP_TYPE heap, const D3D12_RESOURCE_DESC& d, D3D12_RESOURCE_STATES st) {
  D3D12_HEAP_PROPERTIES hp{};
  hp.Type = heap;
  ID3D12Resource* r = nullptr;
  dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, st, nullptr, __uuidof(ID3D12Resource), (void**)&r);
  return r;
}

struct Texture {
  uint8_t b[0x100] = {};
  uint8_t holder[32] = {};
  Texture(uint32_t w, uint32_t h, ID3D12Resource* r, uint32_t state, bool own_block) {
    memcpy(b + layout.width, &w, 4), memcpy(b + layout.height, &h, 4), memcpy(b + layout.resource, &r, 8);
    void* p = holder;
    if (own_block) memcpy(b + layout.holder, &p, 8);
    memcpy((own_block ? holder : b + layout.in_place) + layout.value, &state, 4);
  }
};

int main() {
  auto create = (PFN_D3D12_CREATE_DEVICE)(void*)GetProcAddress(LoadLibraryW(L"d3d12.dll"), "D3D12CreateDevice");
  if (!create || FAILED(create(nullptr, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**)&dev))) {
    puts("SKIPPED: no Direct3D 12 device");
    return 0;
  }
  D3D12_COMMAND_QUEUE_DESC qd{};
  dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&queue);
  constexpr uint32_t W = 1000, H = 360;
  const D3D12_RESOURCE_STATES kState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
  for (DXGI_FORMAT fmt : {DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R32_FLOAT}) {
    const uint32_t texel = fmt == DXGI_FORMAT_R16_FLOAT ? 2 : 4, pitch = (W * texel + 255) & ~255u;
    D3D12_RESOURCE_DESC td{}, bd{};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = W, td.Height = H, td.DepthOrArraySize = 1, td.MipLevels = 1, td.Format = fmt, td.SampleDesc.Count = 1;
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bd.Width = uint64_t(pitch) * H, bd.Height = bd.DepthOrArraySize = bd.MipLevels = 1, bd.SampleDesc.Count = 1;
    bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ID3D12Resource *t = make(D3D12_HEAP_TYPE_DEFAULT, td, D3D12_RESOURCE_STATE_COPY_DEST),
                   *up = make(D3D12_HEAP_TYPE_UPLOAD, bd, D3D12_RESOURCE_STATE_GENERIC_READ);
    CHECK(t && up);
    if (!t || !up) return 1;
    void* map;
    up->Map(0, nullptr, &map);
    // 2 m in the left half, the row number's power of two in the right one.
    for (uint32_t y = 0; y < H; y++)
      for (uint32_t x = 0; x < W; x++) {
        const int e = x < W / 2 ? 1 : int(y / 40);
        const uint16_t h = uint16_t((e + 15) << 10);
        const float f = float(1 << e);
        memcpy(static_cast<uint8_t*>(map) + y * pitch + x * texel, texel == 2 ? (const void*)&h : &f, texel);
      }
    ID3D12CommandAllocator* a;
    ID3D12GraphicsCommandList* l;
    ID3D12Fence* fence;
    dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), (void**)&a);
    dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, a, nullptr, __uuidof(ID3D12GraphicsCommandList), (void**)&l);
    dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&fence);
    D3D12_TEXTURE_COPY_LOCATION from{}, to{};
    from.pResource = up, from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, from.PlacedFootprint.Footprint = {fmt, W, H, 1, pitch};
    to.pResource = t, to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    l->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
    D3D12_RESOURCE_BARRIER b{};
    b.Transition = {t, 0, D3D12_RESOURCE_STATE_COPY_DEST, kState};
    l->ResourceBarrier(1, &b);
    l->Close();
    ID3D12CommandList* cl = l;
    queue->ExecuteCommandLists(1, &cl);
    queue->Signal(fence, 1);

    for (const RowsTexture& now : kLayouts) {
    layout = now;
    Texture in_place(W, H, t, kState, false), block(W, H, t, kState, true);
    std::vector<float> z;
    uint64_t tag = 0;
    CHECK(!rows_result(z, 32, &tag));
    for (const Texture* x : {&in_place, &block}) {
      CHECK(rows_request(layout, x->b, W, H, queue, 18, 7));
      CHECK(rows_request(layout, x->b, W, H, queue, 18, 8));
      bool got = false;
      for (int i = 0; i < 200 && (!got || tag != 8); i++) Sleep(5), got |= rows_result(z, 32, &tag);
      CHECK(got && tag == 8 && z.size() == 18 * 31);
      bool right = z.size() == 18 * 31;
      for (size_t i = 0; right && i < z.size(); i++) right = z[i] == (i % 31 * 32 + 16 < W / 2 ? 2.f : float(1 << ((i / 31 * 20 + 10) / 40)));
      CHECK(right);
      CHECK(!rows_result(z, 32, &tag));
    }
    // What isn't that texture is refused, not used.
    CHECK(!rows_request(layout, in_place.b, W + 1, H, queue, 18, 9));
    CHECK(!rows_request(layout, nullptr, W, H, queue, 18, 9) && !rows_request(layout, (void*)0x1234567, W, H, queue, 18, 9));
    Texture none(W, H, nullptr, kState, false), wild(W, H, (ID3D12Resource*)0x1000, kState, false),
        data(W, H, (ID3D12Resource*)in_place.b, kState, false), other(W, H, up, kState, false);
    for (const Texture* x : {&none, &wild, &data, &other}) CHECK(!rows_request(layout, x->b, W, H, queue, 18, 9));
    }
  }
  puts(fails ? "FAILED" : "PASSED");
  return fails != 0;
}
