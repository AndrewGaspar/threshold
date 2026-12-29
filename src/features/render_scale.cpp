#include "features/render_scale.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "core/config.h"
#include "core/hook.h"
#include "core/lab.h"
#include "core/log.h"
#include "core/module.h"
#include "core/quiver.h"
#include "features/dlss.h"
#include "features/render_size.h"
#include "features/rsettings.h"

namespace th {
namespace {

// ---- the modes -----------------------------------------------------------------------------------
// The ratios are NGX's (DLSSOptimalSettingsCallback); Control's menu lists exactly what that callback
// returns (d3d::DLSS::populateListsOfGoodRenderResolutions), so rounding to the nearest pixel, as the
// DLSS DLL does, makes resetDLSSFeature find the mode by an exact match.
struct Mode { const char* name; double ratio; };
constexpr Mode kModes[] = {
    {"game", 0}, {"dlaa", 1.0}, {"quality", 2.0 / 3.0}, {"balanced", 0.58}, {"performance", 0.5}, {"ultra_performance", 1.0 / 3.0},
};
constexpr int kGame = 0;

// Index into kModes; unset is "game"; -1 = not a mode.
int mode_of(const std::string& v) {
  if (v.empty()) return kGame;
  for (int i = 0; i < int(std::size(kModes)); i++)
    if (v == kModes[i].name) return i;
  return -1;
}

struct Size {
  int w = 0, h = 0;
  bool operator==(const Size&) const = default;
  bool ok() const { return w >= 64 && h >= 64 && w <= 32768 && h <= 32768; }
};
int scaled(int v, double r) { return std::max(1, int(v * r + 0.5)); }
Size target(int mode, Size out) { return {scaled(out.w, kModes[mode].ratio), scaled(out.h, kModes[mode].ratio)}; }

// ---- the record (threshold-render-scale.ini, next to renderer.ini) -------------------------------
// Exists while a mode is in force: what Threshold last set, and the player's own choice before it.
struct Pair {
  Size ren, out;
  bool operator==(const Pair&) const = default;
};
struct Record {
  bool have = false;
  int mode = kGame;
  Pair set;   // what Threshold last set, and for which output size
  Pair user;  // the render size the game had when Threshold replaced it
};

std::wstring record_path() { return game_dir() + L"\\threshold-render-scale.ini"; }

Record record_load() {
  Record r;
  std::string s;
  char name[32] = "";
  if (!read_file(record_path(), s)) return r;
  size_t p = s.find("mode=");
  if (p == std::string::npos) return r;
  if (sscanf(s.c_str() + p, "mode=%31[a-z_] set=%dx%d@%dx%d user=%dx%d@%dx%d", name, &r.set.ren.w, &r.set.ren.h, &r.set.out.w,
             &r.set.out.h, &r.user.ren.w, &r.user.ren.h, &r.user.out.w, &r.user.out.h) != 9)
    return Record{};
  r.mode = mode_of(name);
  r.have = r.mode > kGame && r.set.ren.ok() && r.set.out.ok() && r.user.ren.ok() && r.user.out.ok();
  return r.have ? r : Record{};
}

bool record_save(const Record& r) {
  char b[512];
  snprintf(b, sizeof b,
           "; Threshold: what [dlss] render_scale set, and the player's own render size (render@output) to put back\r\n"
           "; when it returns to game. Deleted then.\r\n"
           "mode=%s\r\nset=%dx%d@%dx%d\r\nuser=%dx%d@%dx%d\r\n",
           kModes[r.mode].name, r.set.ren.w, r.set.ren.h, r.set.out.w, r.set.out.h, r.user.ren.w, r.user.ren.h, r.user.out.w,
           r.user.out.h);
  return write_file(record_path(), b);
}

// The player's own size for `out`: exact for the output it was chosen at, else the same mode or ratio, at most
// the output. A size that was no choice at its own output (render_size.h) becomes the output's.
Size restored(const Record& r, Size out, int post_quality) {
  const Size s = r.user.ren, was = r.user.out;
  if (!render_size_allowed(s.w, s.h, was.w, was.h, post_quality)) return out;
  if (was == out) return s;
  for (int m = kGame + 1; m < int(std::size(kModes)); m++)
    if (target(m, was) == s) return target(m, out);
  return {std::min(scaled(out.w, double(s.w) / was.w), out.w), std::min(scaled(out.h, double(s.h) / was.h), out.h)};
}

// ---- the decision, shared by the launch and the live path ----------------------------------------
enum class Act { none, set, restore };
struct Decision {
  Act act = Act::none;
  Size size;
  const char* why = "";
};

// `changed`: the option was changed in the running game. The record is updated here; the caller sets the
// size and stores the record. `before` is the render size the player had: the current one, unless the
// engine has just changed it along with the output.
Decision decide(int mode, bool changed, Pair now, Pair before, int post_quality, Record& r) {
  const bool new_out = r.have && !(r.set.out == now.out);
  // The player's own choice stands where Threshold set another size for the same output.
  const bool own = r.have && before.out == r.set.out && !(before.ren == r.set.ren);
  if (mode == kGame) {
    if (!r.have) return {};
    Decision d;
    if (!own || new_out) {
      if (own) r.user = before;
      d = {Act::restore, restored(r, now.out, post_quality), "back on game"};
    }
    r = Record{};
    return d;
  }
  if (!r.have || own) r.user = before;  // kept even when nothing is set: the output may change next
  const bool new_mode = changed || !r.have || r.mode != mode;
  if (!new_mode && !new_out) return {};
  r.have = true;
  r.mode = mode;
  r.set = {target(mode, now.out), now.out};
  return {Act::set, r.set.ren, new_mode ? "option" : "new output size"};
}

// ---- live ----------------------------------------------------------------------------------------
constexpr wchar_t kCoregame[] = L"coregame_rmdwin10_f.dll";
// rend::UserRendererSettings, 0xb0 bytes (re/dlss.md 5).
constexpr size_t kSettingsBytes = 0xb0, kDlssQuality = 0x58, kPostQuality = 0x68, kOutput = 0x70, kRender = 0x78;
struct alignas(16) Settings {
  uint8_t b[0x100] = {};  // more than the engine copies
  int i(size_t off) const { int v; memcpy(&v, b + off, 4); return v; }
  Size size(size_t off) const { return {i(off), i(off + 4)}; }
  void set(size_t off, Size s) { memcpy(b + off, &s.w, 4); memcpy(b + off + 4, &s.h, 4); }
};
static_assert(kRender + 8 <= kSettingsBytes);

using Get_t = void*(__fastcall*)(void* win, void* out);
using Set_t = void(__fastcall*)(void* win, const void* settings, int match_closest);
using NeedsSync_t = bool(__fastcall*)(void* win);
using Dispatch_t = void(__fastcall*)(void* win);
Get_t g_get;
Set_t g_set;
NeedsSync_t g_needs_sync;
Dispatch_t o_dispatch;

std::mutex g_install_mu;
bool g_started = false, g_tried = false;
std::atomic<bool> g_hooked{false}, g_dead{false};
std::atomic<int> g_mode{kGame};
std::atomic<unsigned> g_mode_gen{0};

constexpr ULONGLONG kSettleMs = 500;       // an output size must hold this long (a dragged window)
constexpr int kMaxAuto = 5;                // engine-driven sets within kAutoWindowMs before giving up
constexpr ULONGLONG kAutoWindowMs = 30000;

// Game thread only (the hook), but for the lab verb's copy under g_view_mu.
struct Live {
  bool init = false;
  unsigned gen = 0;
  bool pending_change = false;
  Record rec;
  Pair seen;    // last settled state
  Size moving;  // an output size not settled yet
  ULONGLONG moving_since = 0;
  int autos = 0;
  ULONGLONG autos_since = 0;
  unsigned gave_up_gen = ~0u;
  bool said_off = false;
};
Live g_l;
std::mutex g_view_mu;
struct View { Pair now; int quality = -1; Record rec; unsigned sets = 0; } g_view;

void tick(void* win) {
  if (g_needs_sync(win)) return;  // first run: the engine is about to fill in its defaults
  const unsigned gen = g_mode_gen.load();
  const int mode = g_mode.load();
  Live& l = g_l;
  if (!l.init) {
    l.init = true;
    l.rec = record_load();
  }
  if (gen != l.gen) {
    l.gen = gen;
    l.pending_change = true;
    l.said_off = false;
  }
  if (mode == kGame && !l.rec.have) {
    l.pending_change = false;
    return;
  }
  Settings s;
  g_get(win, &s);
  const Pair now{s.size(kRender), s.size(kOutput)};
  const int quality = s.i(kDlssQuality);
  if (!now.out.ok() || !now.ren.ok() || quality < 0 || quality > 2) {
    if (now.out.w == 0 || now.out.h == 0) return;  // minimised or not sized yet
    TH_LOG("render_scale: implausible settings (render %dx%d, output %dx%d, m_eDLSSQuality %d): live changes disabled",
           now.ren.w, now.ren.h, now.out.w, now.out.h, quality);
    g_dead = true;
    return;
  }
  {
    std::lock_guard lk(g_view_mu);
    g_view.now = now, g_view.quality = quality, g_view.rec = l.rec;
  }
  if (!l.seen.out.ok()) l.seen = l.rec.have ? l.rec.set : now;  // since the launch path's pair
  const ULONGLONG t = GetTickCount64();
  if (!(now.out == l.seen.out)) {
    if (!(now.out == l.moving)) l.moving = now.out, l.moving_since = t;
    if (t - l.moving_since < kSettleMs) return;
  } else {
    l.moving = {};
    l.seen.ren = now.ren;
  }
  const bool out_changed = !(now.out == l.seen.out) || (l.rec.have && !(l.rec.set.out == now.out));
  if (!l.pending_change && !out_changed) return;
  if (mode != kGame && quality == 0) {  // plain upscaling otherwise; waits for DLSS
    if (!l.said_off) TH_LOG("render_scale: %s waits: the game's DLSS is off", kModes[mode].name);
    l.said_off = true;
    return;
  }
  if (!l.pending_change) {
    if (l.gave_up_gen == gen) { l.seen = now; return; }
    if (t - l.autos_since > kAutoWindowMs) l.autos_since = t, l.autos = 0;
    if (++l.autos > kMaxAuto) {
      TH_LOG("render_scale: the output size keeps changing (now %dx%d): left to the game until the option changes", now.out.w, now.out.h);
      l.gave_up_gen = gen;
      l.seen = now;
      return;
    }
  }
  const Record was = l.rec;
  const Pair before = l.seen.out == now.out ? now : l.seen;
  const Decision d = decide(mode, l.pending_change && !(was.have && was.mode == mode), now, before, s.i(kPostQuality), l.rec);
  l.pending_change = false;
  l.seen = now;
  if (l.rec.have && !record_save(l.rec))  // before the change, so a crash can't lose the player's size
    TH_LOG("render_scale: can't write threshold-render-scale.ini: going back to game after a restart won't restore %dx%d",
           l.rec.user.ren.w, l.rec.user.ren.h);
  if (d.act != Act::none && !(d.size == now.ren)) {
    s.set(kRender, d.size);
    g_set(win, &s, 0);  // as the Graphics menu does (UIGraphicsOptionsModel::updateModel)
    Settings after;
    g_get(win, &after);
    const Pair got{after.size(kRender), after.size(kOutput)};
    TH_LOG("render_scale: %s (%s): render %dx%d -> %dx%d, output %dx%d%s", kModes[mode].name, d.why, now.ren.w, now.ren.h,
           got.ren.w, got.ren.h, got.out.w, got.out.h, got.ren == d.size && got.out == now.out ? "" : " (the game changed it)");
    l.seen = got;
    dlss_reused(got.ren.w, got.ren.h, got.out.w, got.out.h);
    std::lock_guard lk(g_view_mu);
    g_view.sets++;
    g_view.now = got;
  } else if (d.act != Act::none) {
    TH_LOG("render_scale: %s (%s): render is %dx%d already, output %dx%d", kModes[mode].name, d.why, now.ren.w, now.ren.h,
           now.out.w, now.out.h);
  } else if (mode == kGame) {
    TH_LOG("render_scale: game: the size chosen in Control's menu stays, %dx%d", now.ren.w, now.ren.h);
  }
  if (!l.rec.have) DeleteFileW(record_path().c_str());  // after the change, for the same reason
  std::lock_guard lk(g_view_mu);
  g_view.rec = l.rec;
}

void __fastcall hk_dispatch(void* win) {
  if (win && !g_dead.load()) tick(win);
  o_dispatch(win);  // pushes the new settings to the renderer in this same frame
}

// The engine functions a live change needs; false when one isn't as expected.
void* g_dispatch = nullptr;
bool resolve() {
  struct Fn { const char* name; const char* sig; void* p; } f[] = {
      {"?getUserRendererSettings@GameWindow@coregame@@QEAA?AUUserRendererSettings@rend@@XZ",
       "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 57 48 83 ec 20 48 8b fa 48 8b e9 ff 15 ?? ?? ?? ?? 8b f0 39 85 40 01 00 00", nullptr},
      {"?setUserRendererSettings@GameWindow@coregame@@QEAAXAEBUUserRendererSettings@rend@@W4MatchClosestResolution@12@@Z",
       "44 89 44 24 18 55 53 56 57 41 54 41 55 41 56 41 57 48 8d 6c 24 e1 48 81 ec 88 00 00 00 48 c7 45 ef fe ff ff ff 48 8b f2 48 8b f9",
       nullptr},
      {"?needsSyncRenderSettingsToHardware@GameWindow@coregame@@QEBA_NXZ", "0f b6 81 2e 01 00 00 c3", nullptr},
      {"?dispatchPreRenderingBeginCalls@GameWindow@coregame@@QEAAXXZ",
       "40 53 48 83 ec 20 0f b6 81 49 01 00 00 48 8b d9 84 c0 74 05 e8 ?? ?? ?? ?? 0f b6 83 48 01 00 00", nullptr},
  };
  for (Fn& x : f) {
    x.p = module_export(kCoregame, x.name, "render_scale");
    if (x.p && sig_match(x.p, x.sig)) continue;
    if (x.p) TH_LOG("render_scale: signature mismatch at %s", x.name);
    TH_LOG("render_scale: live changes disabled: the option applies at launch only");
    return false;
  }
  g_get = (Get_t)f[0].p;
  g_set = (Set_t)f[1].p;
  g_needs_sync = (NeedsSync_t)f[2].p;
  g_dispatch = f[3].p;
  return true;
}

// Hooked the first time a mode is chosen, so "game" costs nothing.
void install() {
  std::lock_guard lk(g_install_mu);
  if (!g_started || g_tried || !g_dispatch || g_mode.load() == kGame) return;
  g_tried = true;
  g_hooked = hook_fn(g_dispatch, (void*)hk_dispatch, (void**)&o_dispatch, "GameWindow::dispatchPreRenderingBeginCalls");
}

// The record as it was before render_scale_early changed it.
std::string g_early_was;
bool g_early_touched = false;

std::string pair_json(const Pair& p) {
  char b[96];
  snprintf(b, sizeof b, "\"%dx%d -> %dx%d\"", p.ren.w, p.ren.h, p.out.w, p.out.h);
  return b;
}

}  // namespace

void render_scale_early_undo() {
  if (!g_early_touched) return;
  if (g_early_was.empty()) DeleteFileW(record_path().c_str());
  else write_file(record_path(), g_early_was);
}

void render_scale_early(std::string& json) {
  std::wstring path = game_dir() + L"\\threshold.ini";
  wchar_t buf[64];
  GetPrivateProfileStringW(L"dlss", L"render_scale", L"", buf, 64, path.c_str());
  std::string v;
  for (const wchar_t* p = buf; *p && *p != L';' && *p != L'#'; p++)  // trailing comments: as core/config reads it
    if (*p != L' ' && *p != L'\t' && *p != L'"') v += *p < 128 ? char(*p) : '?';
  const int mode = mode_of(v);
  if (mode < 0) {
    rsettings_note("threshold.ini: [dlss] render_scale = " + v + " is not a mode; renderer.ini's render resolution left alone");
    return;
  }
  Record r = record_load();
  if (mode == kGame && !r.have) return;
  Pair now;
  int quality = -1;
  if (!json_get_int(json, "m_iOutputResolutionX", now.out.w) || !json_get_int(json, "m_iOutputResolutionY", now.out.h) ||
      !json_get_int(json, "m_iRenderResolutionX", now.ren.w) || !json_get_int(json, "m_iRenderResolutionY", now.ren.h) ||
      !now.out.ok() || !now.ren.ok()) {
    rsettings_note("renderer.ini: render_scale: no usable output and render resolution in it; left alone");
    return;
  }
  if (mode != kGame && json_get_int(json, "m_eDLSSQuality", quality) && quality == 0) {
    rsettings_note("renderer.ini: render_scale: m_eDLSSQuality is 0 (DLSS off): left alone");
    return;
  }
  read_file(record_path(), g_early_was);
  g_early_touched = true;
  const Pair user = r.user;
  int post = -1;
  json_get_int(json, "m_ePostProcessQuality", post);
  const Decision d = decide(mode, false, now, now, post, r);
  if (r.have && (d.act != Act::none || !(r.user == user)) && !record_save(r))
    rsettings_note("render_scale: can't write threshold-render-scale.ini: going back to game won't restore the earlier size");
  if (!r.have) DeleteFileW(record_path().c_str());
  char line[256];
  if (d.act == Act::none) {
    snprintf(line, sizeof line, "renderer.ini: render_scale %s: render resolution %dx%d kept (output %dx%d)", kModes[mode].name,
             now.ren.w, now.ren.h, now.out.w, now.out.h);
  } else {
    json_set_int(json, "m_iRenderResolutionX", d.size.w);
    json_set_int(json, "m_iRenderResolutionY", d.size.h);
    snprintf(line, sizeof line, "renderer.ini: render_scale %s (%s): render resolution %dx%d -> %dx%d (output %dx%d)",
             kModes[mode].name, d.why, now.ren.w, now.ren.h, d.size.w, d.size.h, now.out.w, now.out.h);
  }
  rsettings_note(line);
}

void render_scale_register() {
  cfg_listen("dlss.render_scale", [](const std::string&, const std::string& v) {
    const int m = mode_of(v);
    if (m < 0) {
      TH_LOG("render_scale: \"%s\" is not a mode: ignored", v.c_str());
      return;
    }
    if (g_mode.exchange(m) != m) g_mode_gen++;
    install();
  });
  if (!lab_active()) return;
  lab_verb("render_scale", [](const std::vector<std::string>&, bool&) -> std::string {
    std::lock_guard lk(g_view_mu);
    char b[512];
    snprintf(b, sizeof b, "{\"mode\":\"%s\",\"hooked\":%s,\"disabled\":%s,\"quality\":%d,\"now\":%s,\"sets\":%u,\"record\":%s,\"set\":%s,\"user\":%s}",
             kModes[g_mode.load()].name, g_hooked.load() ? "true" : "false", g_dead.load() ? "true" : "false", g_view.quality,
             pair_json(g_view.now).c_str(), g_view.sets, g_view.rec.have ? "true" : "false", pair_json(g_view.rec.set).c_str(),
             pair_json(g_view.rec.user).c_str());
    return b;
  });
}

void render_scale_start() {
  bool ok;
  {
    std::lock_guard lk(g_install_mu);
    ok = resolve();
    g_started = true;
  }
  install();
  if (ok) quiver_live({"dlss.render_scale"});
}

}  // namespace th
