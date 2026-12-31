#include "pair.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace overlap {

// No previous camera: the render takes it for a camera cut and resets the histories. The engine's cut flag
// then stays up until the end of the frame, so this reaches both calls.
void Pair::restart(const PairEngine& e) {
  e.view[kPreviousValid] = 0;
  restarts++;
}

void Pair::swap_lighting(const PairEngine& e) {
  for (int i = 0; i < kHistories; i++)
    if (e.lighting[i]) std::swap(*e.lighting[i], other_lighting_[i]);
  if (e.blur_camera) std::swap_ranges(e.blur_camera, e.blur_camera + kBlurCamera, other_blur_camera_);
}

void Pair::drop_lighting(const PairEngine& e) {
  for (auto& t : other_lighting_)
    if (void* old = std::exchange(t, nullptr)) e.release(old);
}

// The engine empties the list in force when a size changes, and finds textures by name alone: ours would keep the old size.
void Pair::drop_kept(const PairEngine& e) {
  if (!other_kept_.count) return;
  std::swap(*e.kept, other_kept_);
  e.clear_kept();
  std::swap(*e.kept, other_kept_);
  lists_dropped++;
}

void Pair::run(const PairEngine& e, int shown, char stage, bool fresh, const std::function<void(int, bool)>& render) {
  const bool own = stage >= 'b', moved = stage >= 'c', lighting = stage >= 'd';
  const bool reset = *e.history_reset || *e.mode_changed;
  const uint32_t viewport = *e.viewport;
  uint8_t camera[kPreviousSize];  // the shown eye's

  // Histories go on only from the update just before, with the same eye shown and the same things split.
  const bool live = !fresh && own_ && own && shown_ == shown && stage_ == stage && e.frame == frame_ + 1;
  if (!live && (own || own_)) restart(e);
  if (!live || reset) drop_lighting(e);
  if (!own || !e.kept->count) drop_kept(e);
  // The engine let its own one go, or it isn't split any more: ours goes too.
  for (int i = 0; i < kHistories; i++)
    if (other_lighting_[i] && (!e.lighting[i] || (had_[i] && !*e.lighting[i]))) e.release(std::exchange(other_lighting_[i], nullptr));
  if (own) {
    memcpy(camera, e.view + kPrevious, sizeof camera);
    if (live) memcpy(e.view + kPrevious, other_camera_, sizeof camera);
    std::swap(*e.kept, other_kept_);
    if (lighting) swap_lighting(e);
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
    if (lighting) swap_lighting(e);
    *e.viewport = viewport;
  }
  if (reset) {
    *e.history_reset = 1;
    resets_repeated++;
  }
  render(shown, moved);
  for (int i = 0; i < kHistories; i++) had_[i] = e.lighting[i] && *e.lighting[i];
  own_ = own, shown_ = shown, stage_ = stage, frame_ = e.frame;
  pairs++;
}

void Pair::single(const PairEngine& e) {
  if (std::exchange(own_, false)) restart(e), drop_lighting(e), drop_kept(e);
}

bool Pair::skip_store() {
  if (!hold_store_) return false;
  stores_skipped++;
  return true;
}

}  // namespace overlap
