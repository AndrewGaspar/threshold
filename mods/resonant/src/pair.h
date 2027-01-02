#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "stereo_common/output.h"

// Step 3: both eyes in one game update ([stereo] mode = sbs). renderFrame runs twice, each call's own
// end draws its picture into one half of the back buffer, and the game presents once. An update
// without a pair (menu, video, a refused setting) shows its one picture in both halves.
//
// stereo.stage, for walking up to it in the lab; each stage adds to the one before:
//   0  the hooks in place, one call as the game makes it
//   a  two calls with the game's own camera, histories reset (cut flag), output unchanged.
//      The first call paints the UI, both composite it: the game queues a UI frame per update, and one
//      paint after many updates without waits for itself forever
//   b  the same, each call's picture in its half: the halves should match
//   c  each eye's camera, with the close-up limit (closeup.h)
//   d  each eye's own history: previous camera and jitter, the graph's kept textures, the Streamline
//      viewport, previous object transforms stored once; the cut flag is the game's again
//   e  the effects the update queued (graph effects, particle draws) in both eyes (default)
//   f  the histories kept outside the graph: volumetric lighting, volumetric light blur and TAA. Written
//      from the binary, not yet run in the game
// From stage a on, what one update makes for one render is there for the second one too: begin's
// constants, the frame's memory, the engine's reset flags.
// Ray tracing, path tracing, Ray Reconstruction and frame generation (but see fg.h) are refused with a log line.
namespace aberrant {

struct Frame {
  void* self;
  const uint8_t* options;
  void* capture;
  void* debugger;
};
using RenderCall = uintptr_t (*)(const Frame&);  // one renderFrame, traced
using End_t = uintptr_t (*)(void* self);

void pair_register();  // config: stereo.stage
// Queue the pair's hooks (between hook_batch_begin and hook_batch_end, renderFrame and end being hooked).
// False: a function isn't what we expect, and 3D stays off. pair_hooked: they are in place now.
bool pair_install();
void pair_hooked();
void pair_start();  // before the swapchain exists: full side-by-side needs a wider one

// The renderer's thread, once per update. Renders the update and returns true, or false: the caller
// renders it (one call).
bool pair_render(const Frame& f, RenderCall render, uintptr_t* result);
uintptr_t pair_end(void* self, End_t original);  // in place of end
void pair_presented();                           // after the game's present
// The render in progress: 0 = the update's only one, 1 = the first eye (left), 2 = the second.
int pair_eye();
th::stereo_common::Output pair_output();  // how the back buffer is shared
bool pair_packed();  // the renderer's thread: this update's picture goes into the halves

bool pair_half_width();  // the renderer's thread: the next update may be rendered at half the width (half.h)

void pair_trace(std::vector<std::string>& kv);
std::string pair_json();
uint64_t pair_count();  // updates drawn for both eyes so far

}  // namespace aberrant
