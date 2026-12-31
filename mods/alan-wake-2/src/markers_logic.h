#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

// Which parts of the HUD's page stand for a place in the world, and what depth they get (markers.h). Numbers only, tested in
// test/markers_test.cpp. After Aberrant's (CONTROL Resonant) logic of the same name, whose page and UI library are a little different.
//   anchor   a world position the game projected onto the screen for its HUD
//   piece    a part of the page that hangs together: a rectangle, a picture, a letter
//   depth q  1 / distance in metres: what the eye sees moves with it. 0 is far away
// Distances on the page are in widths and heights of the picture, 0..1 from the top left.
namespace overlap::markers {

struct Anchor {
  float world[3];
  float x, y;
  float z;  // metres in front of the camera
  uint64_t pair;
};

// The scene's depth as the left eye, which is rendered last, saw it a few pairs ago: rows x cols distances in metres.
struct Grid {
  int rows = 0, cols = 0;
  std::vector<float> z;
  uint64_t pair = 0;
  double board = 0, board_then = 0;  // in a view of a board: metres to it in this pair and in the grid's, exact; 0: none
  bool ok() const { return rows > 0 && cols > 0 && z.size() >= size_t(rows) * size_t(cols); }
  int row(double y) const { return std::clamp(int(y * rows), 0, rows - 1); }
  int col(double x) const { return std::clamp(int(x * cols), 0, cols - 1); }
  float at(int r, int c) const { return z[size_t(r) * size_t(cols) + size_t(c)]; }
};

struct Eyes {
  double m00 = 0, screen = 0;  // the projection's; the screen's distance in metres, 0 = parallel
  double left = 0, right = 0;  // offsets in metres, right is positive
  double flat() const { return screen > 0 ? 1 / screen : 0; }
  // How far a point moves for an eye, in widths of the picture.
  double shift(double eye, double q) const { return -0.5 * m00 * eye * (q - flat()); }
};

constexpr double kAspect = 9.0 / 16;  // a height in widths
constexpr double kForgetS = 0.35;
constexpr double kInFront = 1.01;     // a marker lies this little before its place, not in the surface

// Everything the grid shows in a box, from the nearest on: the depth that `share` of it is nearer than; 0: nothing there.
inline double nearest_in(const Grid& g, double x0, double y0, double x1, double y1, double share) {
  if (!g.ok()) return 0;
  std::vector<float> z;
  for (int r = g.row(y0); r <= g.row(y1); r++)
    for (int c = g.col(x0); c <= g.col(x1); c++)
      if (const float d = g.at(r, c); d > 0.05f && d < 1e5f) z.push_back(d);
  if (z.empty()) return 0;
  const auto k = z.begin() + std::ptrdiff_t(double(z.size() - 1) * share);
  std::nth_element(z.begin(), k, z.end());
  return *k;
}
// Of the surfaces in a box: the share nearer than `z`, and the middle one of those. `nearest`: what is nearer still doesn't count.
inline double nearer_share(const Grid& g, double x0, double y0, double x1, double y1, double z, double nearest, double* middle) {
  *middle = 0;
  if (!g.ok()) return 0;
  std::vector<float> hit;
  size_t all = 0;
  for (int r = g.row(y0); r <= g.row(y1); r++)
    for (int c = g.col(x0); c <= g.col(x1); c++) {
      const float d = g.at(r, c);
      if (!(d >= nearest)) continue;
      all++;
      if (d < z) hit.push_back(d);
    }
  if (hit.empty()) return 0;
  std::nth_element(hit.begin(), hit.begin() + std::ptrdiff_t(hit.size() / 2), hit.end());
  *middle = hit[hit.size() / 2];
  return double(hit.size()) / double(all);
}

class Depths {
 public:
  Eyes eyes;
  double nearest = 2;  // metres: in play, nearer surfaces are the player's own back. In a view that holds something close they count

  void begin(uint64_t pair, double now, double dt, bool cut) {
    pair_ = pair, now_ = now, dt_ = std::clamp(dt, 0.0, 0.1);
    if (cut) places_.clear(), circle_set_ = false;
    std::erase_if(places_, [&](const Place& p) { return now - p.seen > kForgetS; });
    if (now - circle_seen_ > kForgetS) circle_set_ = false;
    if (now - text_seen_ > kForgetS) text_q_ = 0;
  }

