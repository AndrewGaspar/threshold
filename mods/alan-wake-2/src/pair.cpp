#include "pair.h"

#include <cstring>
#include <utility>

namespace overlap {

// No previous camera: the render takes it for a camera cut and resets the histories. The engine's cut flag
// then stays up until the end of the frame, so this reaches both calls.
void Pair::restart(const PairEngine& e) {
  e.view[kPreviousValid] = 0;
  restarts++;
}

void Pair::run(const PairEngine& e, int shown, char stage, const std::function<void(int, bool)>& render) {
  const bool own = stage >= 'b', moved = stage >= 'c';
  const bool reset = *e.history_reset || *e.mode_changed;
  const uint32_t viewport = *e.viewport;
  uint8_t camera[kPreviousSize];  // the shown eye's

  // Histories go on only from the update just before, with the same eye shown.
  const bool live = own_ && own && shown_ == shown && e.frame == frame_ + 1;
  if (!live && (own || own_)) restart(e);
  if (own) {
    memcpy(camera, e.view + kPrevious, sizeof camera);
    if (live) memcpy(e.view + kPrevious, other_camera_, sizeof camera);
    std::swap(*e.kept, other_kept_);
    *e.viewport = viewport + 1;
    hold_store_ = true;
  }
  render(-shown, moved);
  hold_store_ = false;
  e.join_jobs();
  if (own) {
    e.roll_camera();
    memcpy(other_camera_, e.view + kPrevious, sizeof camera);
    memcpy(e.view + kPrevious, camera, sizeof camera);
    std::swap(*e.kept, other_kept_);
    *e.viewport = viewport;
  }
  if (reset) {
    *e.history_reset = 1;
    resets_repeated++;
  }
  render(shown, moved);
  own_ = own, shown_ = shown, frame_ = e.frame;
  pairs++;
}

void Pair::single(const PairEngine& e) {
  if (std::exchange(own_, false)) restart(e);
}

bool Pair::skip_store() {
  if (!hold_store_) return false;
  stores_skipped++;
  return true;
}

}  // namespace overlap
