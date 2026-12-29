#pragma once
// Which render sizes are left alone for an output size. No Windows or game code: tested on the host by
// tools/render-size-test.cpp.

namespace th {

// At or below the output: any size. Above it, on either axis: only what Control's own menu offers for that
// output (addDLSSResolutionOptions, coregame 0x1cad00; re/dlss.md 5): the output times 1.25, 4/3 or 1.5, rounded
// to the nearest pixel, neither side over 8192, and only if m_ePostProcessQuality isn't 1 (DLSS would then run
// after post-processing, where a size above the output goes black). Anything else above the output is a size
// the game wrote by mistake or left over from another display.
// Not told apart: a leftover that is also a menu size for the new output (5120x1440 at 3840x1080 is 4/3).
constexpr bool render_size_allowed(int w, int h, int out_w, int out_h, int post_quality) {
  if (w <= out_w && h <= out_h) return true;
  if (post_quality == 1 || w > 8192 || h > 8192) return false;
  constexpr double kFactors[] = {1.25, 4.0 / 3.0, 1.5};
  for (double f : kFactors) {
    const double dw = w - out_w * f, dh = h - out_h * f;
    if (dw >= -1 && dw <= 1 && dh >= -1 && dh <= 1) return true;  // 1 px: rounding, the menu's and NGX's
  }
  return false;
}

}  // namespace th
