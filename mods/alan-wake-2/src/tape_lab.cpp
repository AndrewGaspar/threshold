#include <windows.h>

#include <dxgi1_4.h>

#include "core/lab.h"
#include "core/log.h"
#include "core/present.h"
#include "tape.h"

namespace overlap {

static Tape g_tape;

void tape_register() {
  if (!th::lab_active()) return;
  th::lab_verb("frames", [](const std::vector<std::string>& a, bool& ok) -> std::string {
    if (a.empty()) return th::json_str(g_tape.idle() ? g_tape.last() : "busy");
    wchar_t dir[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", dir, MAX_PATH);
    std::string name = a.size() > 1 ? a[1] : "frames";
    for (char c : name) if (!isalnum(static_cast<unsigned char>(c)) && c != '-') name.clear();
    ok = n && n < MAX_PATH && !name.empty() &&
         g_tape.ask(UINT(strtoul(a[0].c_str(), nullptr, 10)), std::wstring(dir, n) + L"\\" + std::wstring(name.begin(), name.end()) + L".raw",
                    a.size() > 2 ? UINT(strtoul(a[2].c_str(), nullptr, 10)) : 0);
    return th::json_str(ok ? "recording" : "usage: frames [1-32 [name]], or frames 1-1800 name rows (1-16); one at a time");
  });
  th::present_on([](IDXGISwapChain* sc, uint64_t) {
    if (g_tape.idle()) return;
    IDXGISwapChain3* s3 = nullptr;
    ID3D12Resource* b = nullptr;
    if (SUCCEEDED(sc->QueryInterface(__uuidof(IDXGISwapChain3), (void**)&s3)) && s3) {
      s3->GetBuffer(s3->GetCurrentBackBufferIndex(), __uuidof(ID3D12Resource), (void**)&b);
      s3->Release();
    }
    g_tape.frame(static_cast<ID3D12CommandQueue*>(th::present_queue(sc)), b);
    if (b) b->Release();
  });
}

}  // namespace overlap
