#pragma once
// Walks a copied stack with the unwind data of the 64-bit images (.pdata, UNWIND_INFO versions 1 and 2). RtlVirtualUnwind can't: it reads
// the thread's real stack, which has moved on by then, and it takes locks that a stopped thread may hold.
#include <cstdint>
#include <vector>

namespace overlap {

struct Regs {
  uint64_t r[16];  // rax rcx rdx rbx rsp rbp rsi rdi r8..r15, as the unwind codes count them
  uint64_t rip;
};

struct StackCopy {
  const uint8_t* bytes;
  uint64_t from, to;  // the addresses it was copied from
  bool read(uint64_t at, uint64_t* v) const;
};

struct Image {
  uint64_t base = 0, size = 0;
  const uint32_t* functions = nullptr;  // RUNTIME_FUNCTION: begin, end, unwind info
  uint32_t count = 0;
};
Image image_at(const void* base);

struct Images {
  std::vector<Image> list;  // sorted by base
  void add(const void* base);
  const Image* of(uint64_t address) const;
};

// The function an address is in: its start, or the address itself where the image knows none (a leaf); 0 outside all images.
uint64_t function_of(const Images& images, uint64_t address);

// One frame up. False: outside the images, off the copy, or data it doesn't know.
bool unwind_step(const Images& images, const StackCopy& stack, Regs& regs, bool innermost);

}  // namespace overlap
