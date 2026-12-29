#include "stereo_common/calltrace.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>

#include "core/config.h"
#include "core/lab.h"
#include "core/log.h"

namespace th::stereo_common {
namespace {

constexpr size_t kMaxOrder = 400;     // characters: an update that never ends is cut here
constexpr size_t kMaxPatterns = 200;  // distinct orders kept
constexpr size_t kMaxThreads = 26;    // threads given a letter; later ones are all "?"
constexpr size_t kMaxView = 0x400;

std::atomic<bool> g_on{false};
std::atomic<int> g_interval{5000};
std::atomic<bool> g_reporter{false};

struct Count {
  uint64_t total = 0, recent = 0, first = 0;  // recent = since the last lab_state; first = update no.
  bool logged = false;
};
struct ViewCopy {
  alignas(16) uint8_t b[kMaxView];
  MViewLayout l{};
  uint64_t n = 0;  // views seen
};

std::mutex g_mu;  // everything below
std::string g_order;
DWORD g_last_tid = 0;
bool g_cut_off = false;  // g_order reached kMaxOrder
bool g_partial = true;    // switched on in the middle of this update: not an order of its own
std::vector<DWORD> g_threads;
size_t g_threads_logged = 0;
std::map<std::string, Count> g_patterns;
uint64_t g_updates = 0, g_dropped = 0;
uint64_t g_world = 0, g_hud = 0, g_frames = 0, g_cuts = 0;  // totals
ViewCopy g_view;
std::vector<std::function<void(std::vector<std::string>&)>> g_extra;

std::string thread_letter(size_t i) { return std::string(1, i < kMaxThreads ? char('a' + i) : '?'); }

// Under g_mu. Separates calls with a space, and names the thread where it changes.
void add(const std::string& what, bool opens) {
  if (g_order.size() >= kMaxOrder) {
    if (!g_cut_off) g_order += " ...";
    g_cut_off = true;
    return;
  }
  DWORD tid = GetCurrentThreadId();
  bool changed = tid != g_last_tid;
  if (!g_order.empty() && (changed || (opens && g_order.back() != '('))) g_order += ' ';
  if (changed) {
    auto it = std::find(g_threads.begin(), g_threads.end(), tid);
    size_t i = size_t(it - g_threads.begin());
    if (it == g_threads.end() && i < kMaxThreads) g_threads.push_back(tid);
    g_order += thread_letter(i) + ":";
    g_last_tid = tid;
  }
  g_order += what;
}

std::string thread_name(DWORD tid) {
  using Fn = HRESULT(WINAPI*)(HANDLE, PWSTR*);
  static auto fn = reinterpret_cast<Fn>(
      reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "GetThreadDescription")));
  std::string out;
  HANDLE h = fn ? OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid) : nullptr;
  if (!h) return out;
  PWSTR w = nullptr;
  if (SUCCEEDED(fn(h, &w)) && w) {
    for (PWSTR p = w; *p; p++) out += *p < 0x80 && *p >= 0x20 ? char(*p) : '?';
    LocalFree(w);
  }
  CloseHandle(h);
  return out;
}

std::string fmt(const char* f, ...) __attribute__((format(gnu_printf, 1, 2)));
std::string fmt(const char* f, ...) {
  char b[1024];
  va_list ap;
  va_start(ap, f);
  vsnprintf(b, sizeof b, f, ap);
  va_end(ap);
  return b;
}

const double* at(const ViewCopy& v, int off) { return reinterpret_cast<const double*>(v.b + off); }

std::vector<std::string> view_kv(const ViewCopy& v) {
  std::string why;
  bool ok = view_check(v.b, v.l, &why);
  const double *m = at(v, v.l.view_to_world), *p = at(v, v.l.view_to_clip);
  double det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6]) + m[2] * (m[3] * m[7] - m[4] * m[6]);
  return {"view.check=" + (ok ? std::string("ok") : why),
          fmt("view.pos=%.3f %.3f %.3f", m[9], m[10], m[11]),
          fmt("view.right=%.4f %.4f %.4f", m[0], m[1], m[2]),
          fmt("view.forward=%.4f %.4f %.4f", m[6], m[7], m[8]),
          fmt("view.axes=%s-handed", det > 0 ? "left" : "right"),
          fmt("view.projection=m00 %.5f m11 %.5f m20 %.5f m21 %.5f m22 %.6g m23 %.4g m32 %.6g", p[0], p[5], p[8], p[9],
              p[10], p[11], p[14])};
}

