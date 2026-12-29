#pragma once
#include <cstdint>
#include <string>

// Lens flares and their occlusion queries, the same in both eyes of a pair (feasibility.md section 14).
namespace aberrant {

bool flares_ok();        // the functions are what we expect
bool flares_install();   // queue the hooks (between hook_batch_begin and hook_batch_end)
void flares_begin();     // before the first eye of a pair
std::string flares_json();

}  // namespace aberrant
