#include "stereo_common/view.h"

#include <cmath>
#include <cstring>

namespace th::stereo_common {
namespace {

struct M4 {
  double m[4][4];
};

M4 load43(const void* base, int off) {
  double d[12];
  memcpy(d, static_cast<const char*>(base) + off, sizeof d);
  M4 r{};
  for (int i = 0; i < 4; i++) {
    for (int j = 0; j < 3; j++) r.m[i][j] = d[3 * i + j];
    r.m[i][3] = i == 3 ? 1 : 0;
  }
  return r;
}
M4 load44(const void* base, int off) {
  M4 r;
  memcpy(r.m, static_cast<const char*>(base) + off, sizeof r.m);
  return r;
}
void store43(void* base, int off, const M4& a) {
  double d[12];
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 3; j++) d[3 * i + j] = a.m[i][j];
  memcpy(static_cast<char*>(base) + off, d, sizeof d);
}
void store44(void* base, int off, const M4& a) { memcpy(static_cast<char*>(base) + off, a.m, sizeof a.m); }

M4 mul(const M4& a, const M4& b) {
  M4 r{};
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++)
      for (int k = 0; k < 4; k++) r.m[i][j] += a.m[i][k] * b.m[k][j];
  return r;
}

bool finite(const M4& a) {
  for (auto& row : a.m)
    for (double x : row)
      if (!std::isfinite(x)) return false;
  return true;
}

M4 identity() {
  M4 r{};
  for (int i = 0; i < 4; i++) r.m[i][i] = 1;
  return r;
}

constexpr double kAxis = 1e-3;     // unit length, right angles, projection constants
constexpr double kProduct = 1e-5;  // loose enough for matrices computed in single precision

// x * y == want, each element within kProduct of the size of the terms that made it up.
bool product_is(const M4& x, const M4& y, const M4& want) {
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++) {
      double sum = 0, scale = 1;
      for (int k = 0; k < 4; k++) {
        double t = x.m[i][k] * y.m[k][j];
        sum += t;
        scale += std::fabs(t);
      }
      if (std::fabs(sum - want.m[i][j]) > kProduct * scale) return false;
    }
  return true;
}

}  // namespace

bool view_check(const void* view, const MViewLayout& l, std::string* why) {
  auto no = [&](const char* w) {
    if (why) *why = w;
    return false;
  };
  M4 w2v = load43(view, l.world_to_view), v2w = load43(view, l.view_to_world), p = load44(view, l.view_to_clip);
  M4 ip = load44(view, l.clip_to_view), w2c = load44(view, l.world_to_clip), c2w = load44(view, l.clip_to_world);
  for (const M4* a : {&w2v, &v2w, &p, &ip, &w2c, &c2w})
    if (!finite(*a)) return no("not finite");
  for (int i = 0; i < 3; i++)
    for (int j = i; j < 3; j++) {
      double d = 0;
      for (int k = 0; k < 3; k++) d += v2w.m[i][k] * v2w.m[j][k];
      if (std::fabs(d - (i == j ? 1 : 0)) > kAxis) return no("view-to-world axes are not orthonormal");
    }
  if (!product_is(w2v, v2w, identity())) return no("world-to-view is not the inverse of view-to-world");
  if (!(p.m[0][0] > 0.05 && p.m[0][0] < 50)) return no("projection x scale out of range");
  if (std::fabs(std::fabs(p.m[2][3]) - 1) > kAxis || std::fabs(p.m[3][3]) > kAxis || std::fabs(p.m[0][3]) > kAxis ||
      std::fabs(p.m[1][3]) > kAxis)
    return no("not a perspective projection");
  if (!product_is(p, ip, identity())) return no("clip-to-view is not the inverse of view-to-clip");
  if (!product_is(w2v, p, w2c)) return no("world-to-clip is not world-to-view * view-to-clip");
  if (!product_is(ip, v2w, c2w)) return no("clip-to-world is not clip-to-view * view-to-world");
  return true;
}

void view_bias(void* copy, const MViewLayout& l, double off_m, double convergence_m) {
  M4 w2v = load43(copy, l.world_to_view), v2w = load43(copy, l.view_to_world), p = load44(copy, l.view_to_clip);
  M4 ip = load44(copy, l.clip_to_view);
  // Position += right * off; the same move seen from the view: every point's x drops by off.
  for (int j = 0; j < 3; j++) v2w.m[3][j] += off_m * v2w.m[0][j];
  w2v.m[3][0] -= off_m;
  // A constant NDC shift: clip.x += s * clip.w for every point. clip.w is the distance, and the move
  // displaces a point by -off * m00 / distance, so s = off * m00 / convergence cancels it there.
  double s = convergence_m > 0 ? off_m * p.m[0][0] / convergence_m : 0;
  for (int i = 0; i < 4; i++) p.m[i][0] += s * p.m[i][3];
  // Its inverse undoes the shift first: row 3 of inverse(shift) is (-s, 0, 0, 1).
  for (int j = 0; j < 4; j++) ip.m[3][j] -= s * ip.m[0][j];
  store43(copy, l.view_to_world, v2w);
  store43(copy, l.world_to_view, w2v);
  store44(copy, l.view_to_clip, p);
  store44(copy, l.clip_to_view, ip);
  store44(copy, l.world_to_clip, mul(w2v, p));
  store44(copy, l.clip_to_world, mul(ip, v2w));
}

}  // namespace th::stereo_common
