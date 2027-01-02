#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Pictures that an effect graph keeps from one render to the next and draws into the next one: the "infinite hallway"
// and the bosses' gates, the travel doors, trails, the Hiss' smears. The graph has one of each, so with two renders per
// update every eye found the other eye's picture there. feasibility.md section 18.
//   stereo.feedback = 0  as the game has it: one for both eyes
//                     1  one per eye
//                     2  and the hallway's copies recede to infinity (their picture is moved by the eye's offset there)
// 2 is the default, looked at in the game's hallway and in the Gap. The travel doors, trails and the Hiss (1 and 2 treat them
// alike) weren't.
//   debug.hiss_mask = 0  the pattern by which the Hiss' flames dissolve lies on the screen, as the game has it
//                     N  it lies N metres away (needs feedback 1 or 2). Not yet run in the game. Section 20.
namespace aberrant {

struct Texture;

void feedback_register();  // config
void feedback_install();   // looks whether the functions are where they should be; else it stays off

// All on the renderer's thread. begin: before the first eye, with each eye's shift of infinitely far things, in widths
// of the picture (right is positive). swap: before the second eye and after it. idle: no pair in this update.
void feedback_begin(void* renderer, const double shift[2], double convergence_m);
void feedback_swap();
void feedback_idle();
void feedback_presented();  // after the engine's present: everything is on its queue, the next update hasn't begun

// For flames.cpp. Before the swap: the second eye's texture of an entry; after it, the first eye's. Null: one for both.
Texture* feedback_second(uint32_t handle);
// After begin: these of the second eye's are out of date. This update uses the first eye's; from the next one on there are fresh copies.
void feedback_forget(const std::vector<uint32_t>& handles);

std::string feedback_json();

}  // namespace aberrant
