#pragma once
#include <string>

// Ray tracing, path tracing and Ray Reconstruction with both eyes: stereo.ray_tracing, off by default. Off: 3D is refused
// while the game has any of them on, and nothing here is hooked. On: the second eye skips the engine's work on the scene for
// the rays and traces what the first one built (raytracing.md section 2). Done wrong, that step hung the graphics card in
// Control; done this way it ran clean here (LAB.md, r16: 16 minutes of path tracing, mostly standing still).
namespace aberrant {

bool rays_wanted();       // the option
bool rays_allowed();      // it is on and every hook is in; the pair asks once per update
void rays_install();      // once both eyes are possible and the option is on; hooks nothing before
// The histories that aren't in the graph's kept list. Each eye has its own; the renderer's thread only.
void rays_pair_begin();  // before the first eye
void rays_swap();        // before each eye: the other eye's go in
void rays_pair_end();    // after the second
std::string rays_json();

}  // namespace aberrant
