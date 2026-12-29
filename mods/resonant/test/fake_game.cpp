// A stand-in for CONTROLResonant.exe: loads the built dxgi.dll and checks what its hooks do, without
// the game or a GPU (test/run, under Wine). It maps memory at the game's RVAs, gives itself the game's
// header fields, and puts there the published first bytes of each hooked function, continued by code of
// our own. So it checks signatures, hook relocation, the camera copy and the trace; not the game.
#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

extern "C" IMAGE_DOS_HEADER __ImageBase;
static uint8_t* volatile const g_base = reinterpret_cast<uint8_t*>(&__ImageBase);  // volatile: past its declared size
static uint8_t* const base = g_base;
static int fails = 0;
#define CHECK(c) \
  do { \
    bool ok_ = (c); \
    printf("%s line %d: %s\n", ok_ ? "ok  " : "FAIL", __LINE__, #c); \
    fails += !ok_; \
  } while (0)

static std::vector<uint8_t> hex(const char* s) {
  std::vector<uint8_t> v;
  for (; *s; s++) {
    if (*s == ' ') continue;
    v.push_back(s[0] == '?' ? 0 : uint8_t(strtoul(std::string(s, 2).c_str(), nullptr, 16)));
    s++;
  }
  return v;
}
static void rel32(uint8_t* at, const uint8_t* target) {  // `at` = the 4 bytes of a call/jmp
  int32_t d = int32_t(target - (at + 4));
  memcpy(at, &d, 4);
}
static uint8_t* thunk(uint8_t* p, void* fn) {  // mov rax, fn; jmp rax
  p[0] = 0x48, p[1] = 0xb8;
  memcpy(p + 2, &fn, 8);
  p[10] = 0xff, p[11] = 0xe0;
  return p;
}

struct alignas(32) Opt {
  uint8_t b[0x2e8];
};
static const uint8_t* seen_ptr;
static Opt seen;
static int renders, ends, presents;
static uint8_t self_obj[0x800];

static void fake_render(void* self, const uint8_t* o) {
  renders++;
  seen_ptr = o;
  memcpy(&seen, o, sizeof seen);
  reinterpret_cast<void (*)(void*)>(base + 0x3012070)(self);
}
static void fake_end(void*) { ends++; }
static void fake_present(void*) { presents++; }

static void build_code() {
  uint8_t* scratch = base + 0x3000000;
  uint8_t* ret = scratch;
  *ret = 0xc3;
  uint8_t* t_render = thunk(scratch + 0x20, (void*)fake_render);
  uint8_t* t_end = thunk(scratch + 0x40, (void*)fake_end);
  uint8_t* t_present = thunk(scratch + 0x60, (void*)fake_present);

  auto put = [](uint8_t*& p, const char* h) {
    auto v = hex(h);
    memcpy(p, v.data(), v.size());
    p += v.size();
  };
  uint8_t* p = base + 0x3012a20;
  put(p, "4c 89 4c 24 20 4c 89 44 24 18 48 89 54 24 10 48 89 4c 24 08 53 56 57 41 54 41 55 41 56 41 57 b8 d0 15 00 00 e8");
  rel32(p, ret);  // the stack probe
  p += 4;
  put(p, "48 2b e0 c5 f8 29 b4 24 c0 15 00 00");
  put(p, "48 8b 8c 24 10 16 00 00");  // mov rcx, [rsp+0x15d0+0x38+8]
  put(p, "48 8b 94 24 18 16 00 00");  // mov rdx, [.. +0x10]
  put(p, "e8");
  rel32(p, t_render);
  p += 4;
  put(p, "48 81 c4 d0 15 00 00 41 5f 41 5e 41 5d 41 5c 5f 5e 5b c3");

  p = base + 0x3012070;
  put(p,
      "48 8b c4 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 18 ff ff ff 48 81 ec a8 01 00 00 c5 f8 29 70 a8 "
      "c5 f8 29 78 98 48 8b f1 48 8b 49 58 48 85 c9 74 05 e8");
  rel32(p, ret);
  p += 4;
  put(p, "48 8b ce e8");
  rel32(p, t_end);
  p += 4;
  put(p, "48 81 c4 a8 01 00 00 41 5f 41 5e 41 5d 41 5c 5f 5e 5b 5d c3");

  p = base + 0x30173e0;
  put(p, "40 53 48 83 ec 20 48 8b d9 48 8b 49 48 e8");
  rel32(p, t_present);
  p += 4;
  put(p, "e8");
  rel32(p, ret);
  p += 4;
  put(p, "48 8b 4b 48 48 83 c4 20 5b e9");
  rel32(p, ret);
}

static void write_ini(const char* text) {
  wchar_t w[MAX_PATH];
  GetModuleFileNameW(nullptr, w, MAX_PATH);
  std::wstring s(w);
  FILE* f = _wfopen((s.substr(0, s.find_last_of(L'\\')) + L"\\aberrant.ini").c_str(), L"wb");
  fputs(text, f);
  fclose(f);
}

// An unrotated camera at (100, 2, -300) with an infinite reversed-Z projection.
static Opt make_options(bool world, bool hud) {
  Opt o{};
  o.b[8] = world, o.b[9] = hud;
  uint8_t* v = o.b + 0x10;
  void* vt = base + 0x49d6460;
  memcpy(v, &vt, 8);
  double w2v[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, -100, -2, 300}, v2w[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 100, 2, -300};
  double sx = 0.9, sy = 1.6, n = 0.05;
  double p[16] = {sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, 0, 1, 0, 0, n, 0};
  double ip[16] = {1 / sx, 0, 0, 0, 0, 1 / sy, 0, 0, 0, 0, 0, 1 / n, 0, 0, 1, 0};
  double w2c[16] = {sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, 0, 1, -100 * sx, -2 * sy, n, 300};
  double c2w[16] = {1 / sx, 0, 0, 0, 0, 1 / sy, 0, 0, 100 / n, 2 / n, -300 / n, 1 / n, 0, 0, 1, 0};
  memcpy(v + 0x08, w2v, sizeof w2v), memcpy(v + 0x68, v2w, sizeof v2w), memcpy(v + 0xc8, p, sizeof p);
  memcpy(v + 0x148, ip, sizeof ip), memcpy(v + 0x1c8, w2c, sizeof w2c), memcpy(v + 0x248, c2w, sizeof c2w);
  return o;
}
static double field(const Opt& o, int off) {
  double d;
  memcpy(&d, o.b + 0x10 + off, 8);
  return d;
}

static void frame(const Opt& o) {
  reinterpret_cast<void (*)(void*, const void*, void*, void*)>(base + 0x3012a20)(self_obj, &o, nullptr, nullptr);
  reinterpret_cast<void (*)(void*)>(base + 0x30173e0)(self_obj);
}
static void frames(const Opt& o, int ms) {
  for (DWORD t = GetTickCount(); GetTickCount() - t < DWORD(ms); Sleep(5)) frame(o);
}

int main(int argc, char** argv) {
  std::string how = argc > 1 ? argv[1] : "";
  size_t image = 0x65c3000;
  for (size_t at = 0x1000000; at < image; at += 0x10000)
    if (!VirtualAlloc(base + at, std::min<size_t>(0x10000, image - at), MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE)) {
      printf("FAIL can't map +%#zx\n", at);
      return 1;
    }
  auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
  DWORD old;
  VirtualProtect(nt, sizeof *nt, PAGE_READWRITE, &old);
  nt->FileHeader.TimeDateStamp = how == "other-build" ? 1 : 0x6b0f5932;
  nt->OptionalHeader.SizeOfImage = DWORD(image);
  nt->OptionalHeader.CheckSum = 0x619a6e2;
  build_code();
  uint8_t before[16];
  memcpy(before, base + 0x3012a20, 16);
  auto patched = [&] { return memcmp(before, base + 0x3012a20, 16) != 0; };
  if (how == "other-bytes") base[0x3012a20] = 0x90, base[0x3012a21] = 0x90, memcpy(before, base + 0x3012a20, 16);

  write_ini("[stereo]\nmode = off\n[trace]\nenabled = 0\n");
  CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
  Sleep(1500);
  CHECK(!patched());  // everything off: the game's code is untouched
  if (how == "other-bytes") {
    write_ini("[stereo]\nmode = left\n[trace]\nenabled = 1\n");
    Sleep(1200);
    CHECK(!patched());
    return fails != 0;
  }
  const Opt world = make_options(true, true), copy = world;
  frame(world);
  CHECK(renders == 1 && ends == 1 && presents == 1 && seen_ptr == world.b);

  write_ini("[stereo]\nmode = left\n[trace]\nenabled = 1\ninterval_ms = 1000\n");
  Sleep(1200);
  if (how == "other-build") {
    CHECK(!patched());
    return fails != 0;
  }
  CHECK(patched());
  frame(world);
  CHECK(renders == 2 && ends == 2 && presents == 2);
  CHECK(seen_ptr != world.b && memcmp(&world, &copy, sizeof world) == 0);
  CHECK(fabs(field(seen, 0xb0) - (100 - 0.0325)) < 1e-12);                      // position x
  CHECK(fabs(field(seen, 0xc8 + 8 * 8) - (-0.0325 * 0.9 / 4)) < 1e-12);         // the off-axis term
  CHECK(seen.b[8] == 1 && seen.b[9] == 1);
  frames(world, 1500);

  write_ini("[stereo]\nmode = right\nseparation = 50\nconvergence = 0\n[trace]\nenabled = 1\ninterval_ms = 1000\n");
  Sleep(600);
  frame(world);
  CHECK(fabs(field(seen, 0xb0) - 100.05) < 1e-12 && field(seen, 0xc8 + 8 * 8) == 0);
  frame(make_options(false, true));  // no world: the game's own options
  CHECK(fabs(field(seen, 0xb0) - 100) < 1e-12);
  Opt bad = world;
  bad.b[0x10 + 0x68] ^= 0x55, bad.b[0x10 + 0x6f] = 0x7f;  // a broken pose
  frame(bad);
  CHECK(seen_ptr == bad.b);
  frames(world, 1500);

  write_ini("[stereo]\nmode = off\n[trace]\nenabled = 0\n");
  Sleep(600);
  frame(world);
  CHECK(seen_ptr == world.b);  // off again: a pass-through
  puts(fails ? "FAILED" : "PASSED");
  return fails != 0;
}
