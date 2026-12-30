// src/profile.cpp and src/unwind.cpp on this program itself, under Wine: the copied-stack walk against RtlVirtualUnwind, then a run over
// a made-up update (a thread with a frame, two worlds, a wait) whose times are known.
#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "profile.h"
#include "unwind.h"

using namespace overlap;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static volatile double sink;
static std::atomic<bool> stop{false};
static double now() {
  LARGE_INTEGER t, f;
  QueryPerformanceCounter(&t), QueryPerformanceFrequency(&f);
  return 1000. * double(t.QuadPart) / double(f.QuadPart);
}
[[gnu::noinline]] void burn(double ms) { for (double t = now(); now() - t < ms;) for (int i = 0; i < 2000; i++) sink = sink + std::sqrt(double(i)); }

// Functions with different frames: saved registers, a large frame, one of a size only known when it runs (so with a frame register).
[[gnu::noinline]] int deep(int n, int size) {
  volatile char big[9000];
  auto* v = static_cast<volatile char*>(__builtin_alloca(size));
  big[n] = char(n);
  v[0] = char(n);
  double a = n * 1.5, b = n * 2.5, c = a * b;
  int r = n ? deep(n - 1, size + 40) : (burn(.02), 0);
  sink = sink + a + b + c;
  return r + v[0] + big[n];
}
[[gnu::noinline]] int plain(int a, int b, int c, int d, int e, int f) {
  int r = deep(a % 5, 100 + b * 16);
  return r * a + b * c + d * e - f;
}

static DWORD WINAPI walker(void*) {
  for (int i = 1; !stop; i++) sink = sink + plain(i, i % 7, i ^ 3, i * 5, i - 9, i + 2);
  return 0;
}

// The same picture of the thread, walked both ways.
static void against_system() {
  DWORD id;
  HANDLE h = CreateThread(nullptr, 0, walker, nullptr, 0, &id);
  Images im;
  for (auto n : {L"ntdll.dll", L"kernel32.dll", L"kernelbase.dll"}) im.add(GetModuleHandleW(n));
  im.add(GetModuleHandleW(nullptr));
  static uint8_t stack[256 << 10];
  Sleep(200);  // past its start
  int same = 0, all = 0, outside = 0, longest = 0;
  for (int k = 0; k < 1500; k++) {
    burn(.05);
    alignas(16) CONTEXT c{};
    c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    SuspendThread(h);
    if (!GetThreadContext(h, &c)) { ResumeThread(h); continue; }
    MEMORY_BASIC_INFORMATION mb;
    VirtualQuery(reinterpret_cast<void*>(c.Rsp), &mb, sizeof mb);
    const uint64_t top = reinterpret_cast<uint64_t>(mb.BaseAddress) + mb.RegionSize;
    const size_t n = std::min<uint64_t>(sizeof stack, top - c.Rsp);
    memcpy(stack, reinterpret_cast<void*>(c.Rsp), n);
    Regs g;
    memcpy(g.r, &c.Rax, sizeof g.r), g.rip = c.Rip;
    StackCopy s{stack, c.Rsp, c.Rsp + n};
    // The walker takes no lock (its code calls QueryPerformanceCounter only), so the system's way is safe here.
    uint64_t theirs[40]{}, ours[40]{};
    int a = 0, b = 0;
    for (; a < 40 && im.of(c.Rip) && c.Rsp >= s.from && c.Rsp + 8 < s.to; a++) {
      theirs[a] = c.Rip;
      DWORD64 base = 0, frame;
      void* data;
      auto* f = RtlLookupFunctionEntry(c.Rip, &base, nullptr);
      if (!f) { memcpy(&c.Rip, reinterpret_cast<void*>(c.Rsp), 8), c.Rsp += 8; continue; }
      RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &data, &frame, nullptr);
    }
    ResumeThread(h);
    if (!im.of(g.rip)) { outside++; continue; }  // on Wine's side of a system call: another stack
    for (; b < 40; b++) {
      ours[b] = g.rip;
      if (!im.of(g.rip) || !unwind_step(im, s, g, !b)) { b++; break; }
    }
    all++, longest = std::max(longest, a);
    // Theirs may end with frames of the system that aren't among our images.
    // In some of GCC's epilogues, which aren't as the system wants them, both lose their way at the same frame.
    bool eq = b >= std::min(a, 3);
    for (int i = 0; i < std::min(a, b) && im.of(theirs[i]); i++) eq &= theirs[i] == ours[i];
    same += eq;
    if (!eq && all - same < 3) { printf("      theirs/ours:"); for (int i = 0; i < 8; i++) printf(" %llx/%llx", (unsigned long long)theirs[i], (unsigned long long)ours[i]); puts(""); }
  }
  stop = true;
  WaitForSingleObject(h, 5000);
  printf("ok    %d of %d stacks walked as the system does, up to %d frames; %d taken inside Wine\n", same, all, longest, outside);
  CHECK(all > 1000 && same >= all * 99 / 100 && longest >= 7);
}

// ---- a run

