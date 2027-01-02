#pragma once
#include <cstdint>
#include <string>

struct IDXGISwapChain;

// For development ([debug] in aberrant.ini, which the shipped one doesn't have: lab/debug.ini; all of it does nothing by default, and the
// probe's hooks are only put in once probe = 1): what differs between the two eyes' renders, and when a half is black.
namespace aberrant {

// What the pair does for the second eye, each part on its own. The defaults are what a player gets.
struct Parts {
  bool ui_paint = false, world_videos = false, hud_videos = false, stores = false, fx_batch = false;  // true: in both renders
  bool shapes = true, own_kept = true, own_ssao = true, own_view = true, own_viewport = true;      // false: shared by both eyes
  int hud = 3;  // whose render draws the HUD: bit 0 the first, bit 1 the second
};
void probe_register();
Parts probe_parts();   // once per update
void probe_install();  // with the pair's hooks; what is missing is logged and left out

// The renderer's thread, around the two renders of a pair. `notable`: a cut, or a cinematic began or ended.
void probe_begin(uint64_t pair, bool notable);
void probe_eye(const void* self, int eye);  // right before render 1, 2; 0 after the second
void probe_present(IDXGISwapChain* sc);     // before the real Present: reads a few rows back
std::string probe_json();

}  // namespace aberrant
