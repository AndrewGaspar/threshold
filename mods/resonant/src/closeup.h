#pragma once
#include <cstdint>
#include <string>

#include "markers_logic.h"
#include "stereo_common/options.h"

struct IDXGISwapChain;

// The close-up limit (stereo_common/comfort.h, [stereo] max_crossed), as in Control: when something comes too far
// out of the screen, the whole picture gets less depth until it fits. Quick in cutscenes, slow in play.
//   near depth  rows of the linear depth the graph keeps for the next frame, copied at Present
//   cutscene    the game's cinematics system: a timeline that controls the camera or takes the controls away.
//               Without it (another build) everything counts as play
namespace aberrant {

void closeup_install();  // the cutscene signal; 3D works without it
// The renderer's thread, once per pair, before the eyes. `view`: the game's m::View. Returns the separation (mm)
// to render with; *step: it changed at once, so the histories should start over as at a camera cut.
double closeup_separation(const th::stereo_common::Options& o, const uint8_t* view, bool cut, bool* step);
int closeup_signal();  // the cinematics system's last word: bits 1 a cinematic, 2 no controls, 4 HUD hidden
const markers::Grid& closeup_grid();  // the newest depth picture, for the markers
void closeup_present(IDXGISwapChain* sc);  // before the real Present
std::string closeup_json();

}  // namespace aberrant
