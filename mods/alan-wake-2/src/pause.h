#pragma once
// The pause menu's background. The game stops rendering the world while the menu is open: the HUD call copies the finished picture
// into a texture once and draws that under the menu from then on (STEP3.md). The picture it copies is the left eye's. Here the
// right eye's of the same pair is kept beside it, and goes under the menu for the right eye. The game's textures are only read.
#include <string>

#include "picture.h"

namespace overlap {

bool pause_prepare();  // needs the hook on the picture behind the page (panels.h)
void pause_config(const std::string& id, const std::string& v);

// Before the HUD call. `other`: the right eye's picture of this update, null without a pair. `on`: 3D is on. Returns the picture the
// HUD goes on as well: `other`, or one of ours while the background is up without a pair.
Texture* pause_hud_begin(void* ri, Texture* other, bool on);
// The game has kept or drawn its background and is about to show it to the page: the right eye's turn.
void pause_background();
// After the HUD call: our picture, the caller's from now on, or null.
Texture* pause_hud_end();

std::string pause_status();

}  // namespace overlap
