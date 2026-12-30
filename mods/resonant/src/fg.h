#pragma once
#include <cstdint>
#include <string>
#include <vector>

// The game's DLSS frame generation in 3D (stereo.frame_gen, on in the shipped aberrant.ini): one DLSS-G per eye, through the Streamline the
// game already uses. Each eye is a Streamline viewport (1 left, 2 right, the ones the pair uses for DLSS) that owns half of the
// back buffer. Streamline goes on doing the rest: generating, pacing, multi frame and dynamic mode. feasibility.md section 15.
// Per update: each eye's render tags its own pictures and its half, and the options at the present go to both viewports. An
// update without a pair, shown in both halves, gets no generated pictures.
namespace aberrant {

void fg_register();
bool fg_wanted();  // the switch
bool fg_install();  // between hook_batch_begin and hook_batch_end, once; false: frame generation goes on being refused

// The renderer's thread, before every update's renders: is frame generation on, and may a pair run with it?
// `reason`: why not; empty while the switch is off; kFgWaits: only until the game is ready, at its start.
constexpr char kFgWaits[] = "waiting";
bool fg_takes(const void* self, bool on, bool own_viewports, bool half_width, std::string* reason);

// Around each render of a pair (eye 1 or 2; 0 does nothing): the second eye gets its own set of the pictures the game copies
// for frame generation, so that both are there at the present.
class FgPictures {
 public:
  explicit FgPictures(int eye);
  ~FgPictures();
  FgPictures(const FgPictures&) = delete;
  FgPictures& operator=(const FgPictures&) = delete;

 private:
  bool swapped_ = false;
};

void fg_trace(std::vector<std::string>& kv);
std::string fg_json();

}  // namespace aberrant
