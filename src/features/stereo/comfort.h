#pragma once
// A limit on crossed disparity (things in front of the screen) for a stereo renderer: near depths
// in, the eye separation to render with out. Self-contained: no engine addresses, no globals, no
// other header of this project, so another game can use it as it is.
//
// The screen disparity between the eyes of a surface at depth z, as a share of the image width, is
//   f(z) = e * m00 * (1/z - 1/Zc)
// e the offset of each eye from the centre camera (m), m00 the projection's x scale (1/tan(fovx/2)),
// Zc the screen plane's distance (1/Zc = 0: parallel eyes). A telephoto close-up multiplies a small
// 1/z by a large m00: the same separation that gives 1-2 % in play gives over 30 % there. Moving the
// screen plane alone would only trade the crossed disparity for an uncrossed background, so the
// separation itself is lowered, for the whole image, until f(near) is within the limit.
//
// Use, on the thread that renders:
//   limiter.measured(id, near_depth(samples, n, fraction));  // when a depth readback arrives; id =
//                                                            // the update() id of the frame it shows
//   e = limiter.update({...});                                // once per frame, before the eyes
//
// Depth readbacks are a few frames old, so on a camera cut the new shot's near depth is unknown. Until
// its first measurement the separation is what a surface at Settings::cut_near would allow (a frame or
// two of flatter image); the first measurement is then applied at once. Within a shot the separation
// eases: down quickly, up only after the room for it has lasted a while and is worth having, so a
// near depth that wavers does not make the depth of the scene pulse.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace stereo_comfort {

struct Settings {
  double max_crossed = 0.03;  // largest crossed disparity, share of the image width; <= 0: off
  double cut_near = 0.5;      // m: the near depth assumed after a cut, until the first measurement
  double tau_down = 0.10;     // s: easing towards a smaller separation
  double tau_up = 0.50;       // s: easing back
  double up_margin = 1.08;    // more separation only when there is room for this factor ...
  double up_hold = 0.40;      // ... for this long (s)
  double jump_m = 1.5;        // a camera moving this far in one frame is a cut ...
  double jump_speed = 25;     // ... plus this (m/s) for the time the frame took: a hitch is not a cut
  double jump_zoom = 1.25;    // so is a projection scale changing by this factor ...
  double jump_zoom_rate = 2;  // ... plus this per second of the frame
  int stale = 45;             // frames without a measurement before the limit lets go
};

struct Frame {
  uint64_t id = 0;         // increasing
  double dt = 0;           // s since the last update
  double separation = 0;   // m, each eye from the centre: the user's setting
  double screen = 0;       // m, distance of the screen plane; 0 = parallel eyes
  double m00 = 0;          // projection x scale
  double pos[3] = {0, 0, 0};  // the centre camera
  bool cut = false;        // the engine says so (jumps are also detected here)
};

// Crossed disparity (share of the image width, both eyes together; negative: behind the screen).
inline double disparity(double separation, double m00, double z, double screen) {
  return z > 0 ? separation * m00 * (1 / z - (screen > 0 ? 1 / screen : 0)) : 0;
}

// The depth that `fraction` of the samples (evenly spread over the image) are nearer than: what is
// near over a visible part of the image, not one stray pixel. Not finite or <= 0 counts as far.
// 0 when there are no samples. Reorders `z`.
inline double near_depth(std::vector<float>& z, double fraction) {
  if (z.empty()) return 0;
  for (auto& v : z)
    if (!(v > 0) || !std::isfinite(v)) v = 1e6f;
  size_t k = std::min(z.size() - 1, size_t(double(z.size()) * std::max(0.0, fraction)));
  std::nth_element(z.begin(), z.begin() + std::ptrdiff_t(k), z.end());
  return z[k];
}

class Limiter {
 public:
  Settings s;

  void measured(uint64_t id, double z) {
    if (!(z > 0) || id < shot_) return;  // nothing, or a frame of the shot before the cut
    z_ = z;
    fresh_ = true;
    age_ = 0;
  }

