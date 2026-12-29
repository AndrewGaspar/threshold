#pragma once
// picture.h's steps with the engine's own functions, and the two hooks stage e needs.
#include <string>

#include "picture.h"

namespace overlap {

// Recognise the functions and install the hooks, once. False = stage e isn't possible.
bool picture_prepare();
// The same, and the hook that only a back buffer twice as wide needs. At the start, before any picture.
bool picture_prepare_wide();
// The pool of the renderer `ri` (nothing is called yet).
PictureEngine picture_engine(void* ri, th::stereo_common::Output layout);
// Why the renderer can't compose now; empty = it can.
std::string picture_refusal(void* ri);

// Around the HUD call: the UI is drawn on this picture as well as on its own. Null = off.
void picture_ui_also(Texture* t);
// Around the end of the frame: its one copy covers a back buffer twice as wide as the game knows.
void picture_wide_end(bool on);

void pool_release(Texture* t);

}  // namespace overlap
