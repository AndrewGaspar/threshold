#pragma once
#include <string>

// Which of the game's settings rule out two renders of an update. test/on3d_test.cpp runs it with a real run's settings.
namespace overlap {

// Empty: none does. Otherwise the reason, with everything it read.
std::string settings_refusal(const void* ri, char stage);
// What it reads, for the log: "path tracing 0 (setting 0), ...".
std::string settings_read(const void* ri);

}  // namespace overlap
