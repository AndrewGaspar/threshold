#include "features/rsettings.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/log.h"
#include "core/module.h"
#include "features/render_scale.h"
#include "features/render_size.h"

namespace th {

bool read_file(const std::wstring& path, std::string& out) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz{};
  GetFileSizeEx(h, &sz);
  out.resize((size_t)sz.QuadPart);
  DWORD n = 0;
  bool ok = ReadFile(h, out.data(), (DWORD)out.size(), &n, nullptr) && n == out.size();
  CloseHandle(h);
  return ok;
}

bool write_file(const std::wstring& path, const std::string& data) {
  std::wstring tmp = path + L".threshold.tmp";
  HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return false;
  DWORD n = 0;
  bool ok = WriteFile(h, data.data(), (DWORD)data.size(), &n, nullptr) && n == data.size();
  CloseHandle(h);
  ok = ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
  if (!ok) DeleteFileW(tmp.c_str());  // e.g. a read-only renderer.ini: it stays as it was
  return ok;
}

namespace {

std::vector<std::string> g_report;

// -1 unset, else 0/1, from threshold.ini (the config system isn't up yet in DllMain).
int ini_bool(const wchar_t* section, const wchar_t* key) {
  std::wstring path = game_dir() + L"\\threshold.ini";
  wchar_t buf[32];
  GetPrivateProfileStringW(section, key, L"", buf, 32, path.c_str());
  std::wstring v(buf);
  while (!v.empty() && (v.back() == L' ' || v.back() == L'\t')) v.pop_back();
  if (v.empty()) return -1;
  return (v == L"1" || v == L"true" || v == L"on" || v == L"yes") ? 1 : 0;
}

// Sets `"key": <bool>` in the JSON text; returns false if the key isn't there.
bool set_bool(std::string& json, const char* key, bool value, std::string& was) {
  std::string k = std::string("\"") + key + "\"";
  size_t p = json.find(k);
  if (p == std::string::npos) return false;
  size_t colon = json.find(':', p + k.size());
  if (colon == std::string::npos) return false;
  size_t v = json.find_first_not_of(" \t", colon + 1);
  size_t e = json.find_first_of(",\r\n}", v);
  if (v == std::string::npos || e == std::string::npos) return false;
  was = json.substr(v, e - v);
  json.replace(v, e - v, value ? "true" : "false");
  return true;
}

// `"key": <int>`: the value's span in the JSON text, or false if the key isn't there.
bool find_int(const std::string& json, const char* key, size_t& v, size_t& e, long& value) {
  std::string k = std::string("\"") + key + "\"";
  size_t p = json.find(k);
  if (p == std::string::npos) return false;
  size_t colon = json.find(':', p + k.size());
  if (colon == std::string::npos) return false;
  v = json.find_first_not_of(" \t", colon + 1);
  if (v == std::string::npos) return false;
  e = json.find_first_of(",\r\n}", v);
  if (e == std::string::npos) return false;
  char* end = nullptr;
  std::string s = json.substr(v, e - v);
  value = strtol(s.c_str(), &end, 10);
  return end && end != s.c_str();
}

// The game has been seen writing a render resolution larger than its output resolution (2.2x on a
// 1920x1080 laptop, 3x on a 5120x1440 desktop; the trigger isn't known). The game then renders that
// size: DLSS refuses it (0xbad00005), VRAM fills (black world, multi-second presents) or system RAM
// does (an OOM kill at ~25 GB). It also keeps the size of another display. The menu's own supersampling sizes
// stay (render_size.h), anything else above the output is put back to the output size. [game] clamp_render_resolution = 0 leaves it alone.
void clamp_render_resolution(std::string& json) {
  if (ini_bool(L"game", L"clamp_render_resolution") == 0) return;
  size_t v[4], e[4];
  long n[4];
  const char* keys[4] = {"m_iOutputResolutionX", "m_iOutputResolutionY", "m_iRenderResolutionX", "m_iRenderResolutionY"};
  for (int i = 0; i < 4; i++)
    if (!find_int(json, keys[i], v[i], e[i], n[i])) return;
  int post = -1;
  json_get_int(json, "m_ePostProcessQuality", post);
  if (n[0] <= 0 || n[1] <= 0 || render_size_allowed((int)n[2], (int)n[3], (int)n[0], (int)n[1], post)) return;
  char line[256];
  snprintf(line, sizeof line, "renderer.ini: render resolution %ldx%ld is above the output %ldx%ld and not a size the menu offers; set to %ldx%ld",
           n[2], n[3], n[0], n[1], n[0], n[1]);
  g_report.push_back(line);
  json_set_int(json, keys[2], (int)n[0]);
  json_set_int(json, keys[3], (int)n[1]);
}

}  // namespace

bool json_get_int(const std::string& json, const char* key, int& value) {
  size_t v, e;
  long n;
  if (!find_int(json, key, v, e, n)) return false;
  value = (int)n;
  return true;
}

bool json_set_int(std::string& json, const char* key, int value) {
  size_t v, e;
  long n;
  if (!find_int(json, key, v, e, n)) return false;
  json.replace(v, e - v, std::to_string(value));
  return true;
}

void rsettings_note(const std::string& line) { g_report.push_back(line); }

void rsettings_early() {
  struct Want { const wchar_t* section; const wchar_t* key; const char* json; bool invert; };
  const Want wants[] = {
      {L"game", L"skip_intro", "m_bSkipIntroVideos", false},
      {L"dlss", L"legacy_model", "m_bDLSSLegacyModel", false},
  };
  std::wstring path = game_dir() + L"\\renderer.ini";
  std::string json;
  bool have = read_file(path, json);
  std::string orig = json;
  char line[256];
  for (const Want& w : wants) {
    int v = ini_bool(w.section, w.key);
    if (v < 0) continue;
    std::string was;
    if (!have) {
      snprintf(line, sizeof line, "renderer.ini: %s wanted %s, but the file doesn't exist yet (the game writes it on its first run)",
               w.json, v ? "true" : "false");
    } else if (set_bool(json, w.json, v != 0, was)) {
      snprintf(line, sizeof line, "renderer.ini: %s %s -> %s", w.json, was.c_str(), v ? "true" : "false");
    } else {
      snprintf(line, sizeof line, "renderer.ini: %s not found, left alone", w.json);
    }
    g_report.push_back(line);
  }
  if (have) render_scale_early(json);  // [dlss] render_scale; before the clamp, as it never sets render > output
  if (have) clamp_render_resolution(json);
  if (have && json != orig && !write_file(path, json)) {
    g_report.push_back("renderer.ini: write FAILED");
    render_scale_early_undo();
  }
}

void rsettings_report() {
  for (auto& l : g_report) TH_LOG("%s", l.c_str());
}

}  // namespace th
