#pragma once
// How the two eyes share the back buffer (stereo.output, Threshold's names and meanings):
//   hsbs  half side-by-side: the buffer stays W wide, each eye is squeezed into W/2 (default)
//   sbs   full side-by-side: the buffer is 2W wide (present_set_width_scale(2) before the swapchain
//         exists; needs a Proton that takes a swapchain wider than its window), each eye W
// The left eye is in the left half. An image without a pair (menu, video) goes into both halves.
// Plain arithmetic, no Windows (test/view_test.cpp).
namespace th::stereo_common {

enum class Output { hsbs, sbs };

struct Rect {
  int x = 0, y = 0, w = 0, h = 0;
};

constexpr unsigned output_width_scale(Output o) { return o == Output::sbs ? 2 : 1; }

// Half `half` (0 left, 1 right) for a game that renders W x H.
constexpr Rect output_half(Output o, int half, int W, int H) {
  if (o == Output::sbs) return {half ? W : 0, 0, W, H};
  int l = W / 2;
  return half ? Rect{l, 0, W - l, H} : Rect{0, 0, l, H};
}

const char* output_name(Output o);

}  // namespace th::stereo_common
