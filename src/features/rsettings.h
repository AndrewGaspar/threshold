#pragma once
#include <string>

namespace th {

// Edits to the game's renderer.ini (rend::UserRendererSettings, JSON, in the install folder for
// the GOG build) before the renderer reads it. Called from DllMain: our dxgi.dll is a static
// import of d3d_rmdwin10_f.dll, so this runs before the game's code. Plain file I/O only.
//   [game] skip_intro = 1      -> "m_bSkipIntroVideos": true
//   [dlss] legacy_model = 0    -> "m_bDLSSLegacyModel": false (the game's default is true: the
//                                 old CNN model; false selects the transformer model)
//   [dlss] render_scale        -> render_scale.cpp
// Only keys present in the file are changed (the game writes the file on its first run), and an
// unset option leaves the game's value alone.
void rsettings_early();
// Logs what rsettings_early() did (call once the log is open).
void rsettings_report();

// Larger than the game's own menu ever offers (1.5x the output): a size the game wrote by mistake.
bool render_oversized(int w, int h, int out_w, int out_h);

// Helpers for the launch-time edits (safe in DllMain). write_file replaces the file in one step.
bool read_file(const std::wstring& path, std::string& out);
bool write_file(const std::wstring& path, const std::string& data);
bool json_get_int(const std::string& json, const char* key, int& value);  // `"key": <int>`
bool json_set_int(std::string& json, const char* key, int value);         // only the value's characters
void rsettings_note(const std::string& line);                             // a line for rsettings_report

}  // namespace th