std::string matrix_json(const double* d, int rows, int cols) {
  std::string s = "[";
  for (int i = 0; i < rows; i++) {
    s += i ? ",[" : "[";
    for (int j = 0; j < cols; j++) {
      double x = d[i * cols + j];
      s += (j ? "," : "") + (std::isfinite(x) ? fmt("%.9g", x) : std::string("null"));
    }
    s += "]";
  }
  return s + "]";
}

std::string verb_view(const std::vector<std::string>&, bool& ok) {
  ViewCopy v;
  {
    std::lock_guard lk(g_mu);
    v = g_view;
  }
  if (!v.n) {
    ok = false;
    return json_str(trace_active() ? "no world render seen yet" : "trace.enabled is 0");
  }
  std::string why;
  bool good = view_check(v.b, v.l, &why);
  return "{\"check\":" + json_str(good ? "ok" : why) + ",\"seen\":" + std::to_string(v.n) +
         ",\"view_to_world\":" + matrix_json(at(v, v.l.view_to_world), 4, 3) +
         ",\"world_to_view\":" + matrix_json(at(v, v.l.world_to_view), 4, 3) +
         ",\"view_to_clip\":" + matrix_json(at(v, v.l.view_to_clip), 4, 4) + "}";
}

std::string verb_calls(const std::vector<std::string>&, bool& ok) {
  if (!trace_active()) {
    ok = false;
    return json_str("trace.enabled is 0");
  }
  std::vector<DWORD> threads;
  std::map<std::string, Count> pats;
  std::string s;
  {
    std::lock_guard lk(g_mu);
    threads = g_threads, pats = g_patterns;
    s = fmt("{\"updates\":%llu,\"frames\":%llu,\"world\":%llu,\"hud\":%llu,\"cuts\":%llu",
            (unsigned long long)g_updates, (unsigned long long)g_frames, (unsigned long long)g_world,
            (unsigned long long)g_hud, (unsigned long long)g_cuts);
  }
  s += ",\"threads\":{";
  for (size_t i = 0; i < threads.size(); i++)
    s += (i ? "," : "") + json_str(thread_letter(i)) + ":" + json_str(fmt("%lu ", threads[i]) + thread_name(threads[i]));
  s += "},\"orders\":{";
  bool first = true;
  for (auto& [k, c] : pats) {
    s += (first ? "" : ",") + json_str(k) + ":" + std::to_string(c.total);
    first = false;
  }
  return s + "}}";
}

void report(bool summary) {
  std::vector<std::string> kv, news;
  uint64_t updates, world, hud, frames, cuts, dropped;
  static uint64_t p_updates, p_world, p_hud, p_frames, p_cuts;  // at the last call (reporter thread only)
  std::string common;
  ViewCopy v;
  std::vector<std::function<void(std::vector<std::string>&)>> extra;
  std::vector<std::pair<size_t, DWORD>> new_threads;
  {
    std::lock_guard lk(g_mu);
    for (; g_threads_logged < g_threads.size(); g_threads_logged++)
      new_threads.emplace_back(g_threads_logged, g_threads[g_threads_logged]);
    uint64_t best = 0;
    for (auto& [k, c] : g_patterns) {
      if (!c.logged) news.push_back(fmt("update %llu: ", (unsigned long long)c.first) + k);
      c.logged = true;
      if (c.recent > best) best = c.recent, common = k;
      c.recent = 0;
    }
    updates = g_updates, world = g_world, hud = g_hud, frames = g_frames, cuts = g_cuts, dropped = g_dropped;
    v = g_view;
    extra = g_extra;
  }
  for (auto& [i, tid] : new_threads)
    TH_LOG("trace: thread %s = %lu \"%s\"", thread_letter(i).c_str(), tid, thread_name(tid).c_str());
  constexpr size_t kPerReport = 10;
  for (size_t i = 0; i < news.size() && i < kPerReport; i++) TH_LOG("trace: new order, %s", news[i].c_str());
  if (news.size() > kPerReport) TH_LOG("trace: and %zu more new orders (verb `calls`)", news.size() - kPerReport);

  uint64_t du = updates - p_updates, dw = world - p_world, df = frames - p_frames;
  const char* state = !du && !df ? "not-rendering" : dw ? "rendering-world" : "rendering-no-world";
  kv.push_back(fmt("updates=%llu", (unsigned long long)updates));
  kv.push_back(fmt("last_second=updates %llu, frames %llu, world %llu, hud %llu, cuts %llu", (unsigned long long)du,
                   (unsigned long long)df, (unsigned long long)dw, (unsigned long long)(hud - p_hud),
                   (unsigned long long)(cuts - p_cuts)));
  kv.push_back("order=" + common);
  if (dropped) kv.push_back(fmt("orders_dropped=%llu", (unsigned long long)dropped));
  p_updates = updates, p_world = world, p_hud = hud, p_frames = frames, p_cuts = cuts;
  if (v.n)
    for (auto& s : view_kv(v)) kv.push_back(s);
  for (auto& fn : extra) fn(kv);
  lab_state(state, kv);
  if (!summary) return;
  TH_LOG("trace: %s", state);
  for (auto& s : kv) TH_LOG("trace:   %s", s.c_str());
}

