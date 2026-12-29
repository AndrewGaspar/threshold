#include "features/rsettings.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "core/log.h"
#include "core/module.h"

namespace th {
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

// Replaces the render resolution's two values (spans from find_int), the later one first, so the
// earlier one's offsets stay valid whatever the keys' order.
void set_render(std::string& json, const size_t v[4], const size_t e[4], long w, long h) {
  int last = v[3] > v[2] ? 3 : 2, first = 5 - last;
  json.replace(v[last], e[last] - v[last], std::to_string(last == 3 ? h : w));
  json.replace(v[first], e[first] - v[first], std::to_string(first == 3 ? h : w));
}

// The game has been seen writing a render resolution larger than its output resolution (2.2x on a
// 1920x1080 laptop, 3x on a 5120x1440 desktop; the trigger isn't known). The game then renders that
// size: DLSS refuses it (0xbad00005), VRAM fills (black world, multi-second presents) or system RAM
// does (an OOM kill at ~25 GB). The game's own menu never offers render > output, so a larger one is
// put back to the output size. [game] clamp_render_resolution = 0 leaves it alone.
void clamp_render_resolution(std::string& json) {
  if (ini_bool(L"game", L"clamp_render_resolution") == 0) return;
  size_t v[4], e[4];
  long n[4];
  const char* keys[4] = {"m_iOutputResolutionX", "m_iOutputResolutionY", "m_iRenderResolutionX", "m_iRenderResolutionY"};
  for (int i = 0; i < 4; i++)
    if (!find_int(json, keys[i], v[i], e[i], n[i])) return;
  if (n[0] <= 0 || n[1] <= 0 || (n[2] <= n[0] && n[3] <= n[1])) return;
  char line[256];
  snprintf(line, sizeof line, "renderer.ini: render resolution %ldx%ld is larger than the output %ldx%ld; set to %ldx%ld",
           n[2], n[3], n[0], n[1], n[0], n[1]);
  g_report.push_back(line);
  set_render(json, v, e, n[0], n[1]);
}

// [dlss] render_scale: the DLSS mode, which Control stores only as m_iRenderResolution next to
// m_iOutputResolution (d3d::DLSS::resetDLSSFeature derives the mode from the pair, re/dlss.md 1.3).
// The ratios are NGX's (DLSSOptimalSettingsCallback); Control's menu lists exactly what that callback
// returns (d3d::DLSS::populateListsOfGoodRenderResolutions), so rounding to the nearest pixel, as the
// DLSS DLL does, makes resetDLSSFeature find the mode by an exact match. "game" (or unset/unknown)
// leaves the file's value alone: a choice made in Control's menu survives, and so does the size a
// render_scale of an earlier launch wrote (the game's earlier choice isn't kept anywhere).
//
// In borderless the engine drops the file's pair when its output isn't the monitor's size: the
// GameWindow constructor (coregame+0xab880, static) then sets output and render to the monitor's
// size, so render_scale has no effect on that launch (docs/dlss.md).
struct Scale { const wchar_t* name; double ratio; };
constexpr Scale kScales[] = {
    {L"dlaa", 1.0}, {L"quality", 2.0 / 3.0}, {L"balanced", 0.58}, {L"performance", 0.5}, {L"ultra_performance", 1.0 / 3.0},
};

const Scale* render_scale() {
  std::wstring path = game_dir() + L"\\threshold.ini";
  wchar_t buf[64];
  GetPrivateProfileStringW(L"dlss", L"render_scale", L"", buf, 64, path.c_str());
  std::wstring v(buf);
  v.resize(std::min(v.find_first_of(L";#"), v.size()));  // trailing comment, as core/config reads the file
  while (!v.empty() && (v.back() == L' ' || v.back() == L'\t' || v.back() == L'"')) v.pop_back();
  while (!v.empty() && v.front() == L'"') v.erase(0, 1);
  for (const Scale& s : kScales)
    if (v == s.name) return &s;
  if (!v.empty() && v != L"game")
    g_report.push_back("threshold.ini: [dlss] render_scale is not a known mode; renderer.ini's render resolution left alone");
  return nullptr;
}

void apply_render_scale(std::string& json) {
  const Scale* s = render_scale();
  if (!s) return;
  size_t v[4], e[4];
  long n[4];
  const char* keys[4] = {"m_iOutputResolutionX", "m_iOutputResolutionY", "m_iRenderResolutionX", "m_iRenderResolutionY"};
  for (int i = 0; i < 4; i++)
    if (!find_int(json, keys[i], v[i], e[i], n[i])) {
      g_report.push_back(std::string("renderer.ini: render_scale wanted, but ") + keys[i] + " is missing; left alone");
      return;
    }
  if (n[0] <= 0 || n[1] <= 0) return;
  long w = (long)(n[0] * s->ratio + 0.5), h = (long)(n[1] * s->ratio + 0.5);
  char name[32];
  WideCharToMultiByte(CP_UTF8, 0, s->name, -1, name, sizeof name, nullptr, nullptr);
  size_t qv, qe;
  long q = -1;
  bool dlss_off = find_int(json, "m_eDLSSQuality", qv, qe, q) && q == 0;
  char line[256];
  snprintf(line, sizeof line, "renderer.ini: render_scale %s: render resolution %ldx%ld -> %ldx%ld (output %ldx%ld)%s", name,
           n[2], n[3], w, h, n[0], n[1], dlss_off ? "; m_eDLSSQuality is 0 (DLSS off): left alone" : "");
  g_report.push_back(line);
  if (dlss_off || (w == n[2] && h == n[3])) return;
  set_render(json, v, e, w, h);
}

}  // namespace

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
  if (have) apply_render_scale(json);  // first: it never sets render > output, so the clamp then has nothing to do
  if (have) clamp_render_resolution(json);
  if (have && json != orig && !write_file(path, json)) g_report.push_back("renderer.ini: write FAILED");
}

void rsettings_report() {
  for (auto& l : g_report) TH_LOG("%s", l.c_str());
}

}  // namespace th
