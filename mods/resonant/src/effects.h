#pragma once
#include <cstdint>
#include <string>
#include <vector>

// The effect commands an update queued (GfxGraph effects, particle draws), for the second eye's render.
// The first render empties the lists; again() fills them as they were. With effects_once it leaves the simulation steps
// out, which would play effects at their own speed, but the game's picture passes through such steps too: both
// halves then show the first eye (feasibility.md section 14). Off until those are told apart.
namespace aberrant {

struct EngineList {
  void* list;
  uint32_t count, capacity;
};
static_assert(sizeof(EngineList) == 16);

// The commands live as long as the frame's memory. The batch at +0x58 of the engine (particles into
// textures) is once per update by design.
class Effects {
 public:
  explicit Effects(void* renderer);  // before the first eye
  void again(bool batch) const;      // after it; batch: the one at +0x58 too (only to look for a fault, [debug] fx_batch)

 private:
  uint8_t* particle(uint32_t i) const { return static_cast<uint8_t**>(lists_[2].list)[i]; }
  uint8_t* engine_ = nullptr;
  EngineList lists_[3]{}, batch_{};
  std::vector<uint8_t*> commands_;    // of the first list
  std::vector<uint32_t> particles_;   // counts the first call adds to
};

void effects_register();  // config: stereo.effects_once
std::string effects_json();

}  // namespace aberrant
