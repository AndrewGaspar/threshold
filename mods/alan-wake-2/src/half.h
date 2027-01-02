#pragma once
// Half width per eye (stereo.half_width, off by default, half side by side only). There each eye's picture is drawn at the full
// width and squeezed into half of the screen. With this it is made at half the width in the first place: the engine's output and
// render widths are halved, the back buffer's isn't, and each picture goes 1:1 into its half. At the end of the frame that is what
// full side by side is: a back buffer twice as wide as the picture the game knows.
// What has a width of its own, and gets it: the HUD, laid out and painted by the game for the whole screen, is squeezed before
// it is laid over the picture; the cinematic bars and the lens compute the picture's shape; the effect graphs are sized by the
// game's side; frame generation's picture without HUD is the screen's. raytracing.md, "Half width per eye".
#include <string>

namespace overlap {

void half_config(const std::string& id, const std::string& value);
// Once, when it is first wanted: all hooks or none.
bool half_prepare();

// The renderer's thread, before an update draws: half the width (`want`) or the game's, from here on. `half_differs` says
// whether the switch changes anything: before it, what belongs to the old size goes.
bool half_differs(bool want);
void half_switch(void* ri, bool want);

// The width of the whole screen while pictures are half as wide; 0: they are as wide as the screen.
int half_screen();
// The picture behind the page (a d3d texture; eye: 0 the left one's, 1 the right one's) as wide as the page, until half_done().
void* half_backdrop(void* picture, int eye);
// After the end of the frame: what the HUD's squeezing borrowed goes back.
void half_done();

// While it lives, the HUD's composite finds its textures as wide as the picture it draws on.
class HalfViews {
 public:
  explicit HalfViews(void* ui);
  ~HalfViews();
  HalfViews(const HalfViews&) = delete;

 private:
  struct Swapped {
    void** where;
    void* own;
  } swapped_[8];
  int n_ = 0;
};

std::string half_status();  // empty while it was never wanted

}  // namespace overlap
