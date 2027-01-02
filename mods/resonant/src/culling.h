#pragma once
#include <cstdint>
#include <string>

// What the engine leaves out because something nearer hides it. Its test on the graphics card (meshes, particles,
// terrain) works out where a thing is in the depth picture from the projection's two scales alone, and forgets the
// sideways shift that puts the screen plane at a distance: with an eye's camera it looks a few pixels to the side, and
// small patches of an object next to its own nearer parts went missing. feasibility.md section 19.
//   debug.culling = 1  the test gets the same camera with the shift where it does look (default)
//                   2  the particles' test too (not tried in the game)
//                   3  no such test for meshes: what the second eye has anyway
//                   0  as the game has it
namespace aberrant {

void culling_register();  // config
void culling_install();   // queue the hooks (between hook_batch_begin and hook_batch_end); without them it is 0

// Around one render: `moved` = with a camera of ours. Without one nothing changes.
class CullingRender {
 public:
  explicit CullingRender(bool moved);
  ~CullingRender();
  CullingRender(const CullingRender&) = delete;
};

std::string culling_json();

}  // namespace aberrant
