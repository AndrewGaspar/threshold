#include "profile.h"

#include <tlhelp32.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <vector>

#include "unwind.h"

namespace overlap {

std::atomic<bool> g_prof_on{false};

namespace {

constexpr int kParts = int(Part::count);
const char* const kNames[kParts] = {"outside", "frame", "2D world", "between", "1st eye", "2nd eye", "HUD", "end", "present"};

// ---- the renderer's thread: which part it is in. Written by it alone, read while it is stopped (or after the run)
std::atomic<unsigned> g_run{0};
std::atomic<DWORD> g_renderer{0};
std::atomic<int> g_part{0};
std::atomic<const void*> g_top{nullptr};  // the stack above this belongs to our hook and its callers
const NT_TIB* g_tib = nullptr;
int64_t g_since, g_time[kParts];
uint64_t g_entered[kParts];

int64_t ticks() {
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return t.QuadPart;
}
void to(int part, const void* top) {
  const int64_t now = ticks();
  g_time[g_part.load(std::memory_order_relaxed)] += now - g_since;
  g_since = now;
  g_part.store(part, std::memory_order_relaxed), g_top.store(top, std::memory_order_relaxed);
}

}  // namespace

bool ProfPart::enter(Part p) {
  DWORD none = 0;
  const DWORD me = GetCurrentThreadId();
  if (p == Part::frame && !g_renderer) {
    // Set before the sampler sees the thread.
    g_tib = reinterpret_cast<NT_TIB*>(NtCurrentTeb());
    g_part = int(Part::outside), g_top = g_tib->StackBase, g_since = ticks();
    g_renderer.compare_exchange_strong(none, me);
  }
  if (g_renderer != me) return false;
  run_ = g_run, before_ = g_part, top_ = g_top;
  g_entered[int(p)]++;
  to(int(p), this);
  return true;
}

void ProfPart::leave() {
  if (g_prof_on && run_ == g_run) to(before_, top_);
}

namespace {

// ---- the sampler

struct Node {
  int parent = -1;
  uint64_t fn = 0;
  uint32_t all[kParts]{}, waits[kParts]{};
};
struct Self {
  uint32_t all[kParts]{}, waits[kParts]{};
};
struct Run {
  unsigned seconds = 0;
  std::wstring file;
  Images images;
  std::vector<std::pair<uint64_t, uint64_t>> waits;  // ntdll's waiting calls
  std::vector<Node> nodes;
  std::map<std::pair<int, uint64_t>, int> children;
  std::map<uint64_t, Self> self, others;  // the game's innermost function, renderer's thread and the rest
  uint32_t samples[kParts]{}, waiting[kParts]{}, lost[kParts]{}, elsewhere[kParts]{};
  uint32_t other_samples[kParts]{}, other_waiting[kParts]{}, failed = 0;
};

constexpr size_t kStack = 128 << 10;
alignas(16) uint8_t g_stack[kStack];
CONTEXT g_context;

struct Other {
  DWORD id = 0;
  HANDLE h = nullptr;
  const NT_TIB* tib = nullptr;
  uint64_t user = 0, kernel = 0;
  std::string name;
};

// Between SuspendThread and ResumeThread nothing may take a lock: the thread could hold it. So only copies are made, of what lies on the
// thread's own stack in use: on Wine's side of a system call the registers are those of another stack, of which nothing is read.
bool grab(HANDLE h, const NT_TIB* tib, bool renderer, Regs* g, StackCopy* s, int* part) {
  g_context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
  if (SuspendThread(h) == DWORD(-1)) return false;
  const bool ok = GetThreadContext(h, &g_context);  // fails for a thread that has ended, whose TIB is gone too
  *part = g_part.load(std::memory_order_relaxed);
  size_t n = 0;
  if (ok && tib) {
    const uint64_t low = reinterpret_cast<uint64_t>(tib->StackLimit), high = reinterpret_cast<uint64_t>(tib->StackBase);
    const uint64_t top = renderer ? reinterpret_cast<uint64_t>(g_top.load(std::memory_order_relaxed)) : high;
    if (g_context.Rsp >= low && g_context.Rsp < top && top <= high)
      memcpy(g_stack, reinterpret_cast<void*>(g_context.Rsp), n = std::min<size_t>(renderer ? kStack : 16 << 10, top - g_context.Rsp));
  }
  ResumeThread(h);
  if (!ok) return false;
  memcpy(g->r, &g_context.Rax, sizeof g->r);
  g->rip = g_context.Rip;
  *s = {g_stack, g_context.Rsp, g_context.Rsp + n};
  return true;
}

uint64_t cpu(HANDLE h, uint64_t* kernel) {
  FILETIME c, e, k{}, u{};
  GetThreadTimes(h, &c, &e, &k, &u);
  auto n = [](FILETIME f) { return uint64_t(f.dwHighDateTime) << 32 | f.dwLowDateTime; };
  *kernel = n(k);
  return n(u);
}

std::vector<Other> threads() {
  std::vector<Other> v;
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  THREADENTRY32 t{};
  t.dwSize = sizeof t;
  using Name = HRESULT(WINAPI*)(HANDLE, PWSTR*);
  static auto name = reinterpret_cast<Name>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "GetThreadDescription")));
  struct Basic { LONG status; void* teb; HANDLE ids[2]; ULONG_PTR mask; LONG a, b; };
  using Query = LONG(WINAPI*)(HANDLE, int, void*, ULONG, ULONG*);
  static auto query = reinterpret_cast<Query>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationThread")));
  for (BOOL ok = Thread32First(snap, &t); ok; ok = Thread32Next(snap, &t)) {
    if (t.th32OwnerProcessID != GetCurrentProcessId() || t.th32ThreadID == GetCurrentThreadId()) continue;
    HANDLE h = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, t.th32ThreadID);
    if (!h) continue;
    Other o;
    o.id = t.th32ThreadID, o.h = h;
    Basic b{};
    if (query && query(h, 0, &b, sizeof b, nullptr) >= 0 && b.teb) o.tib = static_cast<NT_TIB*>(b.teb);
    if (PWSTR w = nullptr; name && SUCCEEDED(name(h, &w)) && w) {
      for (PWSTR p = w; *p; p++) o.name += *p < 128 ? char(*p) : '?';
      LocalFree(w);
    }
    o.user = cpu(h, &o.kernel);
    v.push_back(o);
  }
  CloseHandle(snap);
  return v;
}

