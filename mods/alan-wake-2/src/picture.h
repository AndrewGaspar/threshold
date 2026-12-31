#pragma once
// Stage e: both eyes in one picture. The engine draws one picture per world render into a pooled texture
// and forgets it at the next; the HUD draws on the last and the end of the frame copies it to the back
// buffer. Here both are kept, drawn side by side into a third, and that one is handed to the end of the
// frame. No game address in here (test/picture_test.cpp).
#include <atomic>
#include <functional>

#include "stereo_common/output.h"

namespace overlap {

using Texture = void;  // a pooled texture of the engine

struct PictureEngine {
  Texture** picture = nullptr;  // the renderer's finished picture
  unsigned char* owned = nullptr;  // set: whoever ends the frame gives the picture back
  std::function<bool(Texture*)> known;     // is it one of the pool's?
  std::function<bool(Texture*)> hold;      // keep the pool from handing it out; false = it was in use already
  std::function<void(Texture*)> release;
  std::function<Texture*(Texture* like, int width_scale)> make;
  std::function<void(Texture* into, int half, Texture* from)> draw;  // binds `into`, fills one half of it
};

class Picture {
 public:
  // After each world render: keep this eye's (-1 left, +1 right) picture.
  void keep(const PictureEngine& e, int eye);
  // An update without a pair, but with a picture of ours for the eye that isn't `shown`: from here on it is a pair. `t` is given back
  // by done().
  void lend(const PictureEngine& e, int shown, Texture* t);
  // The eye that isn't the renderer's current picture, if both are kept: the HUD is drawn on it as well.
  Texture* other(const PictureEngine& e) const;
  // Before the end of the frame: put both, or the only one twice, side by side. False = left as it was.
  bool compose(const PictureEngine& e, th::stereo_common::Output layout);
  // After the end of the frame, always.
  void done(const PictureEngine& e);

  std::atomic<unsigned long long> pairs{0}, monos{0}, failed{0};

 private:
  struct Kept {
    Texture* t = nullptr;
    bool held = false;  // by us
  } eye_[2];
  Kept only_;
  Texture* made_ = nullptr;
  bool owned_ = false;
};

}  // namespace overlap
