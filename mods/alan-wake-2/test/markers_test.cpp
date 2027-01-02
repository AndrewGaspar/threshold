// Which pieces of the page belong to a place in the world, and how deep they lie (src/markers_logic.h): on the host.
#include "markers_logic.h"

#include <cstdio>

using namespace overlap::markers;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)
static bool near(double a, double b, double e = 1e-6) { return std::abs(a - b) < e; }

static Piece box(double cx, double cy, double w_vh, double h_vh) { return {cx - w_vh * kVhW / 2, cy - h_vh * kVh / 2, cx + w_vh * kVhW / 2, cy + h_vh * kVh / 2}; }
static Anchor place(double x, double y, float z, uint64_t pair = 1) { return {{float(x * z), float(y * z), z}, float(x), float(y), z, pair}; }

int main() {
  // --- what belongs to a place
  Page page;
  page.anchors = {place(0.4, 0.3, 0.5f), place(0.7, 0.6, 0.5f)};
  int which = 0;
  auto is = [&](const Piece& p) { return page.decide(p, &which); };
  page.begin();
  CHECK(is(box(0.7, 0.6, 3, 3)) == What::marker && which == 1);
  CHECK(is(box(0.7002, 0.6, 2, 2)) == What::marker);                 // the picture in it
  CHECK(is(box(0.715, 0.6, 1, 1.5)) == What::marker && which == 1);   // a letter right beside it
  CHECK(is(box(0.722, 0.6, 1, 1.5)) == What::marker);
  CHECK(is(box(0.76, 0.6, 1, 1.5)) == What::flat);                   // not touching
  CHECK(is(box(0.722, 0.6, 1, 1.5)) == What::flat);                  // nor after something that isn't its own
  CHECK(is(box(0.4, 0.3, 0.8, 1.5)) == What::flat);                  // a letter that lies on a place by chance
  CHECK(is(box(0.4, 0.3, 30, 4)) == What::flat);                     // a line of text
  CHECK(is({0.4, 0.3 - 0.074, 0.4 + kPromptBox, 0.3}) == What::marker && which == 0);  // a prompt stands on its corner
  page.begin();
  CHECK(is({0.4, 0.3 - 0.03, 0.4 + 0.03 * kAspect, 0.3}) == What::flat);
  Piece own = box(0.9, 0.9, 5, 5);
  own.ox = 0.4, own.oy = 0.3;
  CHECK(is(own) == What::marker && which == 0);
  // The circle, also where it was two pictures ago, with its words below.
  page.has_circle = true, page.circle = {{0.52f, 0.5f}, {0.51f, 0.5f}, {0.5f, 0.5f}};
  page.begin();
  CHECK(is(box(0.5, 0.5, 6, 6)) == What::circle && is(box(0.5, 0.545, 1, 1.5)) == What::circle && is(box(0.506, 0.545, 1, 1.5)) == What::circle);
  CHECK(is(box(0.8, 0.95, 1, 1.5)) == What::flat && is(box(0.52, 0.5, 40, 40)) == What::flat);
  // As the 4K page draws them (r13): evidence's icons a texel beside their places, and COLLECT below the circle.
  page.begin(), page.circle = {{0.7227f, 0.6111f}}, page.anchors = {place(0.4963, 0.1330, 2.19f), place(0.7339, 0.6146, 1.87f)};
  CHECK(is({0.7176, 0.5857, 0.7512, 0.6454}) == What::marker && which == 1);
  CHECK(is({0.6996, 0.5701, 0.7457, 0.6521}) == What::circle && is({0.7181, 0.5984, 0.7277, 0.6238}) == What::circle);
  CHECK(is({0.7066, 0.6671, 0.7139, 0.6856}) == What::circle && is({0.7063, 0.6667, 0.7136, 0.6852}) == What::circle);
  // An answer to choose in a talk: its letters hang on the place by their origin, the key's picture comes after them, before the first.
  page.begin(), page.has_circle = false, page.anchors = {place(0.9021, 0.4639, 1.41f), place(0.9021, 0.4638, 1.41f)};
  for (const Piece& p : {Piece{0.9221, 0.4726, 0.9247, 0.4939}, Piece{0.9259, 0.4726, 0.9282, 0.4811}, Piece{0.9286, 0.4781, 0.9359, 0.4939}, Piece{1.0020, 0.4777, 1.0088, 0.4939}, Piece{1.0103, 0.4888, 1.0127, 0.4939}}) {
    Piece q = p;
    q.ox = 0.9021, q.oy = 0.4638;
    CHECK(is(q) == What::marker);
  }
  CHECK(is({0.95, 0.47, 0.95, 0.47}) == What::flat && is({0, 0, 1, 1}) == What::flat);  // a blank, and the page's own layer
  CHECK(is({0.9017, 0.4701, 0.9158, 0.4951}) == What::marker);
  page.anchors = {place(0.4, 0.3, 0.5f), place(0.7, 0.6, 0.5f)};
  // The text over a piece of evidence at 0.4, 0.3: its box to the right, letters in it; hints elsewhere stay.
  page.has_text = true, page.text_x = 0.4, page.text_y = 0.3, page.has_circle = false;
  for (const Piece& b : {Piece{0.4 + kTextOff, 0.2, 0.6, 0.4}, Piece{0.2, 0.28, 0.4 - kTextOff, 0.4}, Piece{0.3, 0.3 + kTextOffY, 0.5, 0.5}, Piece{0.4, 0.3, 0.66, 0.83}}) {
    page.begin();
    CHECK(is(box(0.4, 0.3, 3, 3)) == What::marker && is(box((b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2, 1, 1.5)) == What::flat);
    CHECK(is(b) == What::text && is(box((b.x0 + b.x1) / 2, (b.y0 + b.y1) / 2, 1, 1.5)) == What::text && is({b.x0, b.y0, b.x0 + 0.05, b.y0 + 0.02}) == What::text);
    CHECK(is(box(0.9, 0.95, 1, 1.5)) == What::flat);
  }
  page.begin(), which = 0;
  CHECK(is({0.45, 0.2, 0.6, 0.4}) == What::flat);

  // --- how deep
  const double e = 0.0325;
  Eyes eyes{1.5, 4, -e, e};
  Grid g{32, 80, std::vector<float>(32 * 80, 0.6f), 1};  // a wall, a piece of paper before it from 0.25 to 0.55
  for (int r = 0; r < 32; r++)
    for (int c = 20; c < 44; c++) g.z[size_t(r * 80 + c)] = 0.4f;
  Depths d;
  d.eyes = eyes, d.nearest = 0.05;
  uint64_t pair = 0;
  double now = 0;
  auto step = [&](double dt = 0.02) { d.begin(++pair, now += dt, dt, false); };
  step();
  const Anchor on_paper = place(0.45, 0.5, 0.4f), on_wall = place(0.8, 0.5, 0.6f), hidden = place(0.45, 0.6, 2);
  CHECK(near(d.marker(on_paper, g), kInFront / 0.4) && near(d.marker(on_wall, g), kInFront / 0.6));
  CHECK(near(d.marker(hidden, g), kInFront / 0.4, 1e-3));  // behind something: just in front of that
  // Its own depth is followed exactly, there is no lag when the camera comes nearer or goes away.
  for (float z : {0.41f, 0.45f, 0.5f, 0.43f}) {
    step();
    CHECK(near(d.marker(place(0.8, 0.5, z), g), kInFront / z));
  }
  // In play the player's own back in front of the camera doesn't count.
  step(), d.nearest = 2;
  CHECK(near(d.marker(place(0.45, 0.7, 5), g), kInFront / 5));
  d.nearest = 0.05;
  // Two places 6 cm apart are two.
  step();
  Anchor a = on_wall, b = on_wall;
  b.world[0] += 0.06f, b.z = 0.5f;
  CHECK(near(d.marker(a, g), kInFront / 0.6) && near(d.marker(b, g), kInFront / 0.5));

  // The circle: what is under its middle in the left eye; from the paper to the wall and back it glides, in under a quarter of a second.
  step();
  CHECK(near(d.circle(0.4, 0.5, g, 0), kInFront / 0.4, 1e-3));
  double last = d.circle(0.4, 0.5, g, 0), worst = 0;
  auto glide = [&](double x, double z) {
    worst = 0;
    for (int i = 0; i < 25; i++) {
      step();
      const double q = d.circle(x, 0.5, g, 0);
      worst = std::max(worst, std::abs(eyes.shift(e, q) - eyes.shift(e, last))), last = q;
    }
    CHECK(near(last, kInFront / z, 0.05));
  };
  glide(0.75, 0.6); CHECK(worst < 0.006);
  glide(0.4, 0.4);
  CHECK(near(Depths{}.circle(0.5, 0.5, {}, 0), 0));
  Depths blind;
  blind.eyes = eyes, blind.begin(1, 1, 0.02, false);
  CHECK(near(blind.circle(0.5, 0.5, {}, 0), 0.25));  // nothing known: at the screen
  blind.begin(2, 3, 0.02, false);
  CHECK(near(blind.circle(0.5, 0.5, {}, 0.5), kInFront / 0.5));

  // On a board: the reading is an update or two old while the view zooms, 0.8 to 0.4 m in 15 updates and back. The circle stays on the
  // board and on a clue 1 cm before it, and where nothing was read or something lies behind, it is on the board too.
  for (const float before : {0.0f, 0.01f, -1.0f, -3.0f}) {
    Depths on;
    on.eyes = eyes;
    double t = 0, off = 0;
    auto board = [](int i) { return i < 5 ? 0.8 : i < 20 ? 0.8 - (i - 5) * 0.4 / 15 : i < 40 ? 0.4 : i < 55 ? 0.4 + (i - 40) * 0.4 / 15 : 0.8; };
    for (int i = 0; i < 80; i++) {
      Grid old{32, 160, std::vector<float>(32 * 160, before == -1 ? 0.0f : float(board(std::max(0, i - 2))) - before), uint64_t(i)};
      old.board = board(i), old.board_then = board(std::max(0, i - 2));
      on.begin(uint64_t(i + 1), t += 0.022, 0.022, false);
      const double q = on.circle(0.5, 0.5, old, 0), want = kInFront / (board(i) - std::max(0.0f, before));
      off = std::max(off, std::abs(eyes.shift(e, q) - eyes.shift(e, want)));
    }
    CHECK(off < 0.001);
  }

  // The text: as deep as the evidence at once, or before what it covers; it doesn't slide, and small changes don't move it.
  step();
  const double first = d.text(on_wall, 0.82, 0.4, 0.95, 0.6, g);
  CHECK(near(first, kInFront / 0.6, 1e-3));
  Anchor closer = on_wall;
  closer.z = 0.595f;
  step(); CHECK(d.text(closer, 0.82, 0.4, 0.95, 0.6, g) == first);
  step();
  CHECK(near(d.text(on_wall, 0.5, 0.4, 0.78, 0.6, g), kInFront / 0.4, 1e-3));  // partly over the paper
  step();
  CHECK(near(d.text(on_wall, 0.82, 0.4, 0.95, 0.6, g), kInFront / 0.6, 1e-3));

  // --- triangles: two rectangles and a triangle fan that joins late
  const uint32_t index[] = {0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7, 8, 9, 10, 11, 12, 13, 10, 11, 9};
  const double xy[][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}, {2, 0}, {3, 0}, {2, 1}, {3, 1}, {4, 0}, {5, 0}, {4, 1}, {6, 0}, {7, 0}, {6, 1}};
  const Triangles t = split(21, [&](uint32_t k, uint32_t* v, double* at) { *v = index[k], at[0] = xy[*v][0], at[1] = xy[*v][1]; });
  CHECK(t.of.size() == 7 && t.of[0] == t.of[1] && t.of[2] == t.of[3] && t.of[0] != t.of[2] && t.of[4] == t.of[5] && t.of[5] == t.of[6] && t.of[4] != t.of[2]);
  CHECK(t.pieces[t.of[0]].x1 == 1 && t.pieces[t.of[2]].x0 == 2 && t.pieces[t.of[4]].x0 == 4 && t.pieces[t.of[4]].x1 == 7);

  // A rectangle that cuts goes along, unless something under it stays.
  Span s = cut_for(100, 200, 1000, 12, 12, false);
  CHECK(s.x0 == 112 && s.x1 == 212);
  s = cut_for(100, 200, 1000, 12, 12, true); CHECK(s.x0 == 100 && s.x1 == 212);

  printf(fails ? "%d checks FAILED\n" : "PASSED\n", fails);
  return fails != 0;
}
