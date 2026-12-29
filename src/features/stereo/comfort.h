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
// Two behaviours, chosen per frame by Frame::cinematic:
//  - Play: near things come and go (thrown objects, walls, effects), and following them would make the
//    depth of the whole picture pulse. Only what stays is acted on: the limit must be exceeded without a
//    break for play_dwell, the separation then moves slowly, and it comes back only after play_release with
//    room to spare, so a near depth that sways settles at one value. No guess and no step; a cut the
//    engine reports starts again from the user's separation (its own history reset covers that).
//  - Cinematics and conversations: quick. Depth readbacks are a few frames old, so on a cut the new shot's
//    near depth is unknown: the separation starts from the depth last measured for a similar shot
//    (shot/reverse shot), else from what a surface at cut_near allows, and eases to the first measurement.
//    Only the cut itself is a step, so history starts afresh once per cut. Without a measurement
//    within wait_max frames the separation goes back to the user's.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace stereo_comfort {

struct Settings {
  double max_crossed = 0.03;  // largest crossed disparity, share of the image width; <= 0: off
  // Cinematics and conversations.
  double cut_near = 0.8;      // m: the near depth assumed after a cut to an unknown shot
  int wait_max = 6;           // frames that guess may last without a measurement
  double settle = 0.5;        // s after a cut in which the separation moves with tau_settle, both ways
  double tau_settle = 0.12;   // s
  double tau_down = 0.10;     // s: easing towards a smaller separation
  double tau_up = 0.50;       // s: easing back
  double up_margin = 1.08;    // more separation only when there is room for this factor ...
  double up_hold = 0.40;      // ... for this long (s)
  double jump_m = 1.5;        // a camera moving this far in one frame is a cut ...
  double jump_speed = 25;     // ... plus this (m/s) for the time the frame took: a hitch is not a cut
  double jump_zoom = 1.25;    // so is a projection scale changing by this factor ...
  double jump_zoom_rate = 2;  // ... plus this per second of the frame
  // Play. Times are rounded to Limiter::kBucket.
  double play_slack = 2.5;     // the limit in play, times max_crossed: the character's back while aiming (0.9 m,
                               // 5.4 % at 32.5 mm and 4 m) must not count, or every aim changes the depth
  double play_dwell = 0.5;     // s the limit must be exceeded without a break
  double play_release = 5.0;   // s of room before the separation comes back
  double play_down = 0.97;     // exceeded: less room than this share of the separation in use
  double play_margin = 1.15;   // room: more than this factor of it
  double play_tau_down = 0.5;  // s
  double play_tau_up = 1.5;    // s
  int stale = 45;              // frames without a measurement before the limit lets go
};

