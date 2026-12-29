// Host test of src/features/render_size.h (which render sizes the clamp and the restore path leave alone):
//   g++ -std=c++20 -Wall -Isrc tools/render-size-test.cpp -o /tmp/rst && /tmp/rst
#include <cmath>
#include <cstdio>
#include <initializer_list>

#include "features/render_size.h"

int fails = 0, checks = 0;
void expect(bool want, int w, int h, int ow, int oh, int pq, const char* what) {
  checks++;
  if (th::render_size_allowed(w, h, ow, oh, pq) == want) return;
  fails++;
  printf("FAIL %dx%d at %dx%d (post %d): want %s: %s\n", w, h, ow, oh, pq, want ? "kept" : "clamped", what);
}

int main() {
  // Outputs the engine uses: mono and hsbs (the whole display), full sbs (one eye: half a double-width display).
  const int outs[][2] = {{1280, 720}, {1366, 768}, {1920, 1080}, {1920, 1200}, {2560, 1440}, {2560, 1600}, {3440, 1440},
                         {3840, 1080}, {3840, 2160}, {5120, 1440}};
  for (auto& o : outs) {
    for (float f : {1.25f, 1.3333334f, 1.5f}) {  // as the menu computes them
      const int w = (int)std::nearbyintf(o[0] * f), h = (int)std::nearbyintf(o[1] * f);
      expect(true, w, h, o[0], o[1], 2, "the menu's supersampling");
      expect(false, w, h, o[0], o[1], 1, "the menu offers none at m_ePostProcessQuality 1");
      expect(false, w, o[1], o[0], o[1], 2, "one axis only");
      expect(false, o[0], h, o[0], o[1], 2, "one axis only");
      expect(false, w + 4, h, o[0], o[1], 2, "near a menu size");
    }
    for (double r : {1.0, 2.0 / 3, 0.58, 0.5, 1.0 / 3})
      for (int pq : {0, 1, 2}) expect(true, int(o[0] * r + .5), int(o[1] * r + .5), o[0], o[1], pq, "a DLSS mode");
    expect(false, int(o[0] * 1.4), int(o[1] * 1.4), o[0], o[1], 2, "between two factors");
    expect(false, o[0] * 2, o[1] * 2, o[0], o[1], 2, "2x");
    expect(false, o[0] * 2, o[1], o[0], o[1], 2, "both eyes' width (full sbs left over)");
    expect(false, o[0] + 2, o[1], o[0], o[1], 2, "just over");
  }
  // Seen in the wild.
  expect(false, 4247, 2389, 1920, 1080, 2, "laptop 2026-11-23, 2.2x");
  expect(false, 15360, 4320, 5120, 1440, 2, "rayblaster 2026-12-28, 3x");
  // Left over from another display.
  expect(false, 5120, 1440, 3840, 2160, 2, "ultrawide -> 16:9: wider, less tall");
  expect(false, 3840, 2160, 5120, 1440, 2, "16:9 -> ultrawide: taller, less wide");
  expect(false, 5120, 1440, 1920, 1080, 2, "ultrawide -> laptop, or one eye of full sbs");
  expect(false, 5120, 1440, 3840, 1080, 1, "ultrawide -> 3840x1080, where the menu has no supersampling");
  // Exactly the menu's 4/3 for 3840x1080: a leftover from the ultrawide looks the same as a choice.
  expect(true, 5120, 1440, 3840, 1080, 2, "ambiguous, kept");
  // The menu's cap.
  expect(false, 9600, 2700, 7680, 2160, 2, "over 8192 wide");
  printf("%d checks, %d failed\n", checks, fails);
  return fails != 0;
}