bool is_wait(const Run& r, uint64_t rip) {
  for (auto& [from, to] : r.waits)
    if (rip >= from && rip < to) return true;
  return false;
}

// Outermost function first. `game` = the innermost function of the exe.
bool walk(const Run& r, Regs g, const StackCopy& s, uint64_t slack, std::vector<uint64_t>* path, uint64_t* game) {
  const uint64_t exe = reinterpret_cast<uint64_t>(GetModuleHandleW(nullptr));
  *game = 0;
  path->clear();
  bool whole = false;
  for (int i = 0; i < 200; i++) {
    const uint64_t fn = function_of(r.images, i ? g.rip - 1 : g.rip);
    if (!fn) { whole = i && !g.rip; break; }  // 0: the thread's start
    path->push_back(fn);
    if (!*game && r.images.of(fn)->base == exe) *game = fn;
    if (!unwind_step(r.images, s, g, !i)) { whole = s.to - g.r[4] < slack || g.r[4] >= s.to; break; }
  }
  std::reverse(path->begin(), path->end());
  return whole;
}

constexpr int kDepth = 14;

void count_renderer(Run& r, int part, const Regs& g, const StackCopy& s) {
  static std::vector<uint64_t> path;
  uint64_t game;
  const bool wait = is_wait(r, g.rip), whole = walk(r, g, s, 0x1000, &path, &game);
  r.samples[part]++, r.waiting[part] += wait;
  if (!game) r.elsewhere[part]++;
  else r.self[game].all[part]++, r.self[game].waits[part] += wait;
  if (!whole) { r.lost[part]++; return; }  // without its outer end it has no place in the tree
  // Our own hook and what is between it and the game's function (MinHook's jump) are the first: they stay, as one level each.
  int at = -1;
  for (size_t i = 0; i < path.size() && i < kDepth; i++) {
    auto [it, fresh] = r.children.try_emplace({at, path[i]}, int(r.nodes.size()));
    if (fresh) r.nodes.emplace_back(), r.nodes.back().parent = at, r.nodes.back().fn = path[i];
    at = it->second;
    r.nodes[at].all[part]++, r.nodes[at].waits[part] += wait;
  }
}

std::string where(uint64_t a) {
  HMODULE m = nullptr;
  wchar_t w[MAX_PATH] = L"?";
  if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(a), &m)) GetModuleFileNameW(m, w, MAX_PATH);
  const wchar_t* n = wcsrchr(w, L'\\');
  n = n ? n + 1 : w;
  char b[128];
  if (m == GetModuleHandleW(nullptr)) snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(a - reinterpret_cast<uint64_t>(m)));
  else snprintf(b, sizeof b, "%ls+0x%llx", n, static_cast<unsigned long long>(a - reinterpret_cast<uint64_t>(m)));
  return b;
}

constexpr int kWorlds[] = {int(Part::mono), int(Part::first), int(Part::second)};

