#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// Which depth a HUD element gets that stands for a place in the world (markers.h). Numbers only, tested in test/markers_test.cpp.
//   anchor   a world position the game projected onto the screen for its HUD
//   target   the same anchor over time
//   depth q  1 / distance in metres: what the eye sees moves with it. 0 is far away
namespace aberrant::markers {

struct Anchor {
  float world[3];
  float x, y;  // 0..1 from the top left
  float z;     // metres in front of the camera
  uint64_t pair;
};

enum class Hidden { front, fade, fade_front };  // of a target behind something: in front of that; faded where it is; both

struct Rules {
  Hidden hidden = Hidden::front;
  double strength = 0.6;  // of the fade: 1 = gone
  double nearest = 2;     // metres: nearer surfaces are the player's own back; the reticle isn't put nearer either
};

constexpr double kWaitS = 0.12, kEaseS = 0.12, kFadeS = 0.08, kForgetS = 0.35, kPartS = 0.1;
constexpr double kNearest = 1;  // metres: no marker is put nearer

// One depth over time: nearer at once, farther after a wait and then slowly, so that an edge passing by doesn't make it jump.
struct Eased {
  double q = 0, waited = 0;
  bool set = false;
  double to(double goal, double dt) {
    if (!set || goal >= q) {
      set = true, waited = 0;
      return q = goal;
    }
    if ((waited += dt) > kWaitS) q += (goal - q) * (1 - std::exp(-dt / kEaseS));
    return q;
  }
};

// The scene's depth as the right eye saw it a few pairs ago: rows x cols distances in metres.
struct Grid {
  int rows = 0, cols = 0;
  std::vector<float> z;
  uint64_t pair = 0;
  bool ok() const { return rows > 0 && cols > 0 && z.size() >= size_t(rows) * size_t(cols); }
  float at(int r, int c) const { return z[size_t(r) * size_t(cols) + size_t(c)]; }
};

struct Eyes {
  double m00 = 0, screen = 0;           // the projection's; the screen's distance in metres, 0 = parallel
  double left = 0, right = 0;           // offsets in metres, right is positive
  // How far a point moves for an eye, in widths of the picture.
  double shift(double eye, double q) const { return -0.5 * m00 * eye * (q - (screen > 0 ? 1 / screen : 0)); }
};

// Of the surfaces around a place in the right eye's picture: the share nearer than `z`, and the middle one of those.
inline double nearer_share(const Grid& g, double x, double y, double half_w, double half_h, double z, double nearest, double* middle) {
  *middle = 0;
  if (!g.ok()) return 0;
  const int r0 = std::clamp(int((y - half_h) * g.rows), 0, g.rows - 1), r1 = std::clamp(int((y + half_h) * g.rows), 0, g.rows - 1);
  const int c0 = std::clamp(int((x - half_w) * g.cols), 0, g.cols - 1), c1 = std::clamp(int((x + half_w) * g.cols), 0, g.cols - 1);
  float hit[256];
  size_t n = 0, all = 0;
  for (int r = r0; r <= r1; r++)
    for (int c = c0; c <= c1; c++) {
      const float d = g.at(r, c);
      if (!(d >= nearest)) continue;  // the player, or no number
      all++;
      if (d < z && n < std::size(hit)) hit[n++] = d;
    }
  if (!all || !n) return 0;
  std::nth_element(hit, hit + n / 2, hit + n);
  *middle = hit[n / 2];
  return double(n) / double(all);
}

struct Marked {
  float world[3]{};
  double seen = -1e9;  // seconds
  uint64_t pair = 0;   // its depth is worked out once per pair
  Eased depth;
  bool hidden = false;
  double fade = 0;     // 0..1 of the strength
  double q = 0, alpha = 1;
};

class Depths {
 public:
  Rules rules;
  Eyes eyes;

  void begin(uint64_t pair, double now, double dt, bool cut) {
    pair_ = pair, now_ = now, dt_ = std::clamp(dt, 0.0, 0.1);
    if (cut) targets_.clear(), aim_ = {};
    std::erase_if(targets_, [&](const Marked& t) { return now - t.seen > kForgetS; });
    if (now - aim_seen_ > kForgetS) aim_ = {};
  }

