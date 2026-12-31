// The board's plane (src/flat.h): on the host.
#include "flat.h"

#include <cstdio>

using namespace overlap;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
static bool near(double a, double b, double e = 1e-6) { return std::abs(a - b) < e; }

int main() {
  // The board among other things: a clue close by, a room beside it.
  std::vector<float> z;
  for (int i = 0; i < 1000; i++) z.push_back(i < 60 ? 0.35f : i < 500 ? 1.2f + 0.02f * float(i % 5) / 5 : 2 + 0.05f * float(i));
  CHECK(near(board_depth(z), 1.21, 0.02));
  z.clear();
  for (int i = 0; i < 1000; i++) z.push_back(std::pow(1.01f, float(i)));  // no board
  CHECK(!board_depth(z));
  z.assign(20, 1); CHECK(!board_depth(z));

  Board b;
  Pose p;  // at the origin, looking along z; the board 2 m away
  uint64_t id = 1;
  b.update(id, p, true, 0.016);
  CHECK(!b.distance(p));
  CHECK(b.measured(1, 2) && near(b.distance(p), 2));
  CHECK(near(b.distance_at(1), 2) && !b.distance_at(2) && !b.distance_at(17) && !b.distance_at(0));
  // Zoom by moving nearer, panning sideways: exact at once, and readings from before (3 updates old) change nothing.
  double worst = 0;
  for (int i = 1; i < 60; i++) {
    p.pos[2] = 0.02 * i, p.pos[0] = 0.05 * i;
    b.update(++id, p, false, 0.016);
    if (i > 3) CHECK(!b.measured(id - 3, 2 - 0.02 * (i - 3)));
    worst = std::max(worst, std::abs(b.distance(p) - (2 - 0.02 * i)));
  }
  CHECK(worst < 1e-6);
  // The camera tilts by 5 degrees: the same plane, seen along another line.
  p = {}, p.fwd[0] = std::sin(0.087), p.fwd[2] = std::cos(0.087);
  b.update(++id, p, false, 0.016);
  CHECK(near(b.distance(p), 2 / std::cos(0.087)) && !b.measured(id, 2 / std::cos(0.087)) && near(b.distance(p), 2 / std::cos(0.087)));
  // A board that turns out to be 10 cm farther: gently.
  p = {}, b.update(++id, p, false, 0.016); CHECK(!b.measured(id, 2.1) && near(b.distance(p), 2, 1e-3));
  for (int i = 0; i < 60; i++) {
    const double before = b.distance(p);
    b.update(++id, p, false, 0.016);
    CHECK(b.distance(p) >= before && b.distance(p) - before < 0.012);
  }
  CHECK(near(b.distance(p), 2.1, 0.001));
  // Another board, by a cut; then back: known at once. A reading from before the cut doesn't count.
  Pose map;
  map.pos[0] = 50, map.fwd[0] = 1, map.fwd[2] = 0;
  b.update(++id, map, true, 0.016); CHECK(!b.distance(map) && !b.measured(id - 1, 2.1) && !b.distance(map));
  CHECK(b.measured(id, 1.5) && near(b.distance(map), 1.5));
  p.pos[0] = 0.4;
  b.update(++id, p, true, 0.016); CHECK(near(b.distance(p), 2.1, 0.02));
  b.update(++id, map, true, 0.016); CHECK(near(b.distance(map), 1.5));
  // Remembered, but it is another one 30 cm nearer: at once, with the first reading.
  b.update(++id, p, true, 0.016);
  CHECK(b.measured(id, 1.8) && near(b.distance(p), 1.8));
  // Just behind the screen, whatever the distance and the zoom.
  for (double at : {0.6, 1.5, 4.0})
    for (double m00 : {1.0, 3.0}) CHECK(near(0.0325 * m00 * (1 / at - 1 / screen_for(at, 0.0015, 0.0325, m00)), -0.0015));

  printf(fails ? "%d checks FAILED\n" : "PASSED\n", fails);
  return fails != 0;
}
