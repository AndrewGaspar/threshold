// src/tape.cpp on a real Direct3D 12 device under Wine: every frame gets its own colour, and the file must
// hold them in order. Skipped where there is no device.
#include <dxgi1_4.h>

#include <cstdio>
#include <vector>

#include "tape.h"

int main() {
  ID3D12Device* dev = nullptr;
  if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**)&dev))) return puts("SKIPPED: no device"), 0;
  D3D12_COMMAND_QUEUE_DESC qd{};
  ID3D12CommandQueue* q = nullptr;
  dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&q);
  D3D12_HEAP_PROPERTIES hp{};
  hp.Type = D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC d{};
  d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D, d.Width = 100, d.Height = 50, d.DepthOrArraySize = 1, d.MipLevels = 1;
  d.Format = DXGI_FORMAT_R8G8B8A8_UNORM, d.SampleDesc.Count = 1, d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
  ID3D12Resource* tex = nullptr;
  dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_PRESENT, nullptr, __uuidof(ID3D12Resource), (void**)&tex);
  D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
  ID3D12DescriptorHeap* heap = nullptr;
  dev->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), (void**)&heap);
  auto rtv = heap->GetCPUDescriptorHandleForHeapStart();
  dev->CreateRenderTargetView(tex, nullptr, rtv);
  static overlap::Tape tape;
  const UINT n = 8;
  bool ok = !tape.ask(0, L"") && !tape.ask(33, L"") && tape.ask(n, L"tape.raw") && !tape.ask(1, L"other.raw");
  for (UINT i = 0; i < n + 2; i++) {
    ID3D12CommandAllocator* a = nullptr;
    ID3D12GraphicsCommandList* l = nullptr;
    dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), (void**)&a);
    dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, a, nullptr, __uuidof(ID3D12GraphicsCommandList), (void**)&l);
    D3D12_RESOURCE_BARRIER b{};
    b.Transition = {tex, 0, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET};
    l->ResourceBarrier(1, &b);
    const float c[4] = {float(i + 1) * 10 / 255, 0, 0, 1};
    l->ClearRenderTargetView(rtv, c, 0, nullptr);
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    l->ResourceBarrier(1, &b);
    l->Close();
    ID3D12CommandList* run = l;
    q->ExecuteCommandLists(1, &run);
    tape.frame(q, tex);
  }
  for (int i = 0; !tape.idle() && i < 500; i++) Sleep(10);
  printf("%s\n", tape.last().c_str());
  std::vector<unsigned char> f(1 << 20);
  FILE* h = fopen("tape.raw", "rb");
  const size_t got = h ? fread(f.data(), 1, f.size(), h) : 0;
  const size_t pitch = 512, frame = pitch * 50;
  ok = ok && got == frame * n;
  for (UINT i = 0; ok && i < n; i++) ok = f[frame * i] == (i + 1) * 10 && f[frame * i + pitch * 49 + 99 * 4] == (i + 1) * 10;
  puts(ok ? "PASSED" : "FAILED");
  return !ok;
}
