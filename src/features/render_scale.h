#pragma once
#include <string>

namespace th {

// [dlss] render_scale: the DLSS mode, which Control stores only as its render resolution next to the
// output resolution (docs/dlss.md "DLSS mode", re/dlss.md 1.3 and 5.1).
//  - At launch (DllMain): the size goes into the renderer.ini text before the game reads it.
//  - In the game: on an option change, or when the engine changed its output size, the size is set
//    through the game's own coregame::GameWindow::setUserRendererSettings, on the game thread.
//  - A choice made in Control's menu wins until the option or the output size changes, launches included.
//  - Back on "game", the player's own last choice returns (threshold-render-scale.ini keeps it).
// With "game" nothing is hooked or changed (a leftover record is put back once, at launch).
void render_scale_early(std::string& renderer_json);  // plain file I/O only
void render_scale_early_undo();                        // the edited renderer.ini could not be written
void render_scale_register();
void render_scale_start();

}  // namespace th
