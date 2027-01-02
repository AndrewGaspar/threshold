#pragma once
#include <string>

#include "stereo_common/options.h"
#include "ui_commands.h"

// HUD elements that stand for a place in the world: the icons on evidence, prompts, what is on the map (stereo.ui_markers), the text that
// pops up over a piece of evidence, and the circle of the game's cursor (stereo.ui_circle). They sit at the depth of what they stand for;
// the rest of the page stays on the screen. No list of icons: whatever the page puts right on a place that the game projected
// (places.h, markers_logic.h). The page is painted once; its drawing commands run once for each eye (panels.h), here with the
// elements moved: a draw is cut into runs of triangles, each with a transform of its own. The library's memory is only read.
// STEP3.md, "Markers".
namespace overlap {

void markers_config(const std::string& id, const std::string& value);
void markers_prepare();  // hooks, once; without them the page stays flat

// The renderer's thread. At the start of an update; then, if it has a pair, before the eyes, `o` as closeup_apply left it.
void markers_no_pair();
void markers_pair(const th::stereo_common::Options& o, const void* view, bool cut);

// Around the paint of one of the page's views, `w` x `h`.
void markers_paint_begin(const void* view, int w, int h);
void markers_paint_end();
// Look through a call's commands. True: something in them moves, now or a moment ago, so each eye needs a page of its own.
bool markers_look(void* self, const Commands* buffers, uint32_t n, const Constants* constants, uint32_t m);
// Run them for one eye. `behind`: where the backend keeps the picture behind the page, for this eye.
void markers_run(Execute run, void* self, const Commands* buffers, uint32_t n, const Constants* constants, uint32_t m, bool right, void** behind);

std::string markers_status();

}  // namespace overlap
