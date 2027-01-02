#pragma once
#include <string>

#include "markers_logic.h"
#include "stereo_common/options.h"

// The close-up limit (stereo_common/comfort.h, stereo.max_crossed): when something comes too far out of the screen,
// the whole picture gets less depth until it fits. Quick in cutscenes, slow in play. While something is looked at closely it has a limit of
// its own, and the map and the case board lie at the screen (flat.h). Inputs: STEP3.md, "The close-up limit", "Held views".
// All but closeup_status() and closeup_config() on the renderer's thread, which is the one that presents.
namespace overlap {

void closeup_config(const std::string& id, const std::string& value);
void closeup_prepare();  // hook the signals, once; without them everything counts as play
// Before the eyes, in every update with a pair. `view`: the game's. Puts the separation and the screen distance to render with into `o`;
// *step: one changed at once, so the histories should start over as at a camera cut.
void closeup_apply(th::stereo_common::Options& o, const void* view, bool cut, bool* step);
void closeup_present();  // the update's rendering is on its way to the GPU: before the real Present or right after the game's
// The last depth reading: of the eye that is rendered last, a few pairs ago. Read only a few times a second unless asked for each pair.
const markers::Grid& closeup_grid();
void closeup_every_pair(bool on);
bool closeup_play();  // this update shows the player's own view, not a cutscene, a board or something held
std::string closeup_status();

}  // namespace overlap
