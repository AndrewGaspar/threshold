#pragma once
#include <string>

// For measuring in the lab ([debug] renderer in aberrant.ini, which the shipped one doesn't have): changes the game's own
// picture settings while it runs, the way its options menu does. "pt3,rr1,render1920x1080": the settings of the
// launch with these changed; empty: those of the launch. The names are in live.cpp, the values those of renderer.ini.
// [debug] max_fps: at most that many pictures the game renders a second, 0 for no limit.
namespace aberrant {

void live_register();
bool live_wanted();               // the present hook is needed
void live_presented(void* self);  // the renderer's thread, right after the game's present: between two updates
void live_native_present();       // each present of the real swapchain, generated frames too

}  // namespace aberrant
