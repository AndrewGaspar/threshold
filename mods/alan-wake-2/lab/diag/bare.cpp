// Variant: a dxgi.dll that only forwards. No thread, no log, no hook.
#include <windows.h>
static FARPROC real(const char* n) {
  static HMODULE m = [] { wchar_t p[MAX_PATH]; UINT k = GetSystemDirectoryW(p, MAX_PATH - 12); lstrcpyW(p + k, L"\\dxgi.dll"); return LoadLibraryW(p); }();
  return m ? GetProcAddress(m, n) : nullptr;
}
extern "C" {
__declspec(dllexport) HRESULT WINAPI CreateDXGIFactory(REFIID r, void** o) { auto f = (HRESULT(WINAPI*)(REFIID, void**))real("CreateDXGIFactory"); return f ? f(r, o) : E_FAIL; }
__declspec(dllexport) HRESULT WINAPI CreateDXGIFactory1(REFIID r, void** o) { auto f = (HRESULT(WINAPI*)(REFIID, void**))real("CreateDXGIFactory1"); return f ? f(r, o) : E_FAIL; }
__declspec(dllexport) HRESULT WINAPI CreateDXGIFactory2(UINT g, REFIID r, void** o) { auto f = (HRESULT(WINAPI*)(UINT, REFIID, void**))real("CreateDXGIFactory2"); return f ? f(g, r, o) : E_FAIL; }
__declspec(dllexport) HRESULT WINAPI DXGIDeclareAdapterRemovalSupport() { auto f = (HRESULT(WINAPI*)())real("DXGIDeclareAdapterRemovalSupport"); return f ? f() : S_OK; }
__declspec(dllexport) HRESULT WINAPI DXGIGetDebugInterface1(UINT g, REFIID r, void** o) { auto f = (HRESULT(WINAPI*)(UINT, REFIID, void**))real("DXGIGetDebugInterface1"); return f ? f(g, r, o) : E_NOINTERFACE; }
}
