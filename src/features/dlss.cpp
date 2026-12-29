#include "features/dlss.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>

#include "core/config.h"
#include "core/hook.h"
#include "core/log.h"
#include "core/module.h"
#include "core/present.h"
#include "core/quiver.h"

namespace th {
namespace {

constexpr wchar_t kD3D[] = L"d3d_rmdwin10_f.dll";

// NGX values (third_party/DLSS-310.9.16/include/nvsdk_ngx_defs.h).
constexpr int kFeatureSuperSampling = 1;
constexpr int kFeatureRayReconstruction = 13;
constexpr uint32_t kFailFeatureNotSupported = 0xBAD00001;
constexpr unsigned kCreateFlagIsHDR = 1;    // NVSDK_NGX_DLSS_Feature_Flags_IsHDR

using CreateFeature_t = uint32_t(__cdecl*)(void* cmdList, int feature, void* params, void** handle);
CreateFeature_t o_CreateFeature;
using GetUI_t = uint32_t(__cdecl*)(void* params, const char* name, unsigned* value);
GetUI_t g_GetUI;  // NVSDK_NGX_Parameter_GetUI, exported by the game's d3d DLL
using GetI_t = uint32_t(__cdecl*)(void* params, const char* name, int* value);
GetI_t g_GetI;  // NVSDK_NGX_Parameter_GetI
using ReleaseFeature_t = uint32_t(__cdecl*)(void* handle);
ReleaseFeature_t o_ReleaseFeature;

// "a.b.c.d" of a loaded module's file version, or "" if it isn't loaded.
std::string module_version(const wchar_t* name) {
  HMODULE m = GetModuleHandleW(name);
  if (!m) return "";
  wchar_t path[MAX_PATH];
  GetModuleFileNameW(m, path, MAX_PATH);
  DWORD h = 0, n = GetFileVersionInfoSizeW(path, &h);
  std::string out = "?";
  if (n) {
    std::string buf(n, '\0');
    VS_FIXEDFILEINFO* fi = nullptr;
    UINT len = 0;
    if (GetFileVersionInfoW(path, 0, n, buf.data()) && VerQueryValueW(buf.data(), L"\\", (void**)&fi, &len) && fi)
      out = std::to_string(HIWORD(fi->dwFileVersionMS)) + "." + std::to_string(LOWORD(fi->dwFileVersionMS)) + "." +
            std::to_string(HIWORD(fi->dwFileVersionLS)) + "." + std::to_string(LOWORD(fi->dwFileVersionLS));
  }
  char p8[MAX_PATH * 3];
  WideCharToMultiByte(CP_UTF8, 0, path, -1, p8, sizeof p8, nullptr, nullptr);
  return out + " (" + p8 + ")";
}

// The preset hints the game put in a feature's parameters ("K K K K K K", "-" if unset).
std::string preset_hints(void* params, int feature) {
  static const char* modes[] = {"DLAA", "UltraQuality", "Quality", "Balanced", "Performance", "UltraPerformance"};
  std::string out;
  for (const char* m : modes) {
    std::string key = std::string(feature == kFeatureRayReconstruction ? "RayReconstruction" : "DLSS") +
                      ".Hint.Render.Preset." + m;
    unsigned v = 0;
    bool ok = g_GetUI && params && g_GetUI(params, key.c_str(), &v) == 1;
    if (!out.empty()) out += ' ';
    out += !ok ? "-" : v == 0 ? "default" : std::string(1, char('A' + v - 1));
  }
  return out;
}

// HUD metrics (Quiver's Sight): the upscaler and the render size, from the game's latest Super
// Resolution feature creation; "off" and the applied sizes once the renderer is given m_eDLSSQuality 0.
// Released features can't tell: the game releases its own, but stereo's right-eye one lives until the next
// stereo frame, which a paused game doesn't render.
::quiver_metric g_m_upscaler = QUIVER_NO_METRIC, g_m_res = QUIVER_NO_METRIC, g_m_out = QUIVER_NO_METRIC;
std::mutex g_sr_mu;
std::set<void*> g_sr;  // live SR feature handles (stereo's per-eye DLSS makes two)

// The label of each SR feature created, by its sizes: the game keeps features and reuses them without a
// new CreateFeature when a render size comes back.
std::map<std::array<unsigned, 4>, std::string> g_sr_text;

void push_size(::quiver_metric m, unsigned w, unsigned h) {
  char b[48];
  snprintf(b, sizeof b, "%u\u00d7%u", w, h);
  if (w && h) ::quiver_text(quiver_sdk(), m, b);
}

std::atomic<unsigned> g_swap_w{0}, g_swap_h{0};  // the swapchain's size as the game asked for it

// The settings the renderer was last given (hk_ApplySettings), under g_sr_mu; quality -1 = none seen.
struct Applied {
  int quality = -1;
  unsigned w = 0, h = 0, ow = 0, oh = 0;
  bool operator==(const Applied&) const = default;
};
Applied g_applied;

// With g_sr_mu held, so that a creation on the render thread and a change on the game's can't interleave.
void report_off(const char* why) {
  const Applied& a = g_applied;
  ::quiver_text(quiver_sdk(), g_m_upscaler, "off");
  if (a.quality >= 0) {  // without DLSS the game renders at the render size and scales that to the output
    push_size(g_m_res, a.w, a.h);
    push_size(g_m_out, a.ow, a.oh);
  } else {
    ::quiver_text(quiver_sdk(), g_m_res, "native");
    push_size(g_m_out, g_swap_w.load(), g_swap_h.load());
  }
  TH_LOG("dlss: HUD: upscaler \"off\" (%s), render %ux%u -> %ux%u", why, a.w, a.h, a.ow, a.oh);
}

unsigned get_ui(void* params, const char* name) {
  unsigned v = 0;
  return g_GetUI && params && g_GetUI(params, name, &v) == 1 ? v : 0;
}

// NVSDK_NGX_PerfQuality_Value (nvsdk_ngx_defs.h): MaxPerf, Balanced, MaxQuality, UltraPerformance,
// UltraQuality, DLAA; the hint key's mode name and the label shown.
struct Mode {
  const char* hint;
  const char* label;
};
constexpr Mode kModes[] = {{"Performance", "Performance"}, {"Balanced", "Balanced"}, {"Quality", "Quality"},
                           {"UltraPerformance", "Ultra Perf"}, {"UltraQuality", "Ultra Quality"}, {"DLAA", "DLAA"}};

void report_sr(void* params) {
  int q = -1;
  if (!g_GetI || !params || g_GetI(params, "PerfQualityValue", &q) != 1) q = -1;
  std::string text = "DLSS";
  if (q >= 0 && q < int(std::size(kModes))) {
    text += std::string(" ") + kModes[q].label;
    unsigned p = get_ui(params, (std::string("DLSS.Hint.Render.Preset.") + kModes[q].hint).c_str());
    if (p) text += std::string(" ") + char('A' + p - 1);
  }
  const unsigned w = get_ui(params, "Width"), h = get_ui(params, "Height");
  const unsigned ow = get_ui(params, "OutWidth"), oh = get_ui(params, "OutHeight");
  std::lock_guard lk(g_sr_mu);
  g_sr_text[{w, h, ow, oh}] = text;
  if (g_applied.quality == 0) return;  // switched off while the render thread was still creating it
  ::quiver_text(quiver_sdk(), g_m_upscaler, text.c_str());
  push_size(g_m_res, w, h);
  push_size(g_m_out, ow, oh);
  TH_LOG("dlss: HUD: upscaler \"%s\", render %ux%u -> %ux%u", text.c_str(), w, h, ow, oh);
}

std::atomic<bool> g_rr{false};
std::atomic<unsigned> g_rr_refused{0};

const char* feature_name(int f) {
  switch (f) {
    case kFeatureSuperSampling: return "SuperSampling";
    case kFeatureRayReconstruction: return "RayReconstruction";
    default: return "?";
  }
}

// RendererX86's "apply settings" (vtable slot 40): copies the settings and derives the renderer's DLSS flags.
// m_eDLSSQuality 2 (Super Resolution + Ray Reconstruction) sets its RR flag without asking whether RR works:
// the ray-tracing denoisers go off for RR to do their work, and once RR's creation fails DLSS moves after
// post-processing. 1 is the same Super Resolution without any of that (re/dlss.md 1.6). Only the renderer
// sees the 1: the game's own settings, its menu and renderer.ini keep the 2.
constexpr uintptr_t kApplySettingsRva = 0x1374b0;
// rend::UserRendererSettings; the sizes are width, height.
constexpr size_t kSettingsBytes = 0xb0, kSettingsDlssQuality = 0x58, kSettingsOutput = 0x70, kSettingsRender = 0x78;
using ApplySettings_t = void*(__fastcall*)(void* renderer, const void* settings);
ApplySettings_t o_ApplySettings;

// Before the renderer gets them, so that the features it then creates are reported last.
void note_applied(const void* settings) {
  const uint8_t* s = static_cast<const uint8_t*>(settings);
  Applied a;
  memcpy(&a.quality, s + kSettingsDlssQuality, 4);
  memcpy(&a.w, s + kSettingsRender, 4), memcpy(&a.h, s + kSettingsRender + 4, 4);
  memcpy(&a.ow, s + kSettingsOutput, 4), memcpy(&a.oh, s + kSettingsOutput + 4, 4);
  bool on = false;
  {
    std::lock_guard lk(g_sr_mu);
    if (a == g_applied) return;
    on = g_applied.quality == 0 && a.quality != 0;
    g_applied = a;
    if (a.quality == 0) report_off("m_eDLSSQuality 0");
  }
  if (on) dlss_reused(a.w, a.h, a.ow, a.oh);  // off and on within a frame: the features are still there
}

void* __fastcall hk_ApplySettings(void* renderer, const void* settings) {
  note_applied(settings);
  int quality = 0;
  memcpy(&quality, static_cast<const uint8_t*>(settings) + kSettingsDlssQuality, 4);
  if (quality != 2 || g_rr.load()) return o_ApplySettings(renderer, settings);
  alignas(16) uint8_t copy[kSettingsBytes];
  memcpy(copy, settings, sizeof copy);
  quality = 1;
  memcpy(copy + kSettingsDlssQuality, &quality, 4);
  static std::atomic<bool> said{false};
  if (!said.exchange(true))
    TH_LOG("dlss: m_eDLSSQuality 2 (Ray Reconstruction) applied as 1 (Super Resolution): the game's RR is unfinished; "
           "[dlss] ray_reconstruction=1 allows it");
  return o_ApplySettings(renderer, copy);
}

uint32_t __cdecl hk_CreateFeature(void* cmdList, int feature, void* params, void** handle) {
  if (feature == kFeatureRayReconstruction && !g_rr.load()) {
    if (g_rr_refused.fetch_add(1) == 0)
      TH_LOG("dlss: refused Ray Reconstruction feature creation (the game's RR inputs are NULL; "
             "[dlss] ray_reconstruction=1 allows it): the game falls back to Super Resolution, but runs it after "
             "post-processing");
    if (handle) *handle = nullptr;
    return kFailFeatureNotSupported;
  }
  std::string hints = preset_hints(params, feature);
  int flags = 0;
  const bool have_flags = g_GetI && params && g_GetI(params, "DLSS.Feature.Create.Flags", &flags) == 1;
  uint32_t r = o_CreateFeature(cmdList, feature, params, handle);
  TH_LOG("dlss: CreateFeature(%s=%d) = 0x%08x handle %p; input %s; preset hints (DLAA UQ Q B P UP): %s",
         feature_name(feature), feature, r, handle ? *handle : nullptr,
         !have_flags ? "?" : flags & kCreateFlagIsHDR ? "HDR" : "LDR", hints.c_str());
  if (feature == kFeatureSuperSampling && r == 1 && handle && *handle) {
    {
      std::lock_guard lk(g_sr_mu);
      g_sr.insert(*handle);
    }
    report_sr(params);
  }
  static bool once = false;
  if (!once && feature == kFeatureSuperSampling) {
    once = true;
    TH_LOG("dlss: nvngx_dlss.dll %s", module_version(L"nvngx_dlss.dll").c_str());
  }
  return r;
}

uint32_t __cdecl hk_ReleaseFeature(void* handle) {
  {
    std::lock_guard lk(g_sr_mu);
    if (g_sr.erase(handle) && g_sr.empty() && g_applied.quality != 0)  // 0 is reported already
      report_off("the last Super Resolution feature was released");
  }
  return o_ReleaseFeature(handle);
}

}  // namespace

void dlss_reused(unsigned w, unsigned h, unsigned ow, unsigned oh) {
  ow = std::max(w, ow), oh = std::max(h, oh);  // supersampled: DLAA at the render size, scaled down afterwards
  std::lock_guard lk(g_sr_mu);
  auto it = g_sr_text.find({w, h, ow, oh});
  if (it == g_sr_text.end() || g_sr.empty()) return;  // the coming CreateFeature reports it
  if (g_applied.quality == 0) return;                 // DLSS off: hk_ApplySettings reports the sizes
  const std::string& text = it->second;
  ::quiver_text(quiver_sdk(), g_m_upscaler, text.c_str());
  push_size(g_m_res, w, h);
  push_size(g_m_out, ow, oh);
  TH_LOG("dlss: HUD: upscaler \"%s\" (seen before), render %ux%u -> %ux%u", text.c_str(), w, h, ow, oh);
}

void dlss_register() {
  cfg_listen("dlss.ray_reconstruction", [](const std::string&, const std::string& v) {
    g_rr = v == "1" || v == "true" || v == "on";
  });
  resize_on([](IDXGISwapChain*, unsigned w, unsigned h) {
    g_swap_w = w, g_swap_h = h;
    std::lock_guard lk(g_sr_mu);
    if (!g_sr.empty() || g_applied.quality == 0) return;  // DLSS's feature or the applied settings say it
    push_size(g_m_out, w, h);
  });
}

void dlss_start() {
  // Exported by the game's d3d DLL (the NGX SDK is linked statically there); re/dlss.md section 8.
  void* p = module_export(kD3D, "NVSDK_NGX_D3D12_CreateFeature", "dlss");
  if (!p) return;
  if (!sig_match(p, "48 89 6c 24 10 48 89 74 24 18 48 89 7c 24 20 41 56 48 83 ec 20 48 83 3d")) {
    TH_LOG("dlss: NVSDK_NGX_D3D12_CreateFeature signature mismatch at %p: DLSS hooks disabled", p);
    return;
  }
  g_GetUI = (GetUI_t)module_export(kD3D, "NVSDK_NGX_Parameter_GetUI", "dlss");
  g_GetI = (GetI_t)module_export(kD3D, "NVSDK_NGX_Parameter_GetI", "dlss");
  hook_fn(p, (void*)hk_CreateFeature, (void**)&o_CreateFeature, "NVSDK_NGX_D3D12_CreateFeature");
  const Image renderer = module_image(L"renderer_rmdwin10_f.dll");
  void* apply = renderer.base ? (void*)renderer.at(kApplySettingsRva) : nullptr;
  if (apply && sig_match(apply, "48 8b c4 57 48 83 ec 60 0f 10 02 48 89 58 08 48 8b f9 48 89 68 10 4c 89 60 20 4c 89 70 f0 "
                                "4c 89 78 e8 8b 82 ac 00 00 00 39 81 4c 07 00 00 0f 11 81 a0 06 00 00"))
    hook_fn(apply, (void*)hk_ApplySettings, (void**)&o_ApplySettings, "RendererX86 apply settings");
  else
    TH_LOG("dlss: renderer apply-settings missing or signature mismatch at %p: Ray Reconstruction is refused at its "
           "creation only, and the HUD sees DLSS turned off only once every feature is released", apply);
  // The upscaler for Sight's HUD (docs/dlss.md "HUD metrics"), set at feature creation and release.
  g_m_upscaler = metric_declare("upscaler", QUIVER_TEXT,
      "\"label\":\"Upscaler\",\"short\":\"SR\",\"help\":\"The game's DLSS Super Resolution: its quality mode and the "
      "preset the game asks for (a driver override can replace it), or off.\",\"group\":\"Upscaling\",\"order\":10,"
      "\"level\":\"basic\"");
  g_m_res = metric_declare("res.internal", QUIVER_TEXT,
      "\"label\":\"Internal resolution\",\"help\":\"The size the game renders at before it is scaled to the output, by "
      "DLSS or without it (one eye's in stereo 3D).\",\"group\":\"Upscaling\",\"order\":11,\"level\":\"basic\",\"roles\":[\"render.resolution\"]");
  // The catalog's own name and role (quiver perf catalog).
  g_m_out = metric_declare("output.resolution", QUIVER_TEXT,
      "\"label\":\"Output resolution\",\"help\":\"The size the picture is scaled to: the game's output (one eye's in "
      "stereo 3D, before half side-by-side squeezes it).\",\"group\":\"Upscaling\",\"order\":12,\"level\":\"basic\","
      "\"roles\":[\"output.resolution\"]");
  void* rel = module_export(kD3D, "NVSDK_NGX_D3D12_ReleaseFeature", "dlss");
  if (rel && sig_match(rel, "48 89 5c 24 08 57 48 83 ec 20 48 8b 1d"))
    hook_fn(rel, (void*)hk_ReleaseFeature, (void**)&o_ReleaseFeature, "NVSDK_NGX_D3D12_ReleaseFeature");
  else
    TH_LOG("dlss: NVSDK_NGX_D3D12_ReleaseFeature missing or signature mismatch at %p: the HUD sees DLSS turned off only by the applied settings", rel);
}

}  // namespace th
