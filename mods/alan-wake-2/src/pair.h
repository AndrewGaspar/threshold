#pragma once
// Both eyes in one update: the order of things around two calls of the world render. No game address in
// here, so test/pair_test.cpp can run it on the host. Why each step: STEP3.md, "What one update makes
// for one render".
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace overlap {

// The renderer's list of textures kept across frames. Moved between the eyes, never copied.
struct KeptList {
  void* list = nullptr;
  uint32_t count = 0, capacity = 0;
};
static_assert(sizeof(KeptList) == 16);

// The camera the volumetric blur compares with, next to its history (0x21b5a10).
constexpr size_t kBlurCamera = 0x30;

// rend::View: the previous camera, up to and including its valid flag (written by 0x21befc0).
constexpr size_t kPrevious = 0x3c0, kPreviousValid = 0x4a0, kPreviousSize = kPreviousValid + 1 - kPrevious;

// The histories that are pointers to textures: the shadow filter's, the volumetric light's, and ray tracing's (rays.h).
constexpr int kRayHistories = 17, kHistories = 2 + kRayHistories;

struct PairEngine {
  uint8_t* view = nullptr;          // the renderer's main rend::View
  uint8_t* history_reset = nullptr;  // used up by a render
  const uint8_t* mode_changed = nullptr;  // used up too, and raises the one above
  uint32_t* viewport = nullptr;      // Streamline's viewport id
  KeptList* kept = nullptr;
  void** lighting[kHistories] = {};  // where the engine keeps them; null = not split
  uint8_t* blur_camera = nullptr;    // goes with the second
  uint64_t frame = 0;                // the update's number
  std::function<void()> join_jobs;   // the jobs a render starts and the end of the frame waits for
  std::function<void()> roll_camera;  // previous camera = current one, as the end of the frame does
  std::function<void(void*)> release;  // give a history texture back to the engine
  std::function<void()> clear_kept;    // empty the kept list, giving its textures back
};

// Stages: 0 no second call; a: two calls, one camera, shared histories; b: each eye its own histories,
// and object movement survives for the second; c: each eye its own camera; d: each eye its own shadow and
// volumetric histories; e: both eyes in one picture (picture.h); f: effects, lens flares and their queries for both
// (effects.h).
constexpr char kLastStage = 'f', kDefaultStage = 'f';

class Pair {
 public:
  // Call from the hook on the world render. render(eye, moved): eye -1 left, +1 right; moved = from that
  // eye's position. `shown` is rendered last: the engine puts the HUD on that one and presents it.
  // fresh: start the histories over, as at a camera cut.
  void run(const PairEngine& e, int shown, char stage, bool fresh, const std::function<void(int eye, bool moved)>& render);
  // An update with one world render.
  void single(const PairEngine& e);
  // From the hook on the previous-transform store (0x222a9d0): true = leave it to the second call.
  bool skip_store();

  std::atomic<uint64_t> pairs{0};
  std::atomic<uint32_t> restarts{0}, resets_repeated{0}, stores_skipped{0}, lists_dropped{0};

 private:
  void restart(const PairEngine& e);
  void swap_lighting(const PairEngine& e);
  void drop_lighting(const PairEngine& e);
  void drop_kept(const PairEngine& e);
  std::atomic<bool> hold_store_{false};
  bool own_ = false;  // the engine's histories are the shown eye's, ours the other's
  int shown_ = 0;
  char stage_ = 0;
  uint64_t frame_ = 0;
  KeptList other_kept_;
  uint8_t other_blur_camera_[kBlurCamera] = {};
  void* other_lighting_[kHistories] = {};  // null: the engine makes or does without it
  bool had_[kHistories] = {};              // the shown eye had one after the last pair
  uint8_t other_camera_[kPreviousSize] = {};
};

}  // namespace overlap
