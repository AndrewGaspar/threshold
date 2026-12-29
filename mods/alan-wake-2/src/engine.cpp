#include "engine.h"

#include <windows.h>

#include <cstdio>

#include "core/hook.h"
#include "core/log.h"
#include "core/module.h"

namespace overlap {
namespace {

constexpr uint32_t kTimestamp = 0x6acc184a;  // 2026-10-11 17:14:18
constexpr uint32_t kImageSize = 0x3e6c000;

// Each matches once in the known build's .text.
struct Sig {
  uintptr_t rva;
  const char* name;
  const char* bytes;
};
constexpr Sig kSigs[] = {
    {rva::kFrame, "render frame",
     "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 57 41 56 41 57 48 83 ec 30 49 8b f9 4d 8b f8 4c 8b f2 48 8b f1 "
     "0f b6 4a 08"},
    {rva::kWorld, "world render",
     "48 8b c4 4c 89 48 20 4c 89 40 18 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 48 f5 ff ff 48 81 ec 78 0b 00 00 "
     "c5 f8 29 70 a8"},
    {rva::kHud, "HUD",
     "48 8b c4 48 89 58 08 55 56 57 41 54 41 55 41 56 41 57 48 8d a8 58 fa ff ff 48 81 ec 70 06 00 00 c5 f8 29 70 b8 "
     "c5 f8 29 78 a8"},
    {rva::kEnd, "end of frame",
     "48 8b c4 48 89 48 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 f8 fb ff ff 48 81 ec c8 04 00 00 "
     "c5 f8 29 70 a8 c5 f8 29 78 98 4c 8b f9"},
    {rva::kPresent, "present",
     "4c 8b dc 49 89 5b 10 49 89 6b 18 56 57 41 54 41 56 41 57 48 83 ec 50 4c 8b e1 48 8b 01 48 8b 48 08 45 33 ff "
     "45 89 7b 08"},
};

std::string file_version() {
  wchar_t path[MAX_PATH];
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  DWORD h = 0, n = GetFileVersionInfoSizeW(path, &h);
  if (!n) return "none";
  std::string buf(n, '\0');
  VS_FIXEDFILEINFO* fi = nullptr;
  UINT len = 0;
  if (!GetFileVersionInfoW(path, 0, n, buf.data()) ||
      !VerQueryValueW(buf.data(), L"\\", reinterpret_cast<void**>(&fi), &len) || !fi)
    return "unreadable";
  char out[64];
  snprintf(out, sizeof out, "%u.%u.%u.%u", HIWORD(fi->dwFileVersionMS), LOWORD(fi->dwFileVersionMS),
           HIWORD(fi->dwFileVersionLS), LOWORD(fi->dwFileVersionLS));
  return out;
}

}  // namespace

const Build& build() {
  static const Build b = [] {
    Build r;
    auto base = reinterpret_cast<const uint8_t*>(GetModuleHandleW(nullptr));
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    auto nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    r.timestamp = nt->FileHeader.TimeDateStamp;
    r.image_size = nt->OptionalHeader.SizeOfImage;
    r.version = file_version();
    r.known = r.timestamp == kTimestamp && r.image_size == kImageSize;
    return r;
  }();
  return b;
}

void log_build() {
  const Build& b = build();
  TH_LOG("overlap: exe version %s, timestamp 0x%08x, image 0x%x: %s", b.version.c_str(), b.timestamp, b.image_size,
         b.known ? "known build (Epic 1.2.11)" : "UNKNOWN BUILD, every engine hook stays off");
}

template <typename T>
T global(uintptr_t r) {
  return build().known ? *reinterpret_cast<const volatile T*>(th::game_image().at(r)) : T{};
}
template uint8_t global<uint8_t>(uintptr_t);
template int32_t global<int32_t>(uintptr_t);
template uint32_t global<uint32_t>(uintptr_t);
template uint64_t global<uint64_t>(uintptr_t);

bool install(uintptr_t r, void* detour, void** original) {
  const Sig* s = nullptr;
  for (auto& k : kSigs)
    if (k.rva == r) s = &k;
  if (!s) return false;
  if (!build().known) {
    TH_LOG("overlap: %s not hooked: unknown build", s->name);
    return false;
  }
  void* p = reinterpret_cast<void*>(th::game_image().at(r));
  if (!th::sig_match(p, s->bytes)) {
    TH_LOG("overlap: %s not hooked: signature mismatch at AlanWake2+0x%zx", s->name, size_t(r));
    return false;
  }
  return th::hook_fn(p, detour, original, s->name);
}

std::string module_of(const void* p) {
  char out[MAX_PATH + 32];
  HMODULE m = nullptr;
  if (!p ||
      !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          static_cast<LPCWSTR>(p), &m) ||
      !m) {
    snprintf(out, sizeof out, "%p", p);
    return out;
  }
  wchar_t path[MAX_PATH];
  std::wstring w(path, GetModuleFileNameW(m, path, MAX_PATH));
  size_t slash = w.find_last_of(L"\\/");
  if (slash != std::wstring::npos) w = w.substr(slash + 1);
  snprintf(out, sizeof out, "%ls+0x%zx", w.c_str(),
           size_t(static_cast<const uint8_t*>(p) - reinterpret_cast<const uint8_t*>(m)));
  return out;
}

}  // namespace overlap
