#include "tape.h"

#include <cstdio>

namespace overlap {
namespace {
template <typename T>
void drop(T*& p) {
  if (p) p->Release();
  p = nullptr;
}
}  // namespace

bool Tape::ask(UINT frames, std::wstring file, UINT rows) {
  if (!frames || frames > (rows ? kMaxRowFrames : kMaxFrames) || rows > kMaxRows || state_ != 0) return false;
  want_ = frames, got_ = 0, rows_ = rows, file_ = std::move(file);
  InterlockedExchange(&state_, 1);
  return true;
}

std::string Tape::last() {
  AcquireSRWLockShared(&lock_);
  std::string s = last_;
  ReleaseSRWLockShared(&lock_);
  return s;
}

void Tape::end(const std::string& why) {
  for (auto*& l : lists_) drop(l);
  for (auto*& a : allocators_) drop(a);
  drop(fence_), drop(memory_);
  AcquireSRWLockExclusive(&lock_);
  last_ = why;
  ReleaseSRWLockExclusive(&lock_);
  InterlockedExchange(&state_, 0);
}

bool Tape::start(ID3D12CommandQueue* queue, ID3D12Resource* buffer) {
  ID3D12Device* dev = nullptr;
  if (FAILED(buffer->GetDevice(__uuidof(ID3D12Device), (void**)&dev))) return false;
  D3D12_RESOURCE_DESC d = buffer->GetDesc();
  dev->GetCopyableFootprints(&d, 0, 1, 0, &foot_, nullptr, nullptr, &size_);
  height_ = d.Height;
  if (rows_) foot_.Footprint.Height = rows_, size_ = UINT64(foot_.Footprint.RowPitch) * rows_;
  size_ = (size_ + 511) & ~UINT64(511);  // where the next frame may start
  D3D12_HEAP_PROPERTIES hp{};
  hp.Type = D3D12_HEAP_TYPE_READBACK;
  D3D12_RESOURCE_DESC rd{};
  rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  rd.Width = size_ * want_, rd.Height = 1, rd.DepthOrArraySize = 1, rd.MipLevels = 1, rd.SampleDesc.Count = 1;
  rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  const D3D12_COMMAND_LIST_TYPE type = queue->GetDesc().Type;
  bool ok = SUCCEEDED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                   __uuidof(ID3D12Resource), (void**)&memory_)) &&
            SUCCEEDED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&fence_));
  for (UINT i = 0; ok && i < want_ && i < kMaxFrames; i++)
    ok = SUCCEEDED(dev->CreateCommandAllocator(type, __uuidof(ID3D12CommandAllocator), (void**)&allocators_[i])) &&
         SUCCEEDED(dev->CreateCommandList(0, type, allocators_[i], nullptr, __uuidof(ID3D12GraphicsCommandList), (void**)&lists_[i]));
  dev->Release();
  return ok;
}

void Tape::frame(ID3D12CommandQueue* queue, ID3D12Resource* buffer) {
  if (state_ != 1 && state_ != 2) return;
  if (state_ == 1) {
    if (!queue || !buffer || !start(queue, buffer)) return end("failed: no resources");
    state_ = 2;
  }
  const UINT slot = got_ % kMaxFrames;
  ID3D12GraphicsCommandList* l = lists_[slot];
  if (got_ >= kMaxFrames) {  // its last use was kMaxFrames frames ago, so this doesn't wait in practice
    const UINT64 before = got_ - kMaxFrames + 1;
    if (fence_->GetCompletedValue() < before) fence_->SetEventOnCompletion(before, nullptr);
    allocators_[slot]->Reset();
    l->Reset(allocators_[slot], nullptr);
  }
  D3D12_RESOURCE_BARRIER b{};
  b.Transition = {buffer, 0, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE};
  l->ResourceBarrier(1, &b);
  D3D12_TEXTURE_COPY_LOCATION from{}, to{};
  from.pResource = buffer, from.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  to.pResource = memory_, to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, to.PlacedFootprint = foot_;
  to.PlacedFootprint.Offset = size_ * got_;
  if (!rows_) l->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
  for (UINT i = 0; i < rows_; i++) {  // the middle of each of `rows_` equal bands
    const UINT y = (2 * i + 1) * height_ / (2 * rows_);
    const D3D12_BOX line{0, y, 0, foot_.Footprint.Width, y + 1, 1};
    l->CopyTextureRegion(&to, 0, i, 0, &from, &line);
  }
  std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
  l->ResourceBarrier(1, &b);
  bool ok = SUCCEEDED(l->Close());
  if (ok) {
    ID3D12CommandList* run = l;
    queue->ExecuteCommandLists(1, &run);
    ok = SUCCEEDED(queue->Signal(fence_, ++got_));
  }
  if (ok && got_ < want_) return;
  if (!ok) want_ = 0;  // what was submitted still has to finish before anything is freed
  state_ = 3;
  HANDLE t = CreateThread(nullptr, 0, save, this, 0, nullptr);
  if (t) CloseHandle(t);
  else save(this);
}

DWORD WINAPI Tape::save(void* self) {
  Tape& t = *static_cast<Tape*>(self);
  for (int i = 0; t.fence_->GetCompletedValue() < t.got_; i++) {
    if (i == 1000) {  // 10 s: the GPU may still write there, so nothing is freed and no other tape can start
      AcquireSRWLockExclusive(&t.lock_);
      t.last_ = "failed: the GPU never finished";
      ReleaseSRWLockExclusive(&t.lock_);
      return 0;
    }
    Sleep(10);
  }
  if (!t.want_) return t.end("failed: a frame wasn't copied"), 0;
  void* p = nullptr;
  if (FAILED(t.memory_->Map(0, nullptr, &p))) return t.end("failed: no access to the copies"), 0;
  const auto& f = t.foot_.Footprint;
  HANDLE h = CreateFileW(t.file_.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  bool ok = h != INVALID_HANDLE_VALUE;
  for (UINT i = 0; ok && i < t.want_; i++) {
    DWORD n = 0;
    ok = WriteFile(h, static_cast<char*>(p) + t.size_ * i, f.RowPitch * f.Height, &n, nullptr) && n == f.RowPitch * f.Height;
  }
  if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  t.memory_->Unmap(0, nullptr);
  char s[128];
  snprintf(s, sizeof s, "%s %u %ux%u pitch %u format %d", ok ? "ok" : "failed: file", t.want_, f.Width, f.Height, f.RowPitch, int(f.Format));
  t.end(s);
  return 0;
}

}  // namespace overlap
