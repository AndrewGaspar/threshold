#pragma once
#include <string>

#include "stereo_common/options.h"

struct IDXGISwapChain;

// The close-up limit (stereo_common/comfort.h, stereo.max_crossed): when something comes too far out of the screen,
// the whole picture gets less depth until it fits. Quick in cutscenes, slow in play. Inputs: STEP3.md, "The close-up
// limit". All but closeup_status() on the renderer's thread, which is the one that presents.
namespace overlap {

void closeup_prepare();  // hook the cutscene signal, once; without it everything counts as play
// Before the eyes, in every update with a pair. `view`: the game's. Returns the separation (mm) to render with;
// *step: it changed at once, so the histories should start over as at a camera cut.
double closeup_separation(const th::stereo_common::Options& o, const void* view, bool cut, bool* step);
void closeup_present(IDXGISwapChain* sc);  // before the real Present
std::string closeup_status();

}  // namespace overlap
