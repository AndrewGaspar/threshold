#pragma once
#include <cstdint>

namespace aberrant {

// Lab only: where the player is, and moving them (../nav.md). Verbs `where`, `teleport`, `jump` and
// `travel`. Without a lab channel nothing is hooked and no verb exists.
void nav_start();                         // the build is known
void nav_view(const uint8_t* m_view);     // renderer thread: the game's own camera of this update

}  // namespace aberrant
