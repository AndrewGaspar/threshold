#pragma once
#include <cstdint>

// The game's frame generation, DLSS's or FSR's. It takes its depth, motion and HUD-less picture from one full-width
// frame. Half side by side: no 3D while it is on. Full side by side has no such frame in the whole run, so there it is
// kept off, whatever the settings say: at launch and when it is switched on later.
namespace overlap {

bool framegen_on(const void* ri);  // in this update
bool framegen_keep_off();          // from now on; before the game applies its settings the first time
uint32_t framegen_refused();       // how often the settings asked for it

}  // namespace overlap
