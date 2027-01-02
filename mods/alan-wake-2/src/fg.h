#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "picture.h"

// The game's DLSS frame generation in 3D (stereo.frame_gen): one DLSS-G per eye, through the Streamline 2.7 the game already
// uses. Each eye is a Streamline viewport (1 left, 2 right, the ones the pair uses for DLSS) that owns half of the back
// buffer. Per update: each eye's render tags its own pictures and its half; before the end of the frame both HUD-less pictures
// go side by side into the one the end makes; the options at the present go to both viewports. An update without a pair,
// shown in both halves, gets no generated pictures. STEP3.md, "Frame generation for both eyes". Half side by side only.
namespace overlap {

bool fg_prepare();  // hooks, once; false: frame generation goes on ruling 3D out
void fg_config(const std::string& id, const std::string& value);  // the stereo.* settings

// Why a pair can't run with the frame generation that is on now; empty: it can.
std::string fg_refusal(const void* ri, char stage);

// Around each world render of a pair whose halves will be presented. The eye that isn't shown gets its own set of the copies
// the game makes for frame generation, so that both sets are there at the present.
class FgEye {
 public:
  FgEye(int eye, int shown);  // -1 left, +1 right
  ~FgEye();
  FgEye(const FgEye&) = delete;
  FgEye& operator=(const FgEye&) = delete;

 private:
  bool swapped_ = false;
};

// Around the end of the frame. packed: both halves of this picture are ours (two eyes, or one picture twice).
void fg_end_begin(const PictureEngine& e, bool packed);
void fg_end_done(const PictureEngine& e);

std::string fg_status();       // JSON; empty: never wanted
bool fg_lab_frames(int count);  // lab: generated pictures per rendered one (0-3) until the game applies its settings again

}  // namespace overlap
