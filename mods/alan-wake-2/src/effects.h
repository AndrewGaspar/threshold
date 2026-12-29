#pragma once
// What a world render uses up of an update's effects, given again to the second eye's render. Without it
// distortion, glow and particles are in the first eye only. Why: STEP3.md, "Effects that only the first render draws".
#include <cstdint>
#include <string>
#include <vector>

namespace overlap {

struct EngineList {
  void* list;
  uint32_t count, capacity;
};
static_assert(sizeof(EngineList) == 16);

// The effect engine's command lists. again() fills them as they were, without the simulation steps: run twice, an
// effect would play at double speed. The commands themselves live on for some frames.
class Effects {
 public:
  explicit Effects(uint8_t* engine);  // before the first render; null = there is none
  void again(bool steps_too) const;   // after it, its jobs finished

 private:
  uint8_t* particle(uint32_t i) const { return static_cast<uint8_t**>(lists_[2].list)[i]; }
  uint8_t* engine_ = nullptr;
  EngineList lists_[3]{};
  std::vector<uint8_t*> commands_;   // of the first list
  std::vector<uint32_t> particles_;  // counts that the recording adds to
};

bool effects_prepare();  // find the function again() needs; false = again() does nothing

// Lens flares and their occlusion queries. The recording may run on another thread and, for the second render, after
// the world render's return: the call stays set until the end of the frame.
bool flares_prepare();       // install the hooks
void flares_call(int call);  // 1 or 2: this render of a pair comes next; 0: no pair

// Videos on screens in the world take their step inside the render. Those that count the time themselves would play at
// double speed: only the first render of an update steps them. False = the hook isn't possible.
bool videos_prepare();

std::string effects_status();

}  // namespace overlap