  // Of a place: its own depth exactly, or just in front of what hides it: that at once, and back again gently.
  double marker(const Anchor& a, const Grid& g) {
    Place* p = nullptr;
    const double z = std::max(double(a.z), 0.1), own = 1 / z;
    double best = std::pow(std::clamp(0.05 * z, 0.03, 1.0), 2);
    for (Place& o : places_) {
      double d = 0;
      for (int k = 0; k < 3; k++) d += double(a.world[k] - o.world[k]) * (a.world[k] - o.world[k]);
      if (d < best) best = d, p = &o;
    }
    if (!p) p = &places_.emplace_back();
    if (p->pair == pair_ && p->seen > 0) return p->q;
    std::copy(a.world, a.world + 3, p->world);
    p->seen = now_, p->pair = pair_;
    const double x = a.x + eyes.shift(eyes.left, own), slack = std::max(std::min(0.5, 0.25 * z), 0.05 * z);
    double front = 0;
    const double share = nearer_share(g, x - 0.006, a.y - 0.011, x + 0.006, a.y + 0.011, z - slack, nearest, &front);
    p->hidden = share >= (p->hidden ? 0.35 : 0.6);
    const double want = p->hidden && front > 0 ? std::max(0.0, 1 / front - own) : 0;
    if (want >= p->extra) p->extra = want, p->waited = 0;
    else if ((p->waited += dt_) > 0.12) p->extra += (want - p->extra) * (1 - std::exp(-dt_ / 0.12));
    return p->q = (own + p->extra) * kInFront;
  }

  // The circle: what the left eye saw under its middle. Along the line from the camera, the first surface it meets. Before a board that
  // view is carried along with the camera, or zooming would leave the circle behind for a moment, and nothing lies deeper than the board.
  double circle(double x, double y, const Grid& g, double hit) {
    if (circle_pair_ == pair_ && circle_set_) return circle_q_;
    circle_pair_ = pair_, circle_seen_ = now_;
    double z = under(x, y, g);
    if (g.board > 0) z = z > 0 && g.board_then > 0 ? std::clamp(z + g.board - g.board_then, 0.05, g.board) : g.board;
    const double board_q = g.board > 0 ? kInFront / g.board : 0;
    if (board_q > 0 && circle_board_ > 0) circle_q_ += board_q - circle_board_;
    circle_board_ = board_q;
    const double goal = z > 0 ? kInFront / z : g.ok() ? 0 : hit > 0 ? kInFront / hit : eyes.flat();
    if (!circle_set_) return circle_set_ = true, wait_ = 0, circle_q_ = goal;
    if (goal >= circle_q_) wait_ = 0, circle_q_ += (goal - circle_q_) * (1 - std::exp(-dt_ / 0.03));
    else if ((wait_ += dt_) > 0.1) circle_q_ += (goal - circle_q_) * (1 - std::exp(-dt_ / 0.08));
    return circle_q_;
  }

  // The text over a piece of evidence, one flat piece: as deep as its place, or before the nearest thing the box covers. It is there at
  // once and stays, unless something comes before it or it hangs far in front.
  double text(const Anchor& a, double x0, double y0, double x1, double y1, const Grid& g) {
    if (text_pair_ == pair_ && text_q_ > 0) return text_q_;
    text_pair_ = pair_, text_seen_ = now_;
    const double own = kInFront / std::max(double(a.z), 0.1), s = eyes.shift(eyes.left, own);
    const double front = nearest_in(g, x0 + s, y0, x1 + s, y1, 0.03);
    const double q = std::max(own, front > 0 ? kInFront / front : 0);
    double d = 0;
    for (int k = 0; k < 3; k++) d += double(a.world[k] - text_[k]) * (a.world[k] - text_[k]);
    std::copy(a.world, a.world + 3, text_);
    if (!(text_q_ > 0) || d > 0.05 * 0.05 || q > text_q_ * 1.02 || q < text_q_ * 0.85) text_q_ = q;
    return text_q_;
  }

  size_t count() const { return places_.size(); }

