#pragma once
#include <functional>
#include <string>
#include <vector>

#include "stereo_common/view.h"

// Which engine calls make up one game update, in what order and on which threads. The game's hooks
// report them; a reporter thread logs each new order once and a summary every trace.interval_ms, and
// publishes lab_state and the lab verbs `calls` and `view`.
//
// An update's order reads like "a:F[wh](W() E()) b:P(D)": thread a ran F with the world and HUD flags
// set, containing W and E; thread b ran P containing the mark D. "[--]" = both flags clear. A thread
// letter appears where the thread changes; the log says which thread each is.
//
//   trace.enabled      0 | 1, live; everything here returns at once while it is 0 (default)
//   trace.interval_ms  between summary lines in the log (default 5000; at least 1000)
// lab_state is written at most once a second: state `rendering-world`, `rendering-no-world` or
// `not-rendering` (no update in the last second).
namespace th::stereo_common {

void trace_register();  // from features_register
bool trace_active();

// Any thread; a short lock and no file I/O.
void trace_enter(char kind);
void trace_enter(char kind, bool world, bool hud);  // the frame call that carries the render flags
void trace_leave(char kind);
void trace_mark(char kind);
void trace_update_end();  // after the game's Present: what came since the last one is one update
void trace_cut(bool cut);  // the engine's camera-cut flag, once per frame
void trace_view(const void* view, const MViewLayout& l);  // the game's own view (copied, l.size <= 0x400)

// Adds the game's own key=value lines to lab_state and the summary. Called on the reporter thread,
// outside the trace's lock. Register from features_register.
void trace_extra(std::function<void(std::vector<std::string>& kv)> fn);

}  // namespace th::stereo_common