void report(Run& r, std::vector<Other>& others, uint64_t span_100ns) {
  FILE* f = _wfopen(r.file.c_str(), L"w");
  if (!f) return;
  LARGE_INTEGER hz;
  QueryPerformanceFrequency(&hz);
  const double updates = std::max<double>(1, double(g_entered[int(Part::frame)]));
  auto ms = [&](int p) { return 1000. * double(g_time[p]) / double(hz.QuadPart) / updates; };
  // A count of samples in a part, as milliseconds of an update
  auto share = [&](uint32_t n, int p) { return r.samples[p] ? ms(p) * n / r.samples[p] : 0.; };
  double total = 0;
  for (int p = 0; p < kParts; p++) total += ms(p);
  fprintf(f, "%.0f updates in %u s; %.2f ms an update; samples that failed %u\n", updates, r.seconds, total, r.failed);
  fprintf(f, "\nParts of an update on the renderer's thread, each without what is inside it\n%-10s%9s%10s%9s%8s\n", "", "ms", "waiting", "samples", "lost");
  for (int p = 0; p < kParts; p++)
    if (g_entered[p] || !p) fprintf(f, "%-10s%9.2f%10.2f%9u%8u\n", kNames[p], ms(p), share(r.waiting[p], p), r.samples[p], r.lost[p]);
  fprintf(f, "\nInside the world render: ms an update, waiting in brackets; from 0.10 ms. Plain numbers are functions of the game (RVA)\n%14s%14s%14s\n", "2D", "1st eye", "2nd eye");
  std::vector<std::vector<int>> kids(r.nodes.size() + 1);
  for (size_t i = 0; i < r.nodes.size(); i++) kids[r.nodes[i].parent + 1].push_back(int(i));
  auto weight = [&](const Node& n) { double w = 0; for (int p : kWorlds) w = std::max(w, share(n.all[p], p)); return w; };
  auto print = [&](auto& self, int at, int depth) -> void {
    auto& k = kids[at + 1];
    std::sort(k.begin(), k.end(), [&](int a, int b) { return weight(r.nodes[a]) > weight(r.nodes[b]); });
    for (int i : k) {
      const Node& n = r.nodes[i];
      if (weight(n) < .1) continue;
      for (int p : kWorlds) fprintf(f, "%6.2f (%5.2f)", share(n.all[p], p), share(n.waits[p], p));
      fprintf(f, " %*s%s\n", depth * 2, "", where(n.fn).c_str());
      self(self, i, depth + 1);
    }
  };
  print(print, -1, 0);
  auto flat = [&](const std::map<uint64_t, Self>& m, const uint32_t* all, bool time) {
    std::vector<std::pair<double, uint64_t>> v;
    auto value = [&](uint32_t n, int p) { return time ? share(n, p) : all[p] ? 100. * n / all[p] : 0.; };
    for (auto& [fn, s] : m) {
      double w = 0;
      for (int p : kWorlds) w = std::max(w, value(s.all[p], p));
      if (w >= (time ? .05 : .5)) v.push_back({w, fn});
    }
    std::sort(v.rbegin(), v.rend());
    for (size_t i = 0; i < v.size() && i < 40; i++) {
      const Self& s = m.at(v[i].second);
      for (int p : kWorlds) fprintf(f, "%6.2f (%5.2f)", value(s.all[p], p), value(s.waits[p], p));
      fprintf(f, " %s\n", where(v[i].second).c_str());
    }
  };
  fprintf(f, "\nThe same by the game's innermost function (what it calls outside the game counts for it)\n");
  flat(r.self, r.samples, true);
  fprintf(f, "\nThe other threads while the renderer's is in that part: %% of their samples, waiting in brackets\n");
  for (int p : kWorlds) fprintf(f, "%6u (%5.1f)", r.other_samples[p], r.other_samples[p] ? 100. * r.other_waiting[p] / r.other_samples[p] : 0.);
  fprintf(f, " all: samples (%% waiting)\n");
  flat(r.others, r.other_samples, false);
  fprintf(f, "\nProcessor time by thread, ms an update\n%8s%8s%8s%8s\n", "user", "kernel", "busy %", "id");
  struct Line { double user, kernel; const Other* o; };
  std::vector<Line> lines;
  double user = 0, kernel = 0;
  for (auto& o : others) {
    uint64_t k, u = cpu(o.h, &k);
    lines.push_back({double(u - o.user) / 1e4 / updates, double(k - o.kernel) / 1e4 / updates, &o});
    user += lines.back().user, kernel += lines.back().kernel;
  }
  std::sort(lines.begin(), lines.end(), [](auto& a, auto& b) { return a.user + a.kernel > b.user + b.kernel; });
  fprintf(f, "%8.2f%8.2f%8.0f     all\n", user, kernel, (user + kernel) * updates * 1e4 / double(span_100ns) * 100);
  for (size_t i = 0; i < lines.size() && i < 45; i++)
    if (auto& l = lines[i]; l.user + l.kernel > .02)
      fprintf(f, "%8.2f%8.2f%8.0f%8lu %s%s\n", l.user, l.kernel, (l.user + l.kernel) * updates * 1e4 / double(span_100ns) * 100, l.o->id, l.o->name.c_str(),
              l.o->id == g_renderer ? " <- the renderer's" : "");
  fclose(f);
}

