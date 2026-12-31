#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <utility>
#include <vector>

// Views that look straight at a board (the map, the case board): where the board is, and the screen distance that puts it just behind the
// screen. The board is a plane in the world, so zooming and panning are followed exactly from the camera, without waiting for a depth
// reading. Numbers only, tested in test/flat_test.cpp.
namespace overlap {

struct Pose {
  double pos[3] = {0, 0, 0}, fwd[3] = {0, 0, 1};
};
inline double dot3(const double* a, const double* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// The distance most of the picture is at: the 8 % wide band of depths with the most samples in it, its middle one. 0: none has 30 % of them.
// Things in front of the board and gaps beside it don't move it, as they would a mean. Sorts `z`.
inline double board_depth(std::vector<float>& z) {
  std::erase_if(z, [](float v) { return !(v > 0.05f && v < 200); });
  const size_t n = z.size();
  if (n < 50) return 0;
  std::sort(z.begin(), z.end());
  size_t best = 0, at = 0;
  for (size_t a = 0, b = 0; a < n; a++) {
    while (b < n && z[b] <= z[a] * 1.08f) b++;
    if (b - a > best) best = b - a, at = a;
  }
  return double(best) >= 0.3 * double(n) ? z[at + best / 2] : 0;
}

class Board {
 public:
  // Every update of such a view. `fresh`: it has just been entered, or the camera was cut to another board.
  void update(uint64_t id, const Pose& p, bool fresh, double dt) {
    if (fresh) known_ = recall(p), sure_ = false, shift_ = 0, since_ = id;
    ring_[id % kRing] = {id, p};
    if (known_) shift_ *= std::exp(-std::clamp(dt, 0.0, 0.1) / kEaseS);
  }
  // A depth reading: `z` metres to the board in update `id`. True: the first of this board, and the screen distance jumps.
  bool measured(uint64_t id, double z) {
    const Seen& s = ring_[id % kRing];
    if (!(z > 0) || s.id != id || id < since_) return false;
    if (known_ && dot3(plane_.n, s.p.fwd) < 0.98) known_ = false;  // it looks elsewhere now: 11 degrees
    if (!known_) {
      for (int k = 0; k < 3; k++) plane_.n[k] = s.p.fwd[k];
      plane_.d = dot3(plane_.n, s.p.pos) + z, shift_ = 0, known_ = sure_ = true;
      return remember(s.p), true;
    }
    // The same plane, a little elsewhere: go there gently. (The place on it that the middle of the picture shows.)
    const double d = dot3(plane_.n, s.p.pos) + z * dot3(plane_.n, s.p.fwd);
    const double off = std::abs(d - plane_.d);
    const bool jump = !std::exchange(sure_, true) && off > 0.03 * z;  // remembered, but it is another one
    if (off > 0.005 * z) shift_ += plane_.d - d, plane_.d = d, remember(s.p);
    if (jump) shift_ = 0;
    return jump;
  }
  // Metres from the camera to the board; 0: unknown.
  double distance(const Pose& p) const {
    const double c = known_ ? dot3(plane_.n, p.fwd) : 0;
    const double z = c > 0.5 ? (plane_.d + shift_ - dot3(plane_.n, p.pos)) / c : 0;
    return z > 0.05 ? z : 0;
  }
  // The same in an earlier update, one of the last few.
  double distance_at(uint64_t id) const {
    const Seen& s = ring_[id % kRing];
    return id && s.id == id ? distance(s.p) : 0;
  }

 private:
  static constexpr double kEaseS = 0.15;
  static constexpr size_t kRing = 16;
  struct Plane {
    double n[3] = {0, 0, 1}, d = 0;
  };
  struct Seen {
    uint64_t id = 0;
    Pose p;
  };
  struct Known {
    Plane plane;
    Pose from;
    bool set = false;
  };
  // Boards seen before: the one this camera looks at from about the same side.
  bool recall(const Pose& p) {
    double nearest = 3 * 3;
    for (const Known& k : boards_) {
      if (!k.set || dot3(k.plane.n, p.fwd) < 0.98) continue;
      double d = 0;
      for (int i = 0; i < 3; i++) d += (k.from.pos[i] - p.pos[i]) * (k.from.pos[i] - p.pos[i]);
      const double z = (k.plane.d - dot3(k.plane.n, p.pos)) / dot3(k.plane.n, p.fwd);
      if (d < nearest && z > 0.05) nearest = d, plane_ = k.plane;
    }
    return nearest < 3 * 3;
  }
  void remember(const Pose& p) {
    Known* to = nullptr;
    for (Known& k : boards_) {
      double d = 0;
      for (int i = 0; i < 3; i++) d += (k.from.pos[i] - p.pos[i]) * (k.from.pos[i] - p.pos[i]);
      if (k.set && d < 3 * 3 && dot3(k.plane.n, plane_.n) > 0.98) to = &k;
    }
    if (!to) to = &boards_[next_++ % std::size(boards_)];
    *to = {plane_, p, true};
  }
  Plane plane_;
  bool known_ = false, sure_ = false;  // sure: measured since it was entered
  double shift_ = 0;  // still to go
  uint64_t since_ = 0;
  Seen ring_[kRing];
  Known boards_[4];
  unsigned next_ = 0;
};

// The screen distance with which a plane at `z` lies `lift` (share of the picture's width, both eyes together) behind the screen.
inline double screen_for(double z, double lift, double separation, double m00) {
  const double per_m = separation * m00;
  return 1 / (1 / z + (per_m > 1e-6 ? lift / per_m : 0));
}

}  // namespace overlap