DWORD WINAPI reporter(void*) {
  DWORD last = GetTickCount() - 3600000;
  for (;;) {
    Sleep(1000);
    if (!g_on.load()) continue;
    bool summary = GetTickCount() - last >= DWORD(g_interval.load());
    if (summary) last = GetTickCount();
    report(summary);
  }
}

void set_on(bool on) {
  if (on && !g_reporter.exchange(true)) CloseHandle(CreateThread(nullptr, 0, reporter, nullptr, 0, nullptr));
  {
    std::lock_guard lk(g_mu);
    g_partial = true;
    g_order.clear();
    g_last_tid = 0;
    g_cut_off = false;
  }
  if (g_on.exchange(on) != on) TH_LOG("trace: %s", on ? "on" : "off");
}

}  // namespace

void trace_register() {
  cfg_listen("trace.", [](const std::string& id, const std::string& v) {
    if (id == "trace.enabled") set_on(v == "1" || v == "true" || v == "on" || v == "yes");
    if (id == "trace.interval_ms") g_interval = std::max(1000, atoi(v.c_str()));
  });
  lab_verb("calls", verb_calls);
  lab_verb("view", verb_view);
}

bool trace_active() { return g_on.load(std::memory_order_relaxed); }

void trace_enter(char kind) {
  if (!trace_active()) return;
  std::lock_guard lk(g_mu);
  add(std::string(1, kind) + "(", true);
}

void trace_enter(char kind, bool world, bool hud) {
  if (!trace_active()) return;
  std::lock_guard lk(g_mu);
  g_frames++;
  g_world += world;
  g_hud += hud;
  add(std::string(1, kind) + "[" + (world ? "w" : "-") + (hud ? "h" : "-") + "](", true);
}

void trace_leave(char) {
  if (!trace_active()) return;
  std::lock_guard lk(g_mu);
  add(")", false);
}

void trace_mark(char kind) {
  if (!trace_active()) return;
  std::lock_guard lk(g_mu);
  add(std::string(1, kind), true);
}

void trace_update_end() {
  if (!trace_active()) return;
  std::lock_guard lk(g_mu);
  g_updates++;
  if (g_partial) {
    g_partial = false;
  } else if (auto it = g_patterns.find(g_order); it != g_patterns.end()) {
    it->second.total++;
    it->second.recent++;
  } else if (g_patterns.size() < kMaxPatterns) {
    g_patterns[g_order] = {1, 1, g_updates, false};
  } else {
    g_dropped++;
  }
  g_order.clear();
  g_last_tid = 0;
  g_cut_off = false;
}

void trace_cut(bool cut) {
  if (!trace_active()) return;
  std::lock_guard lk(g_mu);
  if (cut) g_cuts++;
}

void trace_view(const void* view, const MViewLayout& l) {
  if (!trace_active() || l.size <= 0 || size_t(l.size) > kMaxView) return;
  std::lock_guard lk(g_mu);
  memcpy(g_view.b, view, size_t(l.size));
  g_view.l = l;
  g_view.n++;
}

void trace_extra(std::function<void(std::vector<std::string>&)> fn) {
  std::lock_guard lk(g_mu);
  g_extra.push_back(std::move(fn));
}

}  // namespace th::stereo_common
