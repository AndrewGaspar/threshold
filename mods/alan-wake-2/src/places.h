#pragma once
#include <cstdint>
#include <vector>

#include "markers_logic.h"

// What the game itself knows of the picture: which kind of view it shows, where its cursor is, and which places in the world it projects
// onto the screen for its HUD. Hooks on game threads that only listen (STEP3.md, "Held views", "Markers"). Each may be missing; what
// it would tell then reads as "no".
namespace overlap {

void places_prepare();  // once

// The renderer's thread.
uint32_t places_board_ticks();                     // counts updates of the map's or the case board's camera
enum class Whose { unknown, player, other };
Whose places_camera(const double pos[3]);           // the rendered camera, by where it is
struct Cursor {
  bool on = false;
  float x = 0.5f, y = 0.5f;  // 0..1 from the top left
  float hit[3]{};            // the thing under it
  bool has_hit = false;
};
Cursor places_cursor();
// The text that pops up over a piece of evidence: the evidence's place, and the page's origin of the text.
struct Popup {
  bool on = false;
  markers::Anchor place{};
  float x = 0, y = 0;
};
Popup places_popup();

// From now on for a second, what is projected is kept for four pairs. Starts pair `pair`.
void places_record(uint64_t pair);
std::vector<markers::Anchor> places_anchors();

}  // namespace overlap
