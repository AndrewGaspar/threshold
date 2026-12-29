// A small Quiver for src/core/quiver.cpp: a pipe server in this process greets the mod as Quiver does, checks what it
// announces, sends `set` messages and checks that they end in the config's listeners. Real code under test:
// core/quiver.cpp, core/config.cpp and the SDK. No game, no Quiver. Messages: 4 bytes of length, then JSON (SDK).
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

#include "core/config.h"
#include "core/log.h"
#include "core/quiver.h"

namespace {
int g_failed = 0;
void check(bool ok, const std::string& what) {
  printf("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
  if (!ok) g_failed++;
}

HANDLE g_pipe = INVALID_HANDLE_VALUE;
bool io(bool write, void* p, DWORD n, DWORD ms) {
  while (n) {
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DWORD done = 0;
    BOOL ok = write ? WriteFile(g_pipe, p, n, &done, &ov) : ReadFile(g_pipe, p, n, &done, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
      if (WaitForSingleObject(ov.hEvent, ms) != WAIT_OBJECT_0) CancelIo(g_pipe);
      ok = GetOverlappedResult(g_pipe, &ov, &done, TRUE);
    }
    CloseHandle(ov.hEvent);
    if (!ok || !done) return false;
    p = static_cast<char*>(p) + done, n -= done;
  }
  return true;
}
void send(const std::string& s) {
  DWORD n = DWORD(s.size());
  std::string f(reinterpret_cast<char*>(&n), 4);
  f += s;
  io(true, f.data(), DWORD(f.size()), 2000);
}
// The next message of type `t`, or "" after 5 s.
std::string expect(const char* t) {
  const std::string want = std::string("{\"t\":\"") + t + "\"";
  for (ULONGLONG end = GetTickCount64() + 5000; GetTickCount64() < end;) {
    DWORD n = 0;
    if (!io(false, &n, 4, 5000) || n > (1u << 20)) return "";
    std::string s(n, 0);
    if (!io(false, s.data(), n, 5000)) return "";
    if (s.compare(0, want.size(), want) == 0) return s;
  }
  return "";
}
void listen(const wchar_t* name) {
  g_pipe = CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 65536, 65536, 0, nullptr);
}
bool accept() {
  OVERLAPPED ov{};
  ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  bool ok = ConnectNamedPipe(g_pipe, &ov) || GetLastError() == ERROR_PIPE_CONNECTED;
  if (!ok && GetLastError() == ERROR_IO_PENDING) ok = WaitForSingleObject(ov.hEvent, 15000) == WAIT_OBJECT_0;
  return ok;
}
void hang_up() { DisconnectNamedPipe(g_pipe), CloseHandle(g_pipe); }

std::mutex g_mu;
std::vector<std::string> g_heard;  // "id=value", as the features' listeners get them
std::string heard() {
  std::lock_guard lk(g_mu);
  std::string s;
  for (auto& h : g_heard) s += (s.empty() ? "" : " ") + h;
  g_heard.clear();
  return s;
}
const char* kWelcome =
    "{\"t\":\"welcome\",\"proto\":3,\"caps\":[\"options\",\"metrics\"],\"values\":{\"dlss.render_scale\":{\"text\":\"quality\",\"json\":\"\\\"quality\\\"\"}}}";
const char* kIds = "\"ids\":[\"dlss.render_scale\",\"fg.active\",\"stereo.separation\"]";
}  // namespace

int main() {
  using namespace th;
  setvbuf(stdout, nullptr, _IONBF, 0);
  wchar_t name[64];
  swprintf(name, 64, L"\\\\.\\pipe\\threshold-set-test-%lu", GetCurrentProcessId());
  SetEnvironmentVariableW(L"QUIVER_MODS_PIPE", name);
  listen(name);
  log_init();
  cfg_listen("", [](const std::string& id, const std::string& v) {
    std::lock_guard lk(g_mu);
    g_heard.push_back(id + "=" + v);
  });
  config_init();
  check(heard() == "dlss.render_scale=game", "threshold.ini read");
  quiver_init();
  quiver_live({"dlss.render_scale", "fg.active", "stereo.separation"});
  quiver_stereo_layout("hsbs");

  check(accept(), "the mod connects");
  check(expect("hello").find("\"mod\":\"") != std::string::npos, "hello");
  send(kWelcome);
  std::string o = expect("options");
  check(o.find(kIds) != std::string::npos, "announced: " + o);
  std::string st = expect("stereo");
  check(st.find("\"layout\":\"hsbs\"") != std::string::npos, "layout: " + st);
  std::string h = heard();
  check(h == "dlss.render_scale=quality", "the profile's value at connect: " + h);

  send("{\"t\":\"set\",\"seq\":1,\"values\":{\"dlss.render_scale\":{\"text\":\"performance\",\"json\":\"\\\"performance\\\"\"}}}");
  std::string a = expect("ack");
  check(a == "{\"t\":\"ack\",\"seq\":1}", "one value acknowledged, not refused: " + a);
  h = heard();
  check(h == "dlss.render_scale=performance" && cfg_str("dlss.render_scale") == "performance", "applied: " + h);

  send("{\"t\":\"set\",\"seq\":2,\"values\":{\"dlss.render_scale\":{\"text\":\"performance\"},\"fg.active\":{\"text\":\"0\",\"json\":\"false\"},"
       "\"stereo.separation\":{\"text\":\"20.5\",\"json\":\"20.5\"}}}");
  a = expect("ack");
  h = heard();
  check(a == "{\"t\":\"ack\",\"seq\":2}" && h == "fg.active=0 stereo.separation=20.5", "three values, the unchanged one not applied again: " + h);

  hang_up();
  listen(name);
  check(accept(), "the mod reconnects");
  expect("hello");
  send(kWelcome);
  check(expect("options").find(kIds) != std::string::npos, "announced again");
  check(expect("stereo").find("\"layout\":\"hsbs\"") != std::string::npos, "layout again");
  printf(g_failed ? "%d FAILED\n" : "all passed\n", g_failed);
  fflush(stdout);
  TerminateProcess(GetCurrentProcess(), g_failed ? 1 : 0);
}
