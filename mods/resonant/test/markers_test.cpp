// Which anchor a piece of the HUD belongs to, and the depth it gets (src/markers_logic.h). Plain numbers, no game.
#include <cstdio>

#include "markers_logic.h"

using namespace aberrant::markers;
static int fails;
#define CHECK(x) (printf("%s line %d: %s\n", (x) ? "ok  " : (fails++, "FAIL"), __LINE__, #x))
static bool near_to(double a, double b, double e = 1e-3) { return std::abs(a - b) <= e; }

static Grid scene(float z) {
  Grid g{72, 480, {}, 1};
  g.z.assign(72 * 480, z);
  return g;
}
static void box(Grid& g, double x0, double y0, double x1, double y1, float z) {
  for (int r = 0; r < g.rows; r++)
    for (int c = 0; c < g.cols; c++)
      if ((c + .5) / g.cols > x0 && (c + .5) / g.cols < x1 && (r + .5) / g.rows > y0 && (r + .5) / g.rows < y1) g.z[size_t(r * g.cols + c)] = z;
}
static Piece around(double x, double y, double w, double h) { return {x - w / 2, y - h / 2, x + w / 2, y + h / 2, x, y}; }

int main() {
  constexpr double kDt = 1 / 60.0;
  Depths d;
  d.eyes = {1.0, 4, -0.0325, 0.0325};
  // The eyes: nothing moves at the screen's distance; what is nearer comes out of it, for both alike.
  CHECK(near_to(d.eyes.shift(d.eyes.left, 0.25), 0, 1e-12) && d.eyes.shift(d.eyes.left, 0.5) > 0 && d.eyes.shift(d.eyes.left, 0) < 0);
  CHECK(near_to(d.eyes.shift(d.eyes.left, 0.5), -d.eyes.shift(d.eyes.right, 0.5), 1e-12));

  uint64_t pair = 0;
  double now = 10;
  auto step = [&](bool cut = false) { d.begin(++pair, now += kDt, kDt, cut); };
  Anchor a{{0, 0, 10}, 0.5f, 0.5f, 10, 0};
  Grid far_ = scene(60);
  step();
  CHECK(near_to(1 / d.target(a, far_).q, 10));  // a new one is right at once
  // On the top edge of a block at its own distance, the far background above it: still its own depth.
  Grid edge = scene(60);
  box(edge, 0.3, 0.5, 0.7, 1, 10);
  step(), CHECK(near_to(1 / d.target(a, edge).q, 10) && !d.target(a, edge).hidden);
  // A thin pole beside it doesn't hide it; a wall does, and pulls it just in front of itself at once.
  Grid pole = scene(60);
  box(pole, 0.4985, 0, 0.5, 1, 4);
  step(), CHECK(!d.target(a, pole).hidden);
  Grid wall = scene(5);
  step(), CHECK(d.target(a, wall).hidden && d.target(a, wall).q > 0.2 && near_to(1 / d.target(a, wall).q, 5, 0.03) && d.target(a, wall).alpha == 1);
  // Back in sight: it waits, then goes back over some time.
  for (int i = 0; i < 6; i++) step(), d.target(a, far_);
  CHECK(near_to(1 / d.target(a, far_).q, 5, 0.03));
  double last = d.target(a, far_).q;
  bool smooth = true;
  for (int i = 0; i < 60; i++) step(), smooth &= d.target(a, far_).q <= last && last - d.target(a, far_).q < 0.02, last = d.target(a, far_).q;
  CHECK(smooth && near_to(last, 0.1, 0.002));
  // Half hidden: it stays what it was.
  Grid half = scene(60);
  box(half, 0, 0, 0.5024, 1, 4);  // where the right eye sees it
  step(), CHECK(!d.target(a, half).hidden);
  for (int i = 0; i < 3; i++) step(), d.target(a, wall);
  step(), CHECK(d.target(a, half).hidden);
  // The player's own back, 1.5 m away, hides nothing.
  step(true), CHECK(!d.target(a, scene(1.5f)).hidden);
  // Another target near the old one's place: its own depth, now. The old one keeps its own.
  Anchor b{{3, 0, 30}, 0.5f, 0.5f, 30, 0};
  step(), d.target(a, far_), CHECK(near_to(1 / d.target(b, far_).q, 30) && near_to(1 / d.target(a, far_).q, 10) && d.count() == 2);
  // It moves 20 cm a frame, farther away: it follows.
  for (int i = 0; i < 60; i++) step(), b.world[2] += 0.2f, b.z += 0.2f, d.target(b, far_);
  CHECK(near_to(d.target(b, far_).q, 1 / 42.0, 0.002) && d.count() == 1);  // and the one not seen for a second is forgotten
  // Two enemies, one a metre behind the other, new in the same pair: each bar keeps its own.
  Anchor e1{{20, 0, 6}, 0.5f, 0.5f, 6, 0}, e2{{20, 0, 7}, 0.5f, 0.5f, 7, 0};
  step(), d.target(e1, far_), CHECK(near_to(1 / d.target(e2, far_).q, 7) && near_to(1 / d.target(e1, far_).q, 6));
  step(), d.target(e2, far_), CHECK(near_to(1 / d.target(e1, far_).q, 6) && near_to(1 / d.target(e2, far_).q, 7));
  // Faded where it is, or faded in front.
  d.rules.hidden = Hidden::fade, d.rules.strength = 0.6;
  step(true), CHECK(near_to(d.target(a, wall).alpha, 0.4) && near_to(1 / d.target(a, wall).q, 10));
  step(), CHECK(d.target(a, far_).alpha > 0.45 && d.target(a, far_).alpha < 0.65);  // not in one step
  for (int i = 0; i < 60; i++) step(), d.target(a, far_);
  CHECK(d.target(a, far_).alpha == 1);
  d.rules.hidden = Hidden::fade_front;
  step(true), CHECK(near_to(d.target(a, wall).alpha, 0.4) && near_to(1 / d.target(a, wall).q, 5, 0.03));
  // No depth picture yet: its own depth.
  step(true), CHECK(near_to(1 / d.target(a, Grid{}).q, 10));

  // The reticle.
  d.rules = {};
  step(true), CHECK(near_to(1 / d.aim(0.5, 0.5, scene(12)), 12, 0.01));
  step(), CHECK(near_to(1 / d.aim(0.5, 0.5, scene(6)), 6, 0.01));     // nearer: at once
  step(), CHECK(near_to(1 / d.aim(0.5, 0.5, scene(40)), 6, 0.01));    // farther: not at once
  for (int i = 0; i < 90; i++) step(), d.aim(0.5, 0.5, scene(40));
  CHECK(near_to(d.aim(0.5, 0.5, scene(40)), 1 / 40.0, 0.002));
  for (int i = 0; i < 120; i++) step(), d.aim(0.5, 0.5, scene(100000));
  CHECK(d.aim(0.5, 0.5, scene(100000)) < 0.001);                      // the sky
  step(), CHECK(d.aim(0.5, 0.5, scene(0.5f)) < 0.5 + 1e-9);           // never nearer than the limit
  step(true), CHECK(near_to(d.aim(0.5, 0.5, Grid{}), 0.25));          // nothing known: the screen
  // The right eye sees a near block shifted to the left: the line from the camera still hits it, and not beside it.
  Grid block = scene(50);
  const double at_ = 0.5 + d.eyes.shift(d.eyes.right, 1 / 3.0);
  box(block, at_ - 0.006, 0.4, at_ + 0.006, 0.6, 3);
  step(true), CHECK(near_to(1 / d.aim(0.5, 0.5, block), 3, 0.01));

  // Which piece belongs to which place.
  std::vector<Anchor> all{{{0, 0, 10}, 0.40f, 0.40f, 10, 5}, {{4, 0, 20}, 0.42f, 0.41f, 20, 5}};
  bool exact;
  auto any = [](const Anchor&) { return true; };
  CHECK(match(around(0.40, 0.40, 0.02, 0.03), all, -1, &exact, any) == 0 && exact);
  CHECK(match(around(0.42, 0.41, 0.05, 0.01), all, 0, &exact, any) == 1 && exact);
  CHECK(match(around(0.412, 0.42, 0.01, 0.01), all, 0, &exact, any) == 0 && !exact);  // between two: with what was drawn before it
  CHECK(match(around(0.415, 0.42, 0.01, 0.01), all, -1, &exact, any) == 1 && !exact);
  CHECK(match(around(0.60, 0.40, 0.02, 0.03), all, 0, &exact, any) == -1);
  CHECK(match(around(0.40, 0.40, 1, 1), all, -1, &exact, any) == -1);                 // the whole screen
  all.push_back({{0, 0, 9}, 0.45f, 0.40f, 9, 6}), all.push_back({{0, 0.1f, 10}, 0.41f, 0.40f, 9.8f, 6});
  CHECK(newest(all, 0).pair == 6 && newest(all, 0).z == 9.8f && newest(all, 1).z == 20);
  // A place with nothing of the page on it has no parts; one near it that has a marker gets them.
  CHECK(match(around(0.412, 0.42, 0.01, 0.01), all, -1, &exact, [](const Anchor&) { return false; }) == -1 && !exact);
  CHECK(match(around(0.415, 0.42, 0.01, 0.01), all, -1, &exact, [](const Anchor& o) { return o.z == 10; }) == 0 && !exact);
  // Which places have one: at once while the player plays; else only what goes along with its place, or was one just before.
  Markers k;
  bool fresh;
  Anchor h{{5, 0, 9}, 0.3f, 0.3f, 9, 1};
  k.begin(1), CHECK(!k.marked(h) && k.on(h, true, &fresh) && fresh && k.marked(h) && k.on(h, true, &fresh) && !fresh);
  k.begin(1.09), CHECK(k.marked(h));
  k.begin(1.3), CHECK(!k.marked(h) && k.on(h, false, &fresh) && k.marked(h));  // the player stops playing: a scene begins
  k.begin(1.7), CHECK(!k.marked(h) && !k.on(h, false, &fresh) && !fresh && !k.marked(h));  // a page of its own came between
  bool taken = false;
  for (int i = 0; i < 200; i++) k.begin(1.7 + i * kDt), taken |= k.on(h, false, &fresh);
  CHECK(!taken);
  k.begin(5.1), h.x += 0.003f, CHECK(k.on(h, false, &fresh) && fresh);
  h.world[0] += 0.3f, k.begin(5.15), CHECK(k.marked(h));  // the enemy walks
  h.world[0] += 3, CHECK(!k.marked(h));
  // A box that stays while the anchor moves past.
  Stills s;
  Anchor m = all[0];
  bool still = false;
  for (int i = 0; i < 10; i++) m.x += 0.001f, still = s.still(around(0.43, 0.42, 0.05, 0.02), m, 10 + uint64_t(i));
  CHECK(still && !s.still(around(m.x + 0.01, 0.42, 0.05, 0.02), m, 21));
  // The page is late: the place goes on for four pairs, then its part comes along. And the camera stops: the part is there already, and the place's
  // older versions, some of them nearer to the part, go one by one.
  still = false;
  double part = m.x - 0.03;
  for (int i = 0; i < 30; i++) {
    m.x += i < 20 ? 0.004f : 0, part += i >= 4 && i < 24 ? 0.004 : 0;
    still |= s.still(around(part, 0.42, 0.01, 0.02), m, 40 + uint64_t(i));
  }
  CHECK(!still);
  std::vector<Anchor> late;
  for (int i = 0; i < 4; i++) late.push_back({{1, 2, 3}, 0.5f + 0.004f * float(i), 0.4f, 7, uint64_t(80 + i)});
  for (uint64_t now = 84; now < 100; now++) {
    std::erase_if(late, [&](const Anchor& o) { return o.pair + 4 < now; });
    late.push_back({{1, 2, 3}, 0.512f, 0.4f, 7, now});
    const Piece key = around(0.48, 0.4, 0.016, 0.028);
    const int i = match(key, late, -1, &exact, any);
    CHECK(i >= 0 && !exact && !s.still(key, newest(late, size_t(i)), now));
  }
  // A rectangle that cuts goes along with what is under it.
  auto is = [](Span s, double a, double b) { return s.x0 == a && s.x1 == b; };
  CHECK(is(cut_for(100, 150, 3840, -6.2, -6.2, false), 93, 144) && is(cut_for(100, 150, 3840, 6.2, 6.2, false), 106, 157));
  CHECK(is(cut_for(100, 150, 3840, -6.2, -6.2, true), 93, 150) && is(cut_for(100, 150, 3840, 6.2, 6.2, true), 100, 157));  // something under it stays
  CHECK(is(cut_for(100, 150, 3840, -6.2, 3, false), 93, 153));   // two depths
  CHECK(is(cut_for(0, 3840, 3840, 6.2, 6.2, false), 0, 3840));   // the whole target
  CHECK(is(cut_for(2, 3838, 3840, -6.2, 6.2, false), 0, 3840));  // never past it
  puts(fails ? "FAILED" : "PASSED");
  return fails != 0;
}
