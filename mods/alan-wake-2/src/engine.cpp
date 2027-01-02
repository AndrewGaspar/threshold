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

// Each matches once in the known build's .text; the UI index buffer's twice (0x13eca10 is its double).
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
    {rva::kStorePrevious, "previous-transform store",
     "40 53 55 56 57 41 54 41 55 41 56 41 57 48 83 ec 58 48 8b f9 c6 84 24 a0 00 00 00 00"},
    {rva::kResetBatches, "reset draw batches",
     "48 83 79 38 00 76 2b 48 8b 41 58 48 8b 51 40 48 c1 e2 04 48 03 d0 48 3b c2 74 17 0f 1f 44 00 00"},
    {rva::kJoinJob, "join job",
     "40 53 57 48 83 ec 28 80 7a 0b 00 48 8b da 48 8b f9 0f 85 ?? ?? ?? ?? 80 7a 0a 01 c6 42 0b 01 0f 85 ?? ?? ?? ?? "
     "48 8b 12 48 89 6c 24 40 4c 89 74 24 20 0f b6 42 04 90 3c 03 75 1e b9 04 00 00 00 b0 03 f0 0f b0 4a 04 75 07 f0 "
     "81 02 01 00 ff ff 0f b6 42 04 90 3c 03 74 e7 bd 02 00 00 00 48 89 74 24 50"},
    {rva::kRollCamera, "roll camera",
     "40 53 48 83 ec 20 48 8b d9 e8 ?? ?? ?? ?? c5 f8 10 43 10 c5 f8 11 83 40 04 00 00"},
    {rva::kUiCompose, "UI over the picture",
     "48 8b c4 48 89 58 08 44 88 48 20 48 89 50 10 55 56 57 41 54 41 55 41 56"},
    {rva::kDrawShapes, "draw queued shapes",
     "48 8b c4 89 50 10 48 89 48 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 b8 fc ff ff 48 81 ec 08 04 00 00 "
     "c5 f8 29 70 a8 c5 f8 29 78 98 44 8b ea 48 8b f1"},
    {rva::kViewport, "set viewport",
     "c5 f8 57 c0 c5 fa 2a c2 c5 f0 57 c9 c4 c1 72 2a c8 c5 fa 11 81 84 0a 00 00"},
    {rva::kSetRect, "set viewport rectangle",
     "4c 8b dc 48 81 ec f8 00 00 00 4c 8b c9 c5 f8 10 02 c5 f8 11 44 24 30 c5 fb 10 4a 10"},
    {rva::kScissor, "set scissor",
     "40 53 48 81 ec c0 00 00 00 48 8b d9 89 54 24 20 44 89 44 24 24 44 89 4c 24 28"},
    {rva::kBindTargets, "bind targets",
     "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 48 89 7c 24 20 41 54 41 56 41 57 48 81 ec 80 00 00 00 44 8b fa"},
    {rva::kCopy, "copy picture",
     "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 4c 89 4c 24 20 57 41 54 41 55 41 56 41 57 48 83 ec 50"},
    {rva::kPoolGet, "texture pool get",
     "48 89 5c 24 10 4c 89 4c 24 20 4c 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8d 6c 24 d9"},
    {rva::kPoolRelease, "texture pool release",
     "48 89 5c 24 10 48 89 6c 24 18 56 57 41 56 48 83 ec 20 48 8b fa 4c 8b f1 48 8d 59 08"},
    {rva::kFlares, "lens flares",
     "48 8b c4 48 89 58 18 48 89 50 10 48 89 48 08 55 56 57 41 54 41 55 41 56 41 57 48 8d a8 98 fe ff ff "
     "48 81 ec 30 02 00 00 c5 f8 29 70 b8"},
    {rva::kDrawQueries, "draw occlusion queries",
     "48 8b c4 48 89 48 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 88 fc ff ff 48 81 ec 38 04 00 00 "
     "c5 f8 29 70 a8 c5 f8 29 78 98 c5 78 29 40 88"},
    {rva::kVideos, "videos",
     "48 89 5c 24 18 88 54 24 10 55 56 57 41 54 41 55 41 56 41 57 48 83 ec 40 c5 f8 29 74 24 30 c5 f8 28 f2"},
    {rva::kTimelineCameras, "timeline cameras",
     "48 8b c4 4c 89 40 18 48 89 50 10 53 56 57 41 54 41 55 41 56 41 57 48 81 ec b0 01 00 00 c5 fc 10 09 c5 fb 10 41 20 "
     "c5 f8 29 70 b8"},
    {rva::kApplySettings, "apply settings",
     "48 8b c4 55 53 48 8d 68 a1 48 81 ec 88 00 00 00 c5 f8 10 02 48 89 70 e8 41 8b d8 48 8d b1 d0 05 00 00"},
    {rva::kClearKept, "empty the kept list",
     "48 89 5c 24 08 48 89 74 24 10 57 48 83 ec 20 48 8b 35 ?? ?? ?? ?? 33 db 48 8b f9 39 59 20 76 6c"},
    {rva::kSetSizes, "set sizes",
     "48 89 5c 24 10 48 89 6c 24 18 48 89 74 24 20 57 41 54 41 55 41 56 41 57 48 83 ec 30 45 8b f1 45 8b e0 44 8b ea 48 8b f1 "
     "8b 9c 24 98 00"},
    {rva::kWindowSizes, "window sizes",
     "4d 85 c0 0f 84 22 02 00 00 48 89 5c 24 20 4c 89 44 24 18 48 89 4c 24 08 55 56 57 41 54 41 55 41 56 41 57 48 83 ec 50 48 8d 4a 18"},
    {rva::kGraphSizes, "effect graphs' sizes",
     "48 89 5c 24 08 4c 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8d 6c 24 e1 48 81 ec 00 01 00 00 49 8b f8 48 8b d9 80 3a 00 0f 84"},
    {rva::kUiBackdrop, "UI backdrop", "40 57 48 83 ec 60 48 8b 41 60 48 8b f9 48 89 90 b8 0c 00 00 48 85 d2 0f 84 06 01 00 00 48 89 5c"},
    {rva::kUiPaint, "UI paint",
     "48 8b c4 48 89 58 10 44 88 48 20 55 56 57 41 54 41 55 41 56 41 57 48 83 ec 60 c5 f8 29 70 b8 41 0f b6 e9 45 8b e0 44 8b"},
    {rva::kUiPaintView, "UI paint a view",
     "48 89 5c 24 10 48 89 74 24 18 48 89 7c 24 20 55 41 54 41 55 41 56 41 57 48 8d 6c 24 d1 48 81 ec b0 00 00 00 45 8b f9"},
    {rva::kUiExecute, "UI commands", "48 89 5c 24 20 44 89 44 24 18 48 89 54 24 10 48 89 4c 24 08 55 56 57 41 54 41 55 41 56 41 57"},
    {rva::kUiFindTarget, "UI target", "44 89 44 24 18 89 54 24 10 55 53 56 57 41 54 41 56 41 57 48 8b ec 48 83 ec 30 4c 8b 75 68"},
    {rva::kUiBind, "UI texture", "48 89 5c 24 08 48 89 6c 24 18 48 89 74 24 20 57 41 54 41 55 41 56 41 57 48 83 ec 40 c5 f8 29 74 24 30 45 0f b6 f9"},
    {rva::kFgMakeCopy, "make a picture copy",
     "48 89 5c 24 18 48 89 6c 24 20 48 89 54 24 10 56 57 41 54 41 56 41 57 48 83 ec 50 41 8b e9 45 8b f0 48 8b f9 48 8b 19 44 0f b6"},
    {rva::kRaysPrepare, "ray scene: prepare",
     "48 8b c4 53 56 57 41 54 41 55 41 56 41 57 48 81 ec f0 03 00 00 c5 f8 29 70 b8 c5 f8 29 78 a8 c5 78 29 40 98 c5 78 29 48"},
    {rva::kRaysQueue, "ray scene: queue",
     "48 89 5c 24 18 48 89 54 24 10 55 56 57 41 54 41 55 41 56 41 57 48 83 ec 60 48 8b e9 65 48 8b 04 25 58 00 00 00 4c 8b 28"},
    {rva::kFgTagPictures, "tag frame generation's pictures",
     "48 89 5c 24 08 48 89 7c 24 10 55 48 8d ac 24 a0 fe ff ff 48 81 ec 60 02 00 00 83 3d ?? ?? ?? ?? 00 0f b6 fa"},
    {rva::kFgSetOptions, "frame generation's options",
     "48 89 5c 24 08 55 48 8d 6c 24 a9 48 81 ec f0 00 00 00 33 db 38 1d ?? ?? ?? ?? 0f 84"},
    {rva::kPanning, "map and case board camera",
     "48 8b c4 4c 89 48 20 4c 89 40 18 48 89 48 08 53 56 57 41 54 41 55 41 56 41 57 48 81 ec e0 04 00 00 c5 f8 29 70 b8 c5 f8 29 78 a8 c5 78 29 40 98 "
     "c5 78 29 48 88"},
    {rva::kTailCamera, "player's camera", "4c 8b dc 4d 89 4b 20 49 89 4b 08 53 56 57 41 54 41 55 41 56 41 57 48 81 ec a0 03 00 00 c4 c1 78 29 73 b8"},
    {rva::kCursorRay, "game cursor", "48 8b c4 48 89 58 08 48 89 70 18 57 41 56 41 57 48 81 ec e0 01 00 00 c5 f8 29 70 d8 c5 f8 29 78 c8"},
    {rva::kProject, "project onto the screen", "48 8b c4 55 56 57 41 56 41 57 48 81 ec 10 01 00 00 c5 f8 29 70 c8 4c 8b d2 c5 f8 29 78 b8"},
    {rva::kTooltip, "evidence text", "48 89 5c 24 10 4c 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8d 6c 24 e1 48 81 ec 00 01 00 00"},
    {rva::kPagePosition, "place on the page",
     "48 89 5c 24 10 48 89 74 24 18 48 89 4c 24 08 55 57 41 56 48 8d ac 24 50 ff ff ff 48 81 ec b0 01 00 00"},
    {rva::kUiMapVertices, "map UI vertices", "89 54 24 10 48 83 ec 28 48 81 c1 50 01 00 00 48 8d 54 24 38 e8 ?? ?? ?? ?? 41 b9 02 00 00 00"},
    {rva::kUiUnmapVertices, "unmap UI vertices", "89 54 24 10 48 83 ec 28 48 81 c1 50 01 00 00 48 8d 54 24 38 e8 ?? ?? ?? ?? 33 d2 48 8b 08"},
    {rva::kUiMapIndices, "map UI indices", "89 54 24 10 48 83 ec 28 48 81 c1 78 01 00 00 48 8d 54 24 38 e8 ?? ?? ?? ?? 41 b9 02 00 00 00"},
    {rva::kUiUnmapIndices, "unmap UI indices", "89 54 24 10 48 83 ec 28 48 81 c1 78 01 00 00 48 8d 54 24 38 e8 ?? ?? ?? ?? 33 d2 48 8b 08"},
    {rva::kUiFindVertices, "UI vertex buffer", "48 89 5c 24 10 48 89 74 24 18 57 48 83 ec 50 48 8b fa 4c 8b c2 48 8d 54 24 20 48 8b d9 e8"},
    {rva::kUiFindIndices, "UI index buffer",
     "48 89 5c 24 10 48 89 74 24 18 57 48 83 ec 40 48 8b fa 4c 8b c2 48 8d 54 24 20 48 8b d9 e8 ?? ?? ?? ?? 8b 4b 10 48 8b 43 08 4c 8b 44 24 20 4c 8d"},
    {rva::kUiFindSlot, "UI constants' slot",
     "48 89 5c 24 10 48 89 74 24 18 57 48 83 ec 20 44 8b 49 10 49 8b f0 48 8b fa 48 8b d9 4d 85 c9 75 2a 48 8b 41 08 4a 8d 04 88 49 c1 e1 04"},
    {rva::kFgHolderEnd, "end a texture's holder",
     "48 89 5c 24 08 57 48 83 ec 20 48 8b 19 48 85 db 74 39 80 7b 1c 00 74 07 48 c7 03 00 00 00 00 48 8d 4b 20 e8 ?? ?? ?? ?? 90 48 8b 3b"},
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
template float global<float>(uintptr_t);
template int32_t global<int32_t>(uintptr_t);
template uint32_t global<uint32_t>(uintptr_t);
template uint64_t global<uint64_t>(uintptr_t);
template const uint8_t* global<const uint8_t*>(uintptr_t);

