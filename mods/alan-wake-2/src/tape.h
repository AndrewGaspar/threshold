#pragma once
// Lab only: `quiver lab call <i> frames N [NAME]` saves the next N back buffers, one per present, to
// NAME.raw in the run's folder, for checks that need consecutive frames (flicker). With `frames N NAME ROWS` only ROWS
// lines of each, spread over its height, so that half a minute fits (lab/halves). Nothing exists until asked.
#include <windows.h>

#include <d3d12.h>

#include <string>

namespace overlap {

class Tape {
 public:
  static constexpr UINT kMaxFrames = 32, kMaxRows = 16, kMaxRowFrames = 1800;
  // Any thread. rows 0: whole frames. False: busy, or a bad count.
  bool ask(UINT frames, std::wstring file, UINT rows = 0);
  // The presenting thread, before each present: `buffer` is in the PRESENT state and stays in it.
  void frame(ID3D12CommandQueue* queue, ID3D12Resource* buffer);
  bool idle() const { return state_ == 0; }
  std::string last();  // of the last tape: "ok 30 1920x1080 pitch 7680 format 24" (the height is ROWS with rows), or why it failed

 private:
  bool start(ID3D12CommandQueue* queue, ID3D12Resource* buffer);
  void end(const std::string& why);
  static DWORD WINAPI save(void* self);

  volatile LONG state_ = 0;  // 0 idle, 1 asked, 2 recording, 3 waiting for the GPU and writing
  UINT want_ = 0, got_ = 0, rows_ = 0, height_ = 0;
  std::wstring file_;
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT foot_{};
  UINT64 size_ = 0;  // of one frame
  ID3D12Resource* memory_ = nullptr;
  ID3D12CommandAllocator* allocators_[kMaxFrames]{};  // used in turn
  ID3D12GraphicsCommandList* lists_[kMaxFrames]{};
  ID3D12Fence* fence_ = nullptr;
  SRWLOCK lock_ = SRWLOCK_INIT;
  std::string last_ = "none yet";
};

void tape_register();

}  // namespace overlap
