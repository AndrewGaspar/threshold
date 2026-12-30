#pragma once
#include <string>

// Ray tracing with both eyes: the update's one scene build. For development and off: [debug] rays3d in aberrant.ini, which
// the shipped one doesn't have, lifts the refusals it names ("rt", "pt", "rr", by commas: ray tracing, path tracing, Ray
// Reconstruction). Then the second eye skips the engine's work on the scene for the rays and traces what the first one
// built (raytracing.md section 2). RUN ONCE IN THE GAME (LAB.md, r16): the same step, done wrong, hung the graphics card in Control.
namespace aberrant {

struct RaysAllowed {
  bool rt = false, pt = false, rr = false;
};

void rays_register();
void rays_install();      // once both eyes are possible and something is allowed; hooks nothing before
// The histories that aren't in the graph's kept list. Each eye has its own; the renderer's thread only.
void rays_pair_begin();  // before the first eye
void rays_swap();        // before each eye: the other eye's go in
void rays_pair_end();    // after the second
RaysAllowed rays_allowed();  // nothing unless every hook is in; the pair asks once per update
std::string rays_json();

}  // namespace aberrant
