#include "framegen.h"

#include <atomic>
#include <cstring>

#include "core/log.h"
#include "engine.h"

namespace overlap {
namespace {

std::atomic<uint32_t> g_refused{0};

// Every setting reaches the renderer through this function, which copies them, makes the swapchain anew when frame
// generation changed, and sets kFgWanted. The first swapchain is made without any.
void (*o_apply)(void*, const uint8_t*, uint32_t);
void apply_hook(void* ri, const uint8_t* settings, uint32_t flags) {
  alignas(16) uint8_t copy[kSettingsSize];
  if (field<int32_t>(settings, kSetDlssFg) || field<int32_t>(settings, kSetFsrFg)) {
    memcpy(copy, settings, sizeof copy);
    memset(copy + kSetDlssFg, 0, 4), memset(copy + kSetFsrFg, 0, 4);
    settings = copy;
    if (!g_refused++)
      TH_LOG("stereo: frame generation is on in the game's settings, but doesn't work with full side-by-side: it is kept off (for frame "
             "generation, use half side-by-side with 3D off, and restart)");
  }
  o_apply(ri, settings, flags);
}

}  // namespace

// The settings are known before the frame; Streamline's own switch only follows during it.
bool framegen_on(const void* ri) {
  return field<int32_t>(ri, kRiSettings + kSetDlssFg) || field<int32_t>(ri, kRiSettings + kSetFsrFg) || global<int32_t>(rva::kFgWanted) ||
         global<int32_t>(rva::kFgMode);
}

bool framegen_keep_off() {
  return install(rva::kApplySettings, reinterpret_cast<void*>(apply_hook), reinterpret_cast<void**>(&o_apply));
}

uint32_t framegen_refused() { return g_refused; }

}  // namespace overlap
