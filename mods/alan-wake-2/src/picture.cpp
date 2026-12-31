#include "picture.h"

#include <utility>

namespace overlap {

using namespace th::stereo_common;

void Picture::keep(const PictureEngine& e, int eye) {
  Texture* t = *e.picture;
  if (!t || !e.known(t)) return;  // the back buffer itself, or nothing: compose() does without
  eye_[eye > 0] = {t, e.hold(t)};
}

void Picture::lend(const PictureEngine& e, int shown, Texture* t) {
  if (Texture* now = *e.picture) eye_[shown > 0] = {now, e.hold(now)};
  eye_[shown <= 0] = {t, true};
}

Texture* Picture::other(const PictureEngine& e) const {
  for (int i : {0, 1})
    if (eye_[i].t && eye_[i].t == *e.picture && eye_[!i].t != *e.picture) return eye_[!i].t;
  return nullptr;
}

bool Picture::compose(const PictureEngine& e, Output layout) {
  Texture* now = *e.picture;
  if (!now) return false;  // an update that draws nothing
  if (!e.known(now)) return failed++, false;
  const bool pair = other(e) != nullptr;
  // The pool must not give us the picture we are about to read.
  if (!pair && now != eye_[0].t && now != eye_[1].t) only_ = {now, e.hold(now)};
  Texture* both = e.make(now, int(output_width_scale(layout)));
  if (!both) return failed++, false;
  for (int half : {0, 1}) e.draw(both, half, pair ? eye_[half].t : now);
  made_ = both;
  *e.picture = both;
  owned_ = std::exchange(*e.owned, 0);  // the end of the frame would give `both` back instead of `now`
  if (owned_) only_ = {now, true};
  (pair ? pairs : monos)++;
  return true;
}

void Picture::done(const PictureEngine& e) {
  for (Kept* k : {&eye_[0], &eye_[1], &only_}) {
    if (k->t && k->held) e.release(k->t);
    *k = {};
  }
  if (made_) e.release(std::exchange(made_, nullptr));
  owned_ = false;
}

}  // namespace overlap
