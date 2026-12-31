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
Texture* picture_ui_other();
// The shapes under the UI, on that picture too, before the UI reads it.
void picture_under_now();
// Around the end of the frame: its one copy covers a back buffer `scale` times as wide as the picture the game knows. 0 = off.
void picture_wide_end(float scale);

// A texture of our own from the pool (null: none), until pool_release().
Texture* picture_take(int w, int h, unsigned char format, const char* name);
// Draw the whole of `from`, one of the engine's d3d textures, over the whole of `into`, its colours times `gain`.
void picture_stretch(Texture* into, void* from, float gain = 1);
// The same, `dx` texels to the right.
void picture_shift(Texture* into, void* from, float dx);

void pool_release(Texture* t);

}  // namespace overlap
