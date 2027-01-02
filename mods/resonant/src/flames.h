#pragma once
#include <cstdint>
#include <string>
#include <vector>

// The Hiss' flames: a fluid that the game keeps on the screen and moves one step per render (feasibility.md section 20).
//   stereo.hiss_once = 0  each eye has its own, and the two drift apart (default, until the other has been seen in the game)
//                      1  one for both: the second eye leaves the steps out and gets the first one's picture, every place of it
//                         moved by the depth the fluid carries there. Needs feedback 1 or 2
namespace aberrant {

void flames_register();  // config
void flames_install();   // looks whether the functions are where they should be, hooks one; else it stays off

// The renderer's thread. begin: after feedback_begin, with the same numbers and the game's view.
void flames_begin(void* renderer, const uint8_t* view, const double shift[2], double convergence_m);
void flames_leave_out(std::vector<uint8_t*>& commands);  // of the second eye's: the steps
void flames_presented();                                 // after the engine's present

std::string flames_json();

}  // namespace aberrant