  double update(const Frame& f) {
    bool cut = f.cut || !have_ || jumped(f);
    double before = have_ ? e_ : 0;
    snapped_ = false;
    have_ = true;
    last_ = f;
    if (s.max_crossed <= 0 || !(f.separation > 0) || !(f.m00 > 0)) {
      reset();
      return f.separation;
    }
    if (cut) {
      shot_ = f.id;
      waiting_ = true;
      fresh_ = false;
      age_ = 0;
      cuts_++;
    }
    if (++age_ > s.stale) {  // no depth to judge from: let go rather than hold a guess
      waiting_ = false;
      z_ = 0;
    }
    double dt = std::clamp(f.dt, 0.0, 0.1);
    if (waiting_) setting_ = f.separation;
    if (waiting_ && !fresh_) {
      e_ = goal_ = std::min(f.separation, allowed(f, s.cut_near));
      room_ = 0;
      snapped_ = stepped(before);
      return e_;
    }
    double room = allowed(f, z_), want = std::min(f.separation, room);
    if (waiting_) {  // the shot's first measurement
      waiting_ = false;
      e_ = goal_ = want;
      room_ = 0;
      snapped_ = stepped(before);
      return e_;
    }
    if (f.separation != setting_) {  // the user moved the setting: follow at once within the limit
      setting_ = f.separation;
      e_ = goal_ = want;
      return e_;
    }
    if (want < goal_) {
      goal_ = want;
      room_ = 0;
    } else if (goal_ < f.separation && room > goal_ * s.up_margin) {
      room_ += dt;
      if (room_ >= s.up_hold) goal_ = want;  // and on with it while the room lasts
    } else {
      room_ = 0;
    }
    double tau = goal_ < e_ ? s.tau_down : s.tau_up;
    e_ += (goal_ - e_) * (tau > 0 ? 1 - std::exp(-dt / tau) : 1);
    if (std::fabs(goal_ - e_) < 0.002 * f.separation) e_ = goal_;  // settle: no endless creep
    return e_;
  }

  // The last update moved the separation in one step (a cut, or a new shot's first measurement): the
  // renderer should start its temporal history afresh, as for a camera cut, or its motion vectors
  // carry the step as motion (a frame of motion blur, opposite in each eye).
  bool snapped() const { return snapped_; }

  // Status.
  double near_m() const { return z_; }
  double effective() const { return e_; }
  bool limiting() const { return last_.separation > 0 && e_ < last_.separation; }
  uint64_t cuts() const { return cuts_; }
  // The near depth's disparity with the user's separation and with the one in use.
  double requested_disparity() const { return disparity(last_.separation, last_.m00, z_, last_.screen); }
  double effective_disparity() const { return disparity(e_, last_.m00, z_, last_.screen); }

 private:
  // The separation at which depth z reaches the limit (unbounded behind the screen).
  double allowed(const Frame& f, double z) const {
    double per_m = disparity(1, f.m00, z, f.screen);
    return per_m > 1e-9 ? s.max_crossed / per_m : 1e9;
  }
  bool stepped(double before) const { return std::fabs(e_ - before) > 0.02 * std::max(e_, before); }
  bool jumped(const Frame& f) const {
    double d = 0;
    for (int i = 0; i < 3; i++) d += (f.pos[i] - last_.pos[i]) * (f.pos[i] - last_.pos[i]);
    double q = last_.m00 > 0 && f.m00 > 0 ? f.m00 / last_.m00 : 1;
    double dt = std::clamp(f.dt, 0.0, 0.5);
    double reach = s.jump_m + s.jump_speed * dt, zoom = s.jump_zoom + s.jump_zoom_rate * dt;
    return d > reach * reach || q > zoom || q < 1 / zoom;
  }
  // Off: the setting as it is; turned on again it starts like a new shot.
  void reset() {
    e_ = goal_ = last_.separation;
    z_ = 0;
    have_ = waiting_ = fresh_ = false;
    room_ = 0;
  }

  Frame last_;
  bool have_ = false, waiting_ = false, fresh_ = false, snapped_ = false;
  uint64_t shot_ = 0, cuts_ = 0;
  int age_ = 0;
  double z_ = 0, e_ = 0, goal_ = 0, room_ = 0, setting_ = 0;
};

}  // namespace stereo_comfort