 private:
  struct Place {
    float world[3]{};
    double seen = 0, waited = 0, extra = 0, q = 0;
    uint64_t pair = 0;
    bool hidden = false;
  };
  double under(double x, double y, const Grid& g) const {
    if (!g.ok()) return 0;
    constexpr int kSteps = 64;
    constexpr double kFar = 400, kFirst = 0.1;
    for (int i = 0; i < kSteps; i++) {
      const double z = kFirst * std::pow(kFar / kFirst, double(i) / (kSteps - 1)), at = x + eyes.shift(eyes.left, 1 / z);
      if (at < 0 || at >= 1) continue;
      const double d = nearest_in(g, at - 0.006, y - 0.011, at + 0.006, y + 0.011, 0.5);
      if (d > 0 && d <= z * 1.07) return d;
    }
    return 0;
  }
  uint64_t pair_ = 0, circle_pair_ = 0, text_pair_ = 0;
  double now_ = 0, dt_ = 0;
  std::vector<Place> places_;
  bool circle_set_ = false;
  double circle_q_ = 0, circle_seen_ = -1e9, wait_ = 0;
  double circle_board_ = 0;  // the board's, when circle_q_ was made
  float text_[3]{};
  double text_q_ = 0, text_seen_ = -1e9;
};

// A piece, and where its own transform puts its origin, if it has one that moves it.
struct Piece {
  double x0, y0, x1, y1;
  double ox = -9, oy = -9;
  double w() const { return x1 - x0; }
  double h() const { return y1 - y0; }
  double cx() const { return (x0 + x1) / 2; }
  double cy() const { return (y0 + y1) / 2; }
};
inline double apart(double x, double y, double u, double v) { return std::hypot(x - u, (y - v) * kAspect); }

// The same place seen last: an anchor is kept for a few pairs, because the page shows it late.
inline const Anchor& newest(const std::vector<Anchor>& anchors, size_t i) {
  const Anchor* best = &anchors[i];
  double d = 0.25;
  for (const Anchor& a : anchors) {
    if (a.pair < best->pair) continue;
    double e = 0;
    for (int k = 0; k < 3; k++) e += double(a.world[k] - anchors[i].world[k]) * (a.world[k] - anchors[i].world[k]);
    if (a.pair > best->pair ? e < std::min(0.25, 0.01 * a.z * a.z) : e < d) d = e, best = &a;
  }
  return *best;
}

// The page's measures, from its style sheet: heights are in hundredths of the picture's height (vh).
constexpr double kVh = 0.01, kVhW = kVh * kAspect;
constexpr double kTextOff = 4.63 * kVhW, kTextOffY = 2.78 * kVh;  // from the evidence to its text's box, beside and above or below
constexpr double kPromptBox = 7.4 * kVhW;                        // a prompt's icon stands with its lower left corner on the place

enum class What { flat, marker, circle, text };

// Goes through one paint's pieces in the order they are drawn. Most of the page belongs to the screen and stays there: a piece moves only
// when it lies right on a place (the page puts an element's middle on it, or a prompt's corner), or comes right after one that does and
// touches it. Being near a place isn't enough: the game projects places all the time, also those it shows nothing for.
class Page {
 public:
  std::vector<Anchor> anchors;
  bool has_circle = false;
  std::vector<std::pair<float, float>> circle;  // where the cursor was in the last few pairs, the newest first
  bool has_text = false;                        // evidence has its text out: its place, and the origin of the text
  double text_x = 0, text_y = 0;

  void begin() { chain_ = What::flat, box_ = {}, text_box_ = {}, text_on_ = false; }

  // *which: the anchor of a marker.
  What decide(const Piece& p, int* which) {
    *which = -1;
    // Nothing to see, or a layer as large as the page: neither moves, and neither comes between a marker and its words.
    if (!(p.w() > 0) || !(p.h() > 0) || (p.w() > 0.6 && p.h() > 0.7)) return What::flat;
    if (p.w() > 0.6 || p.h() > 0.7) return flat();
    const bool round = p.w() < p.h() * kAspect * 1.35 && p.h() * kAspect < p.w() * 1.35;
    if (has_circle && round && p.w() < 0.08)
      for (auto [x, y] : circle)
        if (apart(p.cx(), p.cy(), x, y) < 0.0012) return start(What::circle, -1, p, which);
    if (has_text) {
      if (text_on_ && within(p, text_box_, 0.004)) return What::text;
      if (!text_on_ && fits_text(p)) return chain_ = What::flat, text_on_ = true, text_box_ = p, What::text;
    }
    if (p.w() > 0.22 || p.h() > 0.3) return flat();
    if (round && p.w() > 0.007) {
      const bool prompt = p.w() > 0.7 * kPromptBox && p.w() < 1.3 * kPromptBox;
      int best = -1;
      double d = 0.0013;  // the page puts the middle a texel or so beside the place, 0.0007 on the 4K page
      for (size_t i = 0; i < anchors.size(); i++) {
        const Anchor& a = anchors[i];
        double e = std::min(apart(a.x, a.y, p.cx(), p.cy()), apart(a.x, a.y, p.ox, p.oy));
        if (prompt) e = std::min(e, apart(a.x, a.y, p.x0, p.y1));
        if (e < d) d = e, best = int(i);
      }
      if (best >= 0) return start(What::marker, best, p, which);
    }
    // Words that hang on a place by their own transform (an answer to choose), whatever the letter's shape.
    for (size_t i = 0; i < anchors.size(); i++)
      if (apart(anchors[i].x, anchors[i].y, p.ox, p.oy) < 0.0003) return start(What::marker, int(i), p, which);
    // The words beside a prompt or the circle, letter by letter.
    if (chain_ != What::flat && touches(p, box_, 0.012)) {
      const Piece all{std::min(box_.x0, p.x0), std::min(box_.y0, p.y0), std::max(box_.x1, p.x1), std::max(box_.y1, p.y1)};
      if (all.w() < 0.5 && all.h() < 0.3) return box_ = all, *which = anchor_, chain_;
    }
    return flat();
  }
  const Piece& text_box() const { return text_box_; }

