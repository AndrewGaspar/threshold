#pragma once
#include <string>

// The eye's camera, shared by the games whose engine keeps Northlight's m::View (Alan Wake II,
// CONTROL Resonant). Plain maths on a copy of the view: no engine function is called, and nothing
// here depends on Windows (test/view_test.cpp runs on the host: scripts/build test).
//
// Source: Threshold's make_eye_view() and conv_ndc_for() (src/features/stereo/stereo.cpp at b56cb61),
// which go through Control's exported m::View setters instead. Same formula and signs.
namespace th::stereo_common {

// Byte offsets of the matrices inside a game's m::View. All are doubles for row vectors
// (v' = v * M), rows stored one after the other.
struct MViewLayout {
  int world_to_view;  // 4x3
  int view_to_world;  // 4x3: rows right, up, forward, position
  int view_to_clip;   // 4x4
  int clip_to_view;   // 4x4, inverse of view_to_clip
  int world_to_clip;  // 4x4, world_to_view * view_to_clip
  int clip_to_world;  // 4x4, inverse of world_to_clip
  int size;           // of the whole object
};

// Whether the bytes at `view` are what the layout says: finite, a perspective projection (infinite
// and reversed-Z ones included; either sign of clip.w), an orthonormal pose, and every matrix
// consistent with the others. False with a reason otherwise. Don't bias a view that fails.
bool view_check(const void* view, const MViewLayout& l, std::string* why = nullptr);

// Move the camera off_m metres to its right (negative: left). With convergence_m > 0 the projection is
// shifted so that points at that distance land where they do for the unmoved camera (no disparity: the
// screen plane); 0 = parallel. Every matrix of the layout is updated, nothing else.
// `copy` is the caller's byte copy (l.size) of a view that passed view_check, never the game's own
// object, and must outlive every use the engine makes of it.
void view_bias(void* copy, const MViewLayout& l, double off_m, double convergence_m);

}  // namespace th::stereo_common
