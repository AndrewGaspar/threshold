#pragma once
// Lab only: `quiver lab call <i> profile SECONDS`: where an update's time goes, for finding out what the second render costs.
//  - The parts of an update are timed on the renderer's thread by the hooks (ProfPart); each part's time is its own, without what is inside it.
//  - A sampler thread stops the renderer's thread about once a millisecond, copies its registers and stack, lets it go on, and only then
//    walks the copy (unwind.h): a tree of functions per part, and how much of each is waiting. Now and then it does the same with another thread.
//  - Each thread's processor time, user and kernel, from the system.
// Nothing runs and nothing is stopped until it is asked for; then a ProfPart costs one load.
#include <windows.h>

#include <atomic>
#include <string>

namespace overlap {

enum class Part : int { outside, frame, mono, pair, first, second, hud, end, present, count };

bool prof_start(unsigned seconds, std::wstring file);  // any thread; false: busy, or 0 or over 60 seconds
std::string prof_status();                             // "never", "busy", or what the last one came to

extern std::atomic<bool> g_prof_on;

class ProfPart {
 public:
  explicit ProfPart(Part p) : in_(g_prof_on.load(std::memory_order_relaxed) && enter(p)) {}
  ~ProfPart() { if (in_) leave(); }
  ProfPart(const ProfPart&) = delete;
  ProfPart& operator=(const ProfPart&) = delete;

 private:
  bool enter(Part p);
  void leave();
  int before_ = 0;
  const void* top_ = nullptr;
  unsigned run_ = 0;
  bool in_;
};

}  // namespace overlap
