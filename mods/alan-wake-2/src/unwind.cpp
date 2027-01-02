#include "unwind.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

namespace overlap {

bool StackCopy::read(uint64_t at, uint64_t* v) const {
  if (at < from || at > to || to - at < 8) return false;
  memcpy(v, bytes + (at - from), 8);
  return true;
}

Image image_at(const void* base) {
  Image m;
  auto* b = static_cast<const uint8_t*>(base);
  auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(b);
  if (dos->e_magic != IMAGE_DOS_SIGNATURE) return m;
  auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(b + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return m;
  m.base = reinterpret_cast<uint64_t>(b), m.size = nt->OptionalHeader.SizeOfImage;
  const auto& d = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
  if (nt->OptionalHeader.NumberOfRvaAndSizes > IMAGE_DIRECTORY_ENTRY_EXCEPTION && d.VirtualAddress && d.VirtualAddress + uint64_t(d.Size) <= m.size)
    m.functions = reinterpret_cast<const uint32_t*>(b + d.VirtualAddress), m.count = d.Size / 12;
  return m;
}

void Images::add(const void* base) {
  if (Image m = image_at(base); m.size) list.insert(std::upper_bound(list.begin(), list.end(), m, [](auto& a, auto& b) { return a.base < b.base; }), m);
}

const Image* Images::of(uint64_t a) const {
  auto it = std::upper_bound(list.begin(), list.end(), a, [](uint64_t v, const Image& m) { return v < m.base; });
  if (it == list.begin()) return nullptr;
  --it;
  return a - it->base < it->size ? &*it : nullptr;
}

namespace {

const uint32_t* entry(const Image& m, uint32_t rva) {
  uint32_t lo = 0, hi = m.count;
  while (lo < hi) {
    uint32_t mid = (lo + hi) / 2;
    m.functions[mid * 3] <= rva ? lo = mid + 1 : hi = mid;
  }
  if (!lo) return nullptr;
  const uint32_t* f = m.functions + (lo - 1) * 3;
  return rva < f[1] ? f : nullptr;
}

struct Info {
  uint8_t version_flags, prolog, codes, frame;
  bool chained() const { return version_flags >> 3 & 4; }
  int version() const { return version_flags & 7; }
  const uint8_t* code(int i) const { return reinterpret_cast<const uint8_t*>(this) + 4 + i * 2; }
  uint32_t slot(int i) const { uint16_t v; return memcpy(&v, code(i), 2), v; }
  const uint32_t* chain() const { return reinterpret_cast<const uint32_t*>(code((codes + 1) & ~1)); }
};
const Info* info(const Image& m, const uint32_t* f) {
  const uint32_t at = f[2] & ~3u;
  return at && at + 4 <= m.size ? reinterpret_cast<const Info*>(m.base + at) : nullptr;
}

int slots(int op, int arg) {
  switch (op) {
    case 1: return arg ? 3 : 2;
    case 4: case 8: return 2;
    case 5: case 9: return 3;
    default: return 1;
  }
}

// Inside an epilogue (pops, then a return) the codes no longer describe the stack.
bool in_epilogue(const Image& m, const StackCopy& s, Regs& g) {
  auto* p = reinterpret_cast<const uint8_t*>(g.rip);
  auto* end = reinterpret_cast<const uint8_t*>(m.base + m.size) - 4;
  Regs t = g;
  for (int i = 0; i < 9 && p < end; i++) {
    const bool high = *p == 0x41;
    const uint8_t b = p[high];
    if (b >= 0x58 && b <= 0x5f) {
      const int reg = b - 0x58 + (high ? 8 : 0);
      if (reg == 4 || !s.read(t.r[4], &t.r[reg])) return false;
      t.r[4] += 8, p += 1 + high;
      continue;
    }
    if (*p == 0xc3 || (*p == 0xf3 && p[1] == 0xc3)) return g = t, true;
    return false;
  }
  return false;
}

}  // namespace

uint64_t function_of(const Images& images, uint64_t a) {
  const Image* m = images.of(a);
  if (!m) return 0;
  const uint32_t* f = m->count ? entry(*m, uint32_t(a - m->base)) : nullptr;
  if (!f) return a;
  for (int i = 0; i < 8; i++) {
    const Info* u = info(*m, f);
    if (!u || !u->chained()) break;
    f = u->chain();
  }
  return m->base + f[0];
}

bool unwind_step(const Images& images, const StackCopy& s, Regs& g, bool innermost) {
  const uint64_t pc = innermost ? g.rip : g.rip - 1;  // a call can be a function's last instruction
  const Image* m = images.of(pc);
  if (!m) return false;
  const uint32_t* f = m->count ? entry(*m, uint32_t(pc - m->base)) : nullptr;
  if (f && !(innermost && in_epilogue(*m, s, g))) {
    uint32_t offset = uint32_t(pc - m->base) - f[0];
    if (!innermost) offset++;
    uint64_t base = 0;
    bool have_base = false;
    for (int depth = 0;; depth++) {
      const Info* u = info(*m, f);
      if (!u || depth > 8 || u->version() < 1 || u->version() > 2) return false;
      if (!have_base) {
        base = g.r[4];
        if (u->frame & 15) {
          bool set = depth || offset >= u->prolog;
          for (int i = 0; !set && i < u->codes; i += slots(u->code(i)[1] & 15, u->code(i)[1] >> 4)) set = (u->code(i)[1] & 15) == 3 && offset >= u->code(i)[0];
          if (set) base = g.r[u->frame & 15] - (u->frame >> 4) * 16;
        }
        have_base = true;
      }
      for (int i = 0; i < u->codes;) {
        const int op = u->code(i)[1] & 15, arg = u->code(i)[1] >> 4;
        const bool done = depth || offset >= u->code(i)[0];
        if (done && op != 6) switch (op) {
          case 0: if (!s.read(g.r[4], &g.r[arg])) return false; g.r[4] += 8; break;
          case 1: g.r[4] += arg ? u->slot(i + 1) | u->slot(i + 2) << 16 : u->slot(i + 1) * 8; break;
          case 2: g.r[4] += arg * 8 + 8; break;
          case 3: g.r[4] = g.r[u->frame & 15] - (u->frame >> 4) * 16; break;
          case 4: if (!s.read(base + u->slot(i + 1) * 8, &g.r[arg])) return false; break;
          case 5: if (!s.read(base + (u->slot(i + 1) | u->slot(i + 2) << 16), &g.r[arg])) return false; break;
          case 8: case 9: break;
          default: return false;  // an exception's frame, or a code of another version
        }
        i += slots(op, arg);
      }
      if (!u->chained()) break;
      f = u->chain();
    }
  }
  if (!s.read(g.r[4], &g.rip)) return false;
  g.r[4] += 8;
  return true;
}

}  // namespace overlap
