#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Half width per eye (stereo.half_width, off by default). In half side-by-side each eye's picture is
// drawn at the full width and squeezed into half of the screen. With this it is made at half the width in the first place: the
// engine's output and render sizes are halved, the back buffer isn't, and `end` draws each picture 1:1 into its half. The 3D
// view needs nothing else, the engine takes its shape from the game's camera. Three things have a size or shape of their own:
// the HUD, laid out by the game for the full width: it is painted at that and squeezed before it is laid over the picture;
// the cinematic bars and the lens effects: they are given the full width;
// the effect graphs, sized by the game's side: they are given half of it.
// raytracing.md section 6, "Half width".
namespace aberrant {

bool half_wanted();   // the switch
bool half_install();  // between hook_batch_begin and hook_batch_end, once; false: full width stays
bool half_ready();    // the hooks are in place
bool half_ui_install();       // only the HUD's: its composite and its backdrop, for the markers (markers.h) too; may be called again
void* half_right_backdrop();  // d3d texture: what the right eye saw in the last pair, as wide as the page; null: none

// The renderer's thread. After the game's present, between two updates: from here on half (`want`) or full width.
void half_settle(void* self, bool want);
bool half_on();  // the sizes are halved now
void half_render();  // before an update's renders
// The HUD's paint: the width to paint at, for a picture of width `w`; and that it was painted.
int half_paint_width(void* ui, int w);
// A copy of the renderer's settings, with the sizes the game asked for.
void half_undo(uint8_t* settings);

void half_trace(std::vector<std::string>& kv);
std::string half_json();

}  // namespace aberrant