struct Frame {
  uint64_t id = 0;         // increasing
  double dt = 0;           // s since the last update
  double separation = 0;   // m, each eye from the centre: the user's setting
  double screen = 0;       // m, distance of the screen plane; 0 = parallel eyes
  double m00 = 0;          // projection x scale
  double pos[3] = {0, 0, 0};  // the centre camera
  double fwd[3] = {0, 0, 1};  // its viewing direction (unit)
  bool cut = false;        // the engine says so (in cinematics jumps are also detected here)
  bool cinematic = false;  // a cinematic or a conversation, not play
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
    age_ = 0;
  }

  double update(const Frame& f) {
    const bool start = !have_, cut = f.cut || start || (f.cinematic && jumped(f));
    const double before = start ? f.separation : e_;
    const Frame prev = last_;
    snapped_ = false;
    last_ = f;
    if (s.max_crossed <= 0 || !(f.separation > 0) || !(f.m00 > 0)) {
      reset();
      return f.separation;
    }
    if (start) setting_ = goal_ = e_ = f.separation;
    have_ = true;
    const double dt = std::clamp(f.dt, 0.0, 0.1);
    if (cut) {
      if (!start && prev.cinematic && z_ > 0) remember(prev);
      first_ = f;
      shot_ = f.id;
      z_ = 0;
      age_ = 0;
      since_ = 0;
      cuts_++;
      clear_play();
    } else {
      since_ += dt;
    }
    if (++age_ > s.stale) z_ = 0;  // no depth to judge from: let go rather than hold a guess
    if (f.cinematic != prev.cinematic) {
      clear_play();
      room_ = 0;
      if (!f.cinematic && !cut) goal_ = std::min(f.separation, allowed(f, z_));  // back in play: what fits now
    }
    if (f.separation != setting_) {  // the user moved the setting: follow at once within the limit
      goal_ = goal_ >= setting_ ? f.separation : std::min(goal_, f.separation);
      setting_ = f.separation;
      e_ = goal_;
    }
    if (f.cinematic) cinematic(f, cut, before, dt);
    else play(f, cut, dt);
    if (std::fabs(goal_ - e_) < 0.002 * f.separation) e_ = goal_;  // settle: no endless creep
    return e_;
  }

  // The last update moved the separation in one step (a cinematic's cut): the renderer should start its
  // temporal history afresh, as for a camera cut, or its motion vectors carry the step as motion (a frame
  // of motion blur, opposite in each eye).
  bool snapped() const { return snapped_; }

  // Status.
  double near_m() const { return z_; }
  double effective() const { return e_; }
  bool limiting() const { return last_.separation > 0 && e_ < last_.separation; }
  uint64_t cuts() const { return cuts_; }
  // A cinematic's cut whose depth is not in yet: worth a reading every frame.
  bool waiting() const { return last_.cinematic && !(z_ > 0); }
  bool cinematic_now() const { return last_.cinematic; }
  // The near depth's disparity with the user's separation and with the one in use.
  double requested_disparity() const { return disparity(last_.separation, last_.m00, z_, last_.screen); }
  double effective_disparity() const { return disparity(e_, last_.m00, z_, last_.screen); }

 private:
  // The separation at which depth z reaches the limit (unbounded behind the screen, or unknown).
  double allowed(const Frame& f, double z) const {
    double per_m = disparity(1, f.m00, z, f.screen);
    return per_m > 1e-9 ? s.max_crossed * (f.cinematic ? 1 : s.play_slack) / per_m : 1e9;
  }
  void ease(double tau, double dt) { e_ += (goal_ - e_) * (tau > 0 ? 1 - std::exp(-dt / tau) : 1); }

  void cinematic(const Frame& f, bool cut, double before, double dt) {
    if (cut) {
      double z = recall(f);
      e_ = goal_ = std::min(f.separation, allowed(f, z > 0 ? z : s.cut_near));
      snapped_ = stepped(before);
      return;
    }
    if (!(z_ > 0) && age_ <= s.wait_max) return;  // the cut's guess, until the depth of this shot is in
    double room = allowed(f, z_), want = std::min(f.separation, room);
    if (since_ < s.settle) {
      goal_ = want;
      room_ = 0;
      return ease(s.tau_settle, dt);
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
    ease(goal_ < e_ ? s.tau_down : s.tau_up, dt);
  }

  // Play works on `sustained`: the most room there was in the last play_dwell seconds, i.e. what a
  // near thing leaves only if it was there all that time. Down when that is under the separation in use,
  // up when it has stayed well above it for play_release.
  void play(const Frame& f, bool cut, double dt) {
    if (cut) {
      e_ = goal_ = f.separation;
      return;
    }
    double room = allowed(f, z_);
    bucket_max_ = std::max(bucket_max_, room);
    bucket_t_ += dt;
    if (bucket_t_ >= kBucket) {
      int n = std::max(1, int(bucket_t_ / kBucket));
      bucket_t_ = std::fmod(bucket_t_, kBucket);
      for (int i = 0; i < n; i++) push_bucket(bucket_max_);
      bucket_max_ = 0;
      const int dwell = buckets(s.play_dwell), release = buckets(s.play_release);
      if (count_ >= dwell) {
        double sus = 0, low = 1e9;
        for (int i = 0; i < dwell; i++) sus = std::max(sus, room_at(i));
        push_sustained(sus);
        if (sus < goal_ * s.play_down) goal_ = sus;
        if (sus_count_ >= release) {
          for (int i = 0; i < release; i++) low = std::min(low, sus_at(i));
          if (goal_ < f.separation && low > goal_ * s.play_margin) goal_ = std::min(f.separation, low);
        }
      }
    }
    ease(goal_ < e_ ? s.play_tau_down : s.play_tau_up, dt);
  }
  static constexpr double kBucket = 0.05;  // s
  static constexpr int kRing = 128;
  static int buckets(double t) { return std::clamp(int(std::lround(t / kBucket)), 1, kRing); }
  void push_bucket(double v) { ring_[count_++ % kRing] = v; }
  void push_sustained(double v) { sus_[sus_count_++ % kRing] = v; }
  double room_at(int back) const { return ring_[(count_ - 1 - back) % kRing]; }
  double sus_at(int back) const { return sus_[(sus_count_ - 1 - back) % kRing]; }
  void clear_play() { count_ = sus_count_ = 0, bucket_t_ = bucket_max_ = 0; }

  // The last few cinematic shots: where the camera was at both ends, and the near depth last measured.
  struct Shot {
    Frame a, b;
    double z = 0;
  };
  static bool similar(const Frame& a, const Frame& b) {
    double d = 0, c = 0;
    for (int i = 0; i < 3; i++) d += (a.pos[i] - b.pos[i]) * (a.pos[i] - b.pos[i]), c += a.fwd[i] * b.fwd[i];
    double q = a.m00 / b.m00;
    return d < 0.5 * 0.5 && c > 0.966 && q > 1 / 1.1 && q < 1.1;  // 0.5 m, 15 degrees, 10 %
  }
  void remember(const Frame& end) { shots_[shot_n_++ % kShots] = {first_, end, z_}; }
  double recall(const Frame& f) const {
    for (unsigned i = 1; i <= kShots && i <= shot_n_; i++) {
      const Shot& x = shots_[(shot_n_ - i) % kShots];
      if (similar(x.b, f) || similar(x.a, f)) return x.z;
    }
    return 0;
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
    z_ = room_ = 0;
    have_ = false;
    clear_play();
  }

  Frame last_, first_;  // the last frame; the shot's first
  bool have_ = false, snapped_ = false;
  uint64_t shot_ = 0, cuts_ = 0;
  int age_ = 0;
  double z_ = 0, e_ = 0, goal_ = 0, room_ = 0, setting_ = 0, since_ = 0;
  double ring_[kRing] = {}, sus_[kRing] = {}, bucket_t_ = 0, bucket_max_ = 0;
  int count_ = 0, sus_count_ = 0;
  static constexpr unsigned kShots = 8;
  Shot shots_[kShots];
  unsigned shot_n_ = 0;
};

}  // namespace stereo_comfort
