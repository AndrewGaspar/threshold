#include "refusal.h"

#include <cstdio>

#include "engine.h"
#include "fg.h"
#include "framegen.h"

namespace overlap {

std::string settings_read(const void* ri) {
  auto set = [&](size_t off) { return field<int32_t>(ri, kRiSettings + off); };
  char b[320];
  snprintf(b, sizeof b,
           "path tracing %u (setting %d), ray tracing %u, Ray Reconstruction %u (setting %u), upscaler %d (setting %d, 2 = DLSS), "
           "frame generation: DLSS setting %d, wanted %d, running %d, FSR setting %d; HDR %d",
           global<uint8_t>(rva::kPathTracing), set(kSetPathTracing), global<uint8_t>(rva::kRtScene), global<uint8_t>(rva::kRayRecon),
           field<uint8_t>(ri, kRiSettings + kSetRayRecon), global<int32_t>(rva::kAaMode), set(kSetUpscaler), set(kSetDlssFg),
           global<int32_t>(rva::kFgWanted), global<int32_t>(rva::kFgMode), set(kSetFsrFg), set(kSetHdr));
  return b;
}

std::string settings_refusal(const void* ri, char stage) {
  const std::string now = " [" + settings_read(ri) + "]";
  const char* why = nullptr;
  if (global<uint8_t>(rva::kPathTracing)) why = "path tracing is on: turn it off";
  else if (global<uint8_t>(rva::kRtScene)) why = "ray tracing is on: turn it off";
  else if (global<uint8_t>(rva::kRayRecon)) why = "Ray Reconstruction is on: turn it off";
  else if (std::string fg = framegen_on(ri) ? fg_refusal(ri, stage) : ""; !fg.empty()) return "frame generation is on: " + fg + now;
  else if (stage >= 'b' && global<int32_t>(rva::kAaMode) != 2) why = "the upscaler isn't DLSS: choose it";
  if (!why) return {};
  return why + std::string(" in the game's display settings") + now;
}

}  // namespace overlap