SRWLOCK g_lock = SRWLOCK_INIT;
std::string g_status = "never";
std::atomic<bool> g_busy{false};
void status(std::string s) {
  AcquireSRWLockExclusive(&g_lock);
  g_status = std::move(s);
  ReleaseSRWLockExclusive(&g_lock);
}

DWORD WINAPI sampler(void* p) {
  std::unique_ptr<Run> r(static_cast<Run*>(p));
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, GetCurrentProcessId());
  MODULEENTRY32W m{};
  m.dwSize = sizeof m;
  for (BOOL ok = Module32FirstW(snap, &m); ok; ok = Module32NextW(snap, &m)) r->images.add(m.modBaseAddr);
  CloseHandle(snap);
  HMODULE nt = GetModuleHandleW(L"ntdll.dll");
  for (const char* n : {"NtWaitForSingleObject", "NtWaitForMultipleObjects", "NtWaitForAlertByThreadId", "NtDelayExecution", "NtYieldExecution",
                        "NtSignalAndWaitForSingleObject", "NtWaitForKeyedEvent", "NtRemoveIoCompletion", "NtRemoveIoCompletionEx"})
    if (auto a = reinterpret_cast<uint64_t>(reinterpret_cast<void*>(GetProcAddress(nt, n)))) r->waits.push_back({a, a + 0x20});
  std::vector<Other> others = threads();
  memset(g_time, 0, sizeof g_time), memset(g_entered, 0, sizeof g_entered);
  g_renderer = 0, g_run++;
  const uint64_t t0 = GetTickCount64();
  g_prof_on = true;
  while (!g_renderer && GetTickCount64() - t0 < 5000) Sleep(1);
  HANDLE renderer = nullptr;
  for (auto& o : others) if (o.id == g_renderer) renderer = o.h;
  const uint64_t start = GetTickCount64();
  size_t next = 0;
  Regs g;
  StackCopy s;
  int part;
  std::vector<uint64_t> path;
  for (unsigned n = 0; renderer && GetTickCount64() - start < r->seconds * 1000ull; n++) {
    Sleep(1);
    if (!grab(renderer, g_tib, true, &g, &s, &part)) { r->failed++; continue; }
    count_renderer(*r, part, g, s);
    if (n % 2 || others.size() < 2) continue;
    if (others[next = (next + 1) % others.size()].h == renderer) next = (next + 1) % others.size();
    if (!grab(others[next].h, others[next].tib, false, &g, &s, &part)) continue;
    uint64_t game;
    const bool wait = is_wait(*r, g.rip);
    walk(*r, g, s, 0, &path, &game);
    r->other_samples[part]++, r->other_waiting[part] += wait;
    if (game) r->others[game].all[part]++, r->others[game].waits[part] += wait;
  }
  g_prof_on = false;
  const uint64_t took = (GetTickCount64() - start) * 10000;
  Sleep(50);  // the renderer's thread may still be in to()
  if (renderer) report(*r, others, took);
  for (auto& o : others) CloseHandle(o.h);
  char b[128];
  uint32_t n = 0;
  for (uint32_t c : r->samples) n += c;
  snprintf(b, sizeof b, "%s: %llu updates, %u samples, failed %u", renderer ? "ok" : "no update came", static_cast<unsigned long long>(g_entered[int(Part::frame)]), n, r->failed);
  status(b);
  g_busy = false;
  return 0;
}

}  // namespace

bool prof_start(unsigned seconds, std::wstring file) {
  if (!seconds || seconds > 60 || g_busy.exchange(true)) return false;
  status("busy");
  auto* r = new Run;
  r->seconds = seconds, r->file = std::move(file);
  HANDLE h = CreateThread(nullptr, 0, sampler, r, 0, nullptr);
  if (!h) return delete r, g_busy = false, false;
  SetThreadPriority(h, THREAD_PRIORITY_HIGHEST);
  CloseHandle(h);
  return true;
}

std::string prof_status() {
  AcquireSRWLockShared(&g_lock);
  std::string s = g_status;
  ReleaseSRWLockShared(&g_lock);
  return s;
}

}  // namespace overlap