 private:
  // `gap` in widths.
  static bool touches(const Piece& p, const Piece& box, double gap) {
    return p.x0 < box.x1 + gap && p.x1 > box.x0 - gap && p.y0 < box.y1 + gap / kAspect && p.y1 > box.y0 - gap / kAspect;
  }
  static bool within(const Piece& p, const Piece& box, double gap) {
    return p.x0 > box.x0 - gap && p.x1 < box.x1 + gap && p.y0 > box.y0 - gap / kAspect && p.y1 < box.y1 + gap / kAspect;
  }
  bool fits_text(const Piece& p) const {
    if (p.w() < 0.04 || p.h() < 0.025 || p.w() > 0.32) return false;
    auto is = [](double a, double b) { return std::abs(a - b) < 0.0035; };
    const bool level = text_y > p.y0 - 0.006 && text_y < p.y1 + 0.006, over = is(p.cx(), text_x);
    return (level && (is(p.x0, text_x + kTextOff) || is(p.x1, text_x - kTextOff))) || (over && (is(p.y0, text_y + kTextOffY) || is(p.y1, text_y - kTextOffY))) ||
           (is(p.x0, text_x) && is(p.y0, text_y));
  }
  What flat() { return chain_ = What::flat; }
  What start(What what, int i, const Piece& p, int* which) {
    // The next letter of the same place: what comes after touches any of them. (A place is there several times, once per pair.)
    const bool more = chain_ == What::marker && what == chain_ && apart(anchors[size_t(i)].x, anchors[size_t(i)].y, anchors[size_t(anchor_)].x, anchors[size_t(anchor_)].y) < 0.003;
    box_ = more ? Piece{std::min(box_.x0, p.x0), std::min(box_.y0, p.y0), std::max(box_.x1, p.x1), std::max(box_.y1, p.y1)} : p;
    return chain_ = what, *which = anchor_ = i, what;
  }

  What chain_ = What::flat;  // of the piece before
  int anchor_ = -1;
  Piece box_{}, text_box_{};
  bool text_on_ = false;
};

// Triangles to pieces: those that share a vertex hang together.
struct Triangles {
  std::vector<Piece> pieces;
  std::vector<uint32_t> of;  // the piece of each triangle
};
// corner(k, &vertex, xy): the k-th index' vertex, and its place on the page.
template <typename Corner>
Triangles split(uint32_t indices, Corner corner) {
  Triangles t;
  struct Known {
    uint32_t vertex, piece;
  };
  std::vector<Known> known;  // open addressing by vertex
  size_t size = 16;
  while (size < indices * 2u) size *= 2;
  known.assign(size, {UINT32_MAX, 0});
  std::vector<uint32_t> root;
  auto top = [&](uint32_t p) {
    while (root[p] != p) p = root[p] = root[root[p]];
    return p;
  };
  for (uint32_t k = 0; k + 2 < indices; k += 3) {
    uint32_t mine = UINT32_MAX;
    double xy[3][2];
    for (uint32_t c = 0; c < 3; c++) {
      uint32_t v = 0;
      corner(k + c, &v, xy[c]);
      size_t at = (v * 2654435761u) & (size - 1);
      while (known[at].vertex != UINT32_MAX && known[at].vertex != v) at = (at + 1) & (size - 1);
      if (known[at].vertex == UINT32_MAX) {
        if (mine == UINT32_MAX) mine = uint32_t(root.size()), root.push_back(mine), t.pieces.push_back({9, 9, -9, -9});
        known[at] = {v, mine};
      } else if (const uint32_t other = top(known[at].piece); mine == UINT32_MAX) {
        mine = other;
      } else if (const uint32_t m = top(mine); m != other) {
        const uint32_t to = std::min(m, other), from = std::max(m, other);
        const Piece f = t.pieces[from];
        Piece& p = t.pieces[to];
        p.x0 = std::min(p.x0, f.x0), p.y0 = std::min(p.y0, f.y0), p.x1 = std::max(p.x1, f.x1), p.y1 = std::max(p.y1, f.y1);
        root[from] = to, mine = to;
      }
    }
    Piece& p = t.pieces[mine = top(mine)];
    for (auto& [x, y] : xy) p.x0 = std::min(p.x0, x), p.x1 = std::max(p.x1, x), p.y0 = std::min(p.y0, y), p.y1 = std::max(p.y1, y);
    t.of.push_back(mine);
  }
  for (uint32_t& p : t.of) p = top(p);
  return t;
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

}  // namespace overlap::markers