template <typename T>
T* global_at(uintptr_t r) {
  return build().known ? reinterpret_cast<T*>(th::game_image().at(r)) : nullptr;
}
template uint8_t* global_at<uint8_t>(uintptr_t);
template uint32_t* global_at<uint32_t>(uintptr_t);
template uint8_t** global_at<uint8_t*>(uintptr_t);

static const Sig* checked(uintptr_t r) {
  const Sig* s = nullptr;
  for (auto& k : kSigs)
    if (k.rva == r) s = &k;
  if (!s) return nullptr;
  if (!build().known) {
    TH_LOG("overlap: %s not used: unknown build", s->name);
    return nullptr;
  }
  if (!th::sig_match(reinterpret_cast<void*>(th::game_image().at(r)), s->bytes)) {
    TH_LOG("overlap: %s not used: signature mismatch at AlanWake2+0x%zx", s->name, size_t(r));
    return nullptr;
  }
  return s;
}

void* function(uintptr_t r) { return checked(r) ? reinterpret_cast<void*>(th::game_image().at(r)) : nullptr; }

bool install(uintptr_t r, void* detour, void** original) {
  const Sig* s = checked(r);
  return s && th::hook_fn(reinterpret_cast<void*>(th::game_image().at(r)), detour, original, s->name);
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
