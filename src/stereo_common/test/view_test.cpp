// Host test (no game needed): scripts/build test
#include "stereo_common/output.h"
#include "stereo_common/view.h"

#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>

using namespace th::stereo_common;

static int fails = 0;
static bool eye_view(const MViewLayout& l, const void* src, void* dst, double off, double conv) {
  std::string why;
  if (!view_check(src, l, &why)) return false;
  memcpy(dst, src, size_t(l.size));
  view_bias(dst, l, off, conv);
  return true;
}
#define CHECK(c) \
  do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

struct View {
  double head;
  double w2v[4][3], v2w[4][3], p[4][4], ip[4][4], w2c[4][4], c2w[4][4];
  double tail;
};
static const MViewLayout L{offsetof(View, w2v), offsetof(View, v2w), offsetof(View, p), offsetof(View, ip),
                          offsetof(View, w2c), offsetof(View, c2w), sizeof(View)};

static void mul(const double a[4][4], const double b[4][4], double r[4][4]) {
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++) {
      r[i][j] = 0;
      for (int k = 0; k < 4; k++) r[i][j] += a[i][k] * b[k][j];
    }
}
static void wide(const double a[4][3], double r[4][4]) {
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++) r[i][j] = j < 3 ? a[i][j] : i == 3;
}

// A camera far from the origin, turned, reversed depth; `hand` is the sign of view depth (clip.w).
static View make(double hand) {
  View v{};
  v.head = 11, v.tail = 22;
  double yaw = 0.7, pitch = -0.3, cy = cos(yaw), sy = sin(yaw), cp = cos(pitch), sp = sin(pitch);
  double ax[3][3] = {{cy, 0, -sy}, {sy * sp, cp, cy * sp}, {sy * cp, -sp, cy * cp}};
  double pos[3] = {1234.5, -67.8, 901.2};
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) v.v2w[i][j] = ax[i][j], v.w2v[j][i] = ax[i][j];
  for (int j = 0; j < 3; j++) {
    v.v2w[3][j] = pos[j];
    for (int k = 0; k < 3; k++) v.w2v[3][j] -= pos[k] * ax[j][k];
  }
  double sx = 0.9, syy = 1.6, n = 0.05;
  v.p[0][0] = sx, v.p[1][1] = syy, v.p[2][3] = hand, v.p[3][2] = n;
  v.ip[0][0] = 1 / sx, v.ip[1][1] = 1 / syy, v.ip[2][3] = 1 / n, v.ip[3][2] = hand;
  double a[4][4], b[4][4];
  wide(v.w2v, a), mul(a, v.p, v.w2c);
  wide(v.v2w, b), mul(v.ip, b, v.c2w);
  return v;
}

// NDC x of a point given in the unmoved camera's view space.
static double ndc_x(const View& orig, const View& eye, double x, double y, double z) {
  double w[4] = {0, 0, 0, 1}, c[4] = {};
  for (int j = 0; j < 3; j++) w[j] = x * orig.v2w[0][j] + y * orig.v2w[1][j] + z * orig.v2w[2][j] + orig.v2w[3][j];
  for (int j = 0; j < 4; j++)
    for (int k = 0; k < 4; k++) c[j] += w[k] * eye.w2c[k][j];
  return c[0] / c[3];
}

int main() {
  for (double hand : {1.0, -1.0}) {
    const View o = make(hand);
    const View before = o;
    std::string why;
    CHECK(view_check(&o, L, &why));
    View l, r, q, same;
    CHECK(eye_view(L, &o, &l, -0.0325, 4));
    CHECK(eye_view(L, &o, &r, 0.0325, 4));
    CHECK(memcmp(&o, &before, sizeof o) == 0);
    CHECK(r.head == 11 && r.tail == 22);
    CHECK(view_check(&l, L, &why));
    CHECK(view_check(&r, L, &why));
    // Screen plane at 4 m: no disparity there, crossed (the left eye sees it further right) in front.
    auto disp = [&](double z) { return ndc_x(o, r, 0.4, 0.2, z * hand) - ndc_x(o, l, 0.4, 0.2, z * hand); };
    CHECK(fabs(disp(4)) < 1e-9);
    CHECK(disp(1) < -0.01);
    CHECK(disp(100) > 0.01);
    CHECK(fabs(disp(1) - 0.065 * 0.9 * (1 / 4. - 1)) < 1e-9);
    // Parallel: the projection is untouched, far things sit at the screen.
    CHECK(eye_view(L, &o, &q, 0.0325, 0));
    CHECK(memcmp(q.p, o.p, sizeof o.p) == 0);
    CHECK(fabs(ndc_x(o, q, 0, 0, 1e6 * hand)) < 1e-6);
    // No offset changes nothing (within rounding).
    CHECK(eye_view(L, &o, &same, 0, 4));
    for (size_t i = 0; i < sizeof(View) / 8; i++)
      CHECK(fabs(((double*)&same)[i] - ((const double*)&o)[i]) <= 1e-9 * (1 + fabs(((const double*)&o)[i])));
    auto refused = [&](const View& bad) {
      why.clear();
      CHECK(!view_check(&bad, L, &why));
      CHECK(!why.empty());
    };
    View b = o;
    b.p[2][3] = 0, b.p[3][3] = 1, refused(b);
    b = o, b.v2w[3][0] += 1, refused(b);
    b = o, b.w2v[1][1] = NAN, refused(b);
    b = o, b.w2c[0][0] *= 1.1, refused(b);
    b = o, b.p[0][0] = -0.9, refused(b);
    refused(View{});
  }
  // Side by side: the halves tile the buffer, the left eye on the left.
  for (Output o : {Output::hsbs, Output::sbs})
    for (int W : {1920, 1367}) {
      Rect l = output_half(o, 0, W, 1080), r = output_half(o, 1, W, 1080);
      CHECK(l.x == 0 && l.y == 0 && r.y == 0 && l.h == 1080 && r.h == 1080);
      CHECK(r.x == l.w && r.x + r.w == W * int(output_width_scale(o)));
      CHECK(o == Output::sbs ? l.w == W && r.w == W : l.w == W / 2);
    }
  puts(fails ? "view: FAILED" : "view: ok");
  return fails != 0;
}