  // The anchor's target: the one that was within 1.5 m of there, or a new one, whose depth is right at once. Two enemies side by
  // side are two: one that has its place in this pair already is only shared by what the page puts on the very same spot.
  const Marked& target(const Anchor& a, const Grid& g) {
    Marked* t = nullptr;
    double best = 1.5 * 1.5;
    for (Marked& o : targets_) {
      double d = 0;
      for (int k = 0; k < 3; k++) d += double(a.world[k] - o.world[k]) * (a.world[k] - o.world[k]);
      if (d < best && (o.pair != pair_ || d < 0.3 * 0.3)) best = d, t = &o;
    }
    if (!t) t = &targets_.emplace_back();
    if (t->pair == pair_) return *t;
    const bool fresh = !t->depth.set;
    std::copy(a.world, a.world + 3, t->world);
    t->seen = now_, t->pair = pair_;
    const double z = std::max(double(a.z), kNearest), own = 1 / z;
    double front = 0;
    // Its own surface isn't in front of it; on an edge half of the picture around it is far away, or its own block.
    const double share = nearer_share(g, a.x + eyes.shift(eyes.right, own), a.y, 0.006, 0.011, z - std::max(0.5, 0.05 * z), rules.nearest, &front);
    t->hidden = share >= (t->hidden ? 0.35 : 0.6);
    double goal = own;
    if (t->hidden && rules.hidden != Hidden::fade && front > 0) goal = std::max(own, 1.005 / front);
    t->q = t->depth.to(goal, dt_);
    const double want = t->hidden && rules.hidden != Hidden::front ? 1 : 0;
    t->fade = fresh ? want : t->fade + (want - t->fade) * (1 - std::exp(-dt_ / kFadeS));
    if (std::abs(t->fade - want) < 0.01) t->fade = want;
    t->alpha = 1 - std::clamp(rules.strength, 0.0, 1.0) * t->fade;
    return *t;
  }

  // What the reticle at x, y points at: along the line from the camera, the first surface the right eye saw there.
  double aim(double x, double y, const Grid& g) {
    if (aim_pair_ == pair_) return aim_.q;
    aim_pair_ = pair_, aim_seen_ = now_;
    if (!g.ok()) return aim_.to(eyes.screen > 0 ? 1 / eyes.screen : 0, dt_);
    constexpr int kSteps = 64;
    constexpr double kFar = 400;
    double goal = 0;  // the sky: far away
    for (int i = 0; i < kSteps; i++) {
      const double z = rules.nearest * std::pow(kFar / rules.nearest, double(i) / (kSteps - 1));
      const double xr = x + eyes.shift(eyes.right, 1 / z);
      if (xr < 0 || xr >= 1) continue;
      const float d = g.at(std::clamp(int(y * g.rows), 0, g.rows - 1), std::clamp(int(xr * g.cols), 0, g.cols - 1));
      if (!(d >= rules.nearest) || d > z * 1.05) continue;
      goal = 1 / std::max<double>(d, rules.nearest);
      break;
    }
    return aim_.to(goal, dt_);
  }

  size_t count() const { return targets_.size(); }

