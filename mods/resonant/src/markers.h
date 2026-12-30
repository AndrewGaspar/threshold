#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "stereo_common/options.h"

// HUD elements that stand for a place in the world (stereo.ui_markers) and the reticle (stereo.ui_reticle) sit at the depth
// of what they mark; the rest of the HUD stays on the screen. No list of icons: whatever the game places by projecting a world
// position. feasibility.md section 17.
//   where    the game's one function for that (0x181eed0) is hooked: position, place on the screen, distance
//   which    the page is painted by commands of the UI library: an element's transform in the constants, and its vertices, say
//            where it is. One that lies on or around such a place belongs to it (markers_logic.h)
//   how      the paint is run twice, the second time into a picture of the right eye's, each with its transforms moved
// Aiming doesn't change. Off, or without a pair: the game's own paint.
namespace aberrant {

struct Texture;

void markers_register();  // config
bool markers_wanted();
bool markers_install();  // between hook_batch_begin and hook_batch_end, once; false: the HUD stays flat

// The renderer's thread. `o`: with the separation this pair is drawn with; `view`: the game's camera. `eyes`: they have one each.
void markers_pair_begin(const th::stereo_common::Options& o, const uint8_t* view, bool cut, bool eyes);
void markers_pair_end();
bool markers_reading();       // the scene's depth is wanted for every pair
bool markers_two_pictures();  // in this pair each eye has its own picture of the HUD
Texture* markers_picture(Texture* own);  // of a view, for the eye that renders

void markers_trace(std::vector<std::string>& kv);
std::string markers_json();

}  // namespace aberrant
