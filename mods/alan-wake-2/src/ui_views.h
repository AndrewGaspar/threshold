#pragma once
// ui::UIRenderer's views: a std::map, nodes {left, parent, right, u8 colour, u8 is the end}. Offsets in engine.h.
#include "engine.h"

namespace overlap {

inline uint8_t* next_view(uint8_t* n) {
  auto to = [](uint8_t* p, size_t side) { return field<uint8_t*>(p, side); };
  if (uint8_t* r = to(n, 0x10); !r[kNodeEnd]) {
    while (!to(r, 0)[kNodeEnd]) r = to(r, 0);
    return r;
  }
  uint8_t* up = to(n, 8);
  while (!up[kNodeEnd] && n == to(up, 0x10)) n = up, up = to(n, 8);
  return up;
}

// The views over the whole screen that are shown now: f(where the node keeps its pooled texture) for each that has one.
template <typename F>
void each_shown_view(void* ui, F f) {
  uint8_t* const head = field<uint8_t*>(ui, kUiViews);
  for (uint8_t* node = field<uint8_t*>(head, 0); !node[kNodeEnd]; node = next_view(node))
    if (node[kNodeShown] && !field<uint32_t>(node, kNodeKind) && field<void*>(node, kNodeTexture)) f(reinterpret_cast<void**>(node + kNodeTexture));
}

}  // namespace overlap