 private:
  uint64_t pair_ = 0, aim_pair_ = 0;
  double now_ = 0, dt_ = 0, aim_seen_ = -1e9;
  std::vector<Marked> targets_;
  Eased aim_;
};

// A piece of the HUD: where it is, and where its own transform puts its origin. In widths and heights of the picture.
struct Piece {
  double x0, y0, x1, y1;
  double ox, oy;
};

// A health bar over an enemy: wide and low, its origin below it in the middle part. Up to about 20 m that origin is right on its place; farther away the page
// makes the bar smaller around a point above the origin, which then lies up to 0.0055 off (45 m), and one that moves fast is a little late.
constexpr double kBarReach = 0.012;  // the farthest measured, of one that leaped: 0.0113
inline bool bar_like(const Piece& p) {
  const double w = p.x1 - p.x0, h = p.y1 - p.y0;
  return w > 0.03 && w < 0.13 && h > 0 && w > 2 * h && p.ox > p.x0 && p.ox < p.x1 && p.oy > p.y1 && p.oy - p.y1 < 0.02;
}

// Which anchor a piece belongs to; -1: none, it stays on the screen. `last`: the one the piece drawn before it had, or -1.
// The page puts an element's origin or its middle on the anchor; its parts (bar, number, icon) lie around that. `marked(anchor)`: the page has a marker
// there. Without one nothing near it is a part: the game projects places all the time, also those it shows nothing for, and behind a menu.
// `bars`: health bars are looked for (while the player plays); *bar: this is one, by its shape and a place near its origin, not by lying right there.
template <typename Marked>
int match(const Piece& p, const std::vector<Anchor>& anchors, int last, bool* exact, Marked marked, bool bars = false, bool* bar = nullptr) {
  *exact = false;
  if (bar) *bar = false;
  const double w = p.x1 - p.x0, h = p.y1 - p.y0, cx = (p.x0 + p.x1) / 2, cy = (p.y0 + p.y1) / 2;
  if (w > 0.22 || h > 0.2 || w < 0 || h < 0) return -1;
  constexpr double kAspect = 9.0 / 16;  // distances in widths
  auto distance = [&](const Anchor& a, double x, double y) { return std::hypot(x - a.x, (y - a.y) * kAspect); };
  int best = -1;
  double d = 0.0006;  // about a texel at 1080p
  for (size_t i = 0; i < anchors.size(); i++) {
    const double e = std::min(distance(anchors[i], p.ox, p.oy), distance(anchors[i], cx, cy));
    if (e < d) d = e, best = int(i);
  }
  if (best >= 0) {
    *exact = true;
    return best;
  }
  if (bars && bar && bar_like(p)) {
    d = kBarReach;
    for (size_t i = 0; i < anchors.size(); i++)
      if (const double e = distance(anchors[i], p.ox, p.oy); e < d) d = e, best = int(i);
    if ((*bar = best >= 0)) return best;
  }
  constexpr double kReach = 0.05;
  if (last >= 0 && distance(anchors[size_t(last)], cx, cy) < kReach) return last;
  d = kReach;
  for (size_t i = 0; i < anchors.size(); i++)
    if (const double e = distance(anchors[i], cx, cy); e < d && marked(anchors[i])) d = e, best = int(i);
  return best;
}

// A rectangle the page cuts with, left to right in texels of a target `width` wide, when what lies under it is moved by `lo` to `hi`: it goes
// along, or is made wide enough for old and new places when they differ or something under it stays. An edge at the target's own stays there.
struct Span {
  double x0, x1;
};
inline Span cut_for(double x0, double x1, double width, double lo, double hi, bool still) {
  if (still || hi - lo > 0.01) lo = std::min(lo, 0.0), hi = std::max(hi, 0.0);
  const double a = x0 <= 0 ? x0 : std::max(0.0, std::floor(x0 + lo)), b = x1 >= width ? x1 : std::min(width, std::ceil(x1 + hi));
  return {a, std::max(a, b)};
}

// The same place seen last: an anchor is kept for a few pairs, because the page shows it late.
inline const Anchor& newest(const std::vector<Anchor>& anchors, size_t i) {
  const Anchor* best = &anchors[i];
  double d = 0.25;
  for (const Anchor& a : anchors) {
    if (a.pair < best->pair) continue;
    double e = 0;
    for (int k = 0; k < 3; k++) e += double(a.world[k] - anchors[i].world[k]) * (a.world[k] - anchors[i].world[k]);
    if (a.pair > best->pair ? e < 0.25 : e < d) d = e, best = &a;
  }
  return *best;
}

// The places the page has a marker on: an element whose origin or middle lies right there. While the player plays, that is enough. Otherwise (a menu, perhaps a
// scene) one of a page's hundreds of elements may lie on one of dozens of places by chance: then the element must have gone along when the place moved on the
// screen, or been a marker just before.
class Markers {
 public:
  void begin(double now) {
    now_ = now;
    std::erase_if(places_, [&](const Place& p) { return now - p.seen > kForgetS; });
  }
  // An element lies right on `a`. True: it is its marker. `fresh`: the place had none until now.
  bool on(const Anchor& a, bool playing, bool* fresh) {
    Place* p = find(a);
    if (!p) p = &places_.emplace_back(Place{{}, a.x, a.y, now_, false});
    const bool was = p->marked;
    std::copy(a.world, a.world + 3, p->world), p->seen = now_;
    p->marked |= playing || std::hypot(a.x - p->x, a.y - p->y) > 0.002;
    *fresh = p->marked && !was;
    return p->marked;
  }
  // Now or a few pictures ago: when the page is later than we keep places, the marker itself is only near its own.
  bool marked(const Anchor& a) const {
    const Place* p = const_cast<Markers*>(this)->find(a);
    return p && p->marked && now_ - p->seen <= kPartS;
  }

 private:
  struct Place {
    float world[3];
    float x, y;  // on the screen when it was first seen
    double seen;
    bool marked;
  };
  Place* find(const Anchor& a) {
    Place* best = nullptr;
    double d = 0.25;
    for (Place& p : places_) {
      double e = 0;
      for (int k = 0; k < 3; k++) e += double(a.world[k] - p.world[k]) * (a.world[k] - p.world[k]);
      if (e < d) d = e, best = &p;
    }
    return best;
  }
  double now_ = 0;
  std::vector<Place> places_;
};

// Pieces that lie near an anchor by chance: they stay where they are while the anchor moves on, for longer than the page may be late. `a` is the
// place as seen last (`newest`): the nearest of its older ones changes by itself when the camera stops, with the piece already at rest.
class Stills {
 public:
  bool still(const Piece& p, const Anchor& a, uint64_t pair) {
    uint64_t key = 1469598103934665603ull;
    for (double v : {p.x0, p.y0, p.x1, p.y1, p.ox, p.oy}) key = (key ^ uint64_t(int64_t(std::lround(v * 4000)))) * 1099511628211ull;
    std::erase_if(seen_, [&](const Seen& s) { return s.last + 6 < pair; });
    for (Seen& s : seen_)
      if (s.key == key) {
        s.last = pair;
        if (std::hypot(a.x - s.x, a.y - s.y) <= 0.002) s.off = 0;
        else if (!s.off) s.off = pair;
        s.still |= s.off && pair - s.off >= 6;
        return s.still;
      }
    if (seen_.size() < 256) seen_.push_back({key, pair, 0, a.x, a.y, false});
    return false;
  }

 private:
  struct Seen {
    uint64_t key, last, off;  // off: since when the anchor is elsewhere
    float x, y;
    bool still;
  };
  std::vector<Seen> seen_;
};

}  // namespace aberrant::markers