static std::atomic<bool> pair{true}, done{false};
// What really passed, as this machine may be busy: milliseconds in all, by place.
static double took[4];
static int updates;
struct Took { double* to; double t = now(); ~Took() { *to += now() - t; } };
[[gnu::noinline]] void culling(double ms) { burn(ms); sink = sink + 1; }
[[gnu::noinline]] void waiting(DWORD ms) { Took t{&took[2]}; Sleep(ms); sink = sink + 1; }
[[gnu::noinline]] void world(double ms, DWORD wait) { culling(ms * .75); burn(ms * .25); if (wait) waiting(wait); sink = sink + 1; }
static DWORD WINAPI renderer(void*) {
  while (!done) {
    {
      ProfPart f(Part::frame);
      burn(1);
      if (pair) {
        ProfPart both(Part::pair);
        { ProfPart p(Part::first); Took t{&took[0]}; world(4, 0); }
        burn(.5);
        { ProfPart p(Part::second); Took t{&took[1]}; world(8, 5); }
      } else {
        ProfPart p(Part::mono);
        world(4, 0);
      }
      { ProfPart h(Part::hud); burn(1); }
    }
    burn(2);
    updates++;
  }
  return 0;
}
static DWORD WINAPI worker(void*) { while (!done) burn(1), Sleep(1); return 0; }

static std::string read(const char* n) { std::ifstream f(n); std::stringstream s; s << f.rdbuf(); return s.str(); }
// The numbers of the first line that has `what`
static std::vector<double> numbers(const std::string& t, const std::string& what) {
  std::vector<double> v;
  size_t at = t.find(what);
  if (at == std::string::npos) return v;
  size_t from = t.rfind('\n', at) + 1, to = t.find('\n', at);
  std::string l = t.substr(from, to - from), c;
  for (char& x : l) if (x == '(' || x == ')') x = ' ';
  if (at == from) l = l.substr(what.size());
  std::istringstream s(l);
  for (double d; s >> d;) v.push_back(d);
  return v;
}
static bool about(double a, double b, double off) { if (std::fabs(a - b) <= off) return true; printf("      %.2f, wanted %.2f\n", a, b); return false; }
static std::string rva(void* f) { char b[40]; snprintf(b, sizeof b, " 0x%llx\n", (unsigned long long)((uint8_t*)f - (uint8_t*)GetModuleHandleW(nullptr))); return b; }

static std::string run(const char* name) {
  std::string n = name;
  CHECK(prof_start(3, std::wstring(n.begin(), n.end())));
  CHECK(!prof_start(3, L"other.txt"));
  for (int i = 0; i < 100 && prof_status() == "busy"; i++) Sleep(100);
  printf("ok    %s\n", prof_status().c_str());
  CHECK(prof_status().rfind("ok: ", 0) == 0);
  return read(name);
}

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  CHECK(!prof_start(0, L"x") && !prof_start(61, L"x") && prof_status() == "never" && !g_prof_on);
  against_system();
  HANDLE r = CreateThread(nullptr, 0, renderer, nullptr, 0, nullptr);
  for (int i = 0; i < 3; i++) CreateThread(nullptr, 0, worker, nullptr, 0, nullptr);
  Sleep(100);
  memset(took, 0, sizeof took), updates = 0;
  std::string t = run("three.txt");
  const double first = took[0] / updates, second = took[1] / updates, wait = took[2] / updates;
  printf("ok    by the test's own clock: %.2f, %.2f ms, of it waiting %.2f\n", first, second, wait);
  if (auto v = numbers(t, "1st eye   "); v.size() >= 4) CHECK(about(v[0], first, .3) && about(v[1], 0, .4)); else CHECK(!"1st eye");
  if (auto v = numbers(t, "2nd eye   "); v.size() >= 4) CHECK(about(v[0], second, .5) && about(v[1], wait, .8) && v[3] < v[2] * .05); else CHECK(!"2nd eye");
  if (auto v = numbers(t, "between   "); v.size() >= 4) CHECK(about(v[0], .5, .3)); else CHECK(!"between");
  if (auto v = numbers(t, "outside   "); v.size() >= 4) CHECK(about(v[0], 2, .5)); else CHECK(!"outside");
  // In the tree: world, below it culling with three quarters of what isn't waiting.
  if (auto v = numbers(t, rva((void*)world)); v.size() >= 6) CHECK(about(v[2], first, .5) && about(v[4], second, .8)); else CHECK(!"world");
  if (auto v = numbers(t, rva((void*)culling)); v.size() >= 6) CHECK(about(v[2], first * .75, .5) && about(v[4], (second - wait) * .75, .8) && about(v[5], 0, .4)); else CHECK(!"culling");
  if (auto v = numbers(t, rva((void*)waiting)); v.size() >= 6) CHECK(about(v[4], wait, .8) && about(v[5], v[4], .3)); else CHECK(!"waiting");
  CHECK(t.find("<- the renderer's") != std::string::npos);
  pair = false;
  Sleep(100);
  t = run("mono.txt");
  if (auto v = numbers(t, "2D world  "); v.size() >= 4) CHECK(about(v[0], 4, .8)); else CHECK(!"2D world");
  CHECK(numbers(t, "2nd eye   ").empty());
  if (auto v = numbers(t, "outside   "); v.size() >= 4) CHECK(v[3] < v[2] * .1); else CHECK(!"outside");
  done = true;
  WaitForSingleObject(r, 5000);
  CHECK(!g_prof_on);
  if (fails) puts(t.c_str());
  puts(fails ? "FAILED" : "PASSED");
  return fails != 0;
}
