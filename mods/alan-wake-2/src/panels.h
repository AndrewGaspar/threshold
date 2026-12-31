#pragma once
// Panels of the HUD that show the picture behind them, blurred (boxes of the tutorials, button hints, tabs). The page is painted once
// for both eyes, with one picture behind it: the left eye's. So in the right eye the blur lay beside what it blurs, by the scene's
// disparity. While such a panel is on the page, every paint of it runs twice: the second time with the right eye's picture behind it,
// into textures of our own ("twins"), one for each texture the page draws into. The right eye's composite takes those. Without such a
// panel nothing runs twice and there are no twins. The page itself, its scripts and its layout, runs once in any case: what is
// repeated are the finished drawing commands. STEP3.md, "Blurred panels".
// The same is done while something on the page stands for a place in the world and lies elsewhere for each eye (markers.h).
#include <string>

namespace overlap {

void panels_config(const std::string& id, const std::string& value);
// Recognise the functions and install the hooks, once. False: not even the hook on the page's backdrop, which half width needs.
bool panels_prepare();

// While it lives, the HUD's composite finds the right eye's pages.
class RightPanels {
 public:
  explicit RightPanels(void* ui);
  ~RightPanels();
  RightPanels(const RightPanels&) = delete;

 private:
  struct Swapped {
    void** where;
    void* own;
  } swapped_[8];
  int n_ = 0;
};

// The d3d texture the page's target `id` stands for (null: none). *view: it is a view's own.
void* panels_target(void* self, int id, bool* view);
std::string panels_status();

}  // namespace overlap
