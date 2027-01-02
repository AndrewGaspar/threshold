#include "record.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "core/config.h"
#include "core/log.h"

namespace aberrant {
namespace {

using namespace th;

// The file: this, then per picture {pair, ms} and its rows without padding. Little endian.
struct Header {
  char magic[8];
  uint32_t width, rows, texel, format, count, missed;
};
struct Picture {
  uint64_t pair;
  double ms;
};
struct Recording {
  Header h{};
  std::string name;
  std::vector<uint8_t> data;
};
constexpr uint32_t kMost = 1200;
constexpr size_t kMostBytes = size_t(400) << 20;

std::mutex g_mu;
std::unique_ptr<Recording> g_now;
uint32_t g_want = 0;
std::atomic<uint32_t> g_left{0};
std::string g_done;  // the last file written

std::wstring folder() {
  wchar_t b[MAX_PATH];
  const DWORD n = GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", b, MAX_PATH);
  return n && n < MAX_PATH ? std::wstring(b) + L"\\" : L"";
}
void write(std::unique_ptr<Recording> r) {
  const std::wstring path = folder() + L"rows-" + std::wstring(r->name.begin(), r->name.end()) + L".bin";
  bool ok = false;
  if (FILE* f = _wfopen(path.c_str(), L"wb")) {
    ok = fwrite(&r->h, sizeof r->h, 1, f) == 1 && fwrite(r->data.data(), 1, r->data.size(), f) == r->data.size();
    ok = !fclose(f) && ok;
  }
  TH_LOG("record: %s: %u pictures, %u missed%s", r->name.c_str(), r->h.count, r->h.missed, ok ? "" : ": NOT WRITTEN");
  if (!ok) return;
  std::lock_guard lk(g_mu);
  g_done = r->name;
}

}  // namespace

void record_register() {
  cfg_listen("debug.", [](const std::string& id, const std::string& v) {
    if (id != "debug.record") return;
    unsigned n = 0;
    char name[33] = {};
    if (sscanf(v.c_str(), "%u%*[ :]%32[a-z0-9-]", &n, name) != 2 || !n) return;
    std::lock_guard lk(g_mu);
    g_now = std::make_unique<Recording>();
    g_now->name = name;
    g_want = std::min(n, kMost), g_left = g_want;
  });
}

void record_picture(const PictureRows& p) {
  if (!g_left) return;
  std::unique_ptr<Recording> done;
  {
    std::lock_guard lk(g_mu);
    if (!g_now) return;
    Recording& r = *g_now;
    const size_t row = size_t(p.width) * p.texel;
    if (!r.h.count) {
      memcpy(r.h.magic, "ABROWS1", 8);
      r.h.width = p.width, r.h.rows = p.rows, r.h.texel = p.texel, r.h.format = p.format;
      r.data.reserve(std::min((row * p.rows + sizeof(Picture)) * g_want, kMostBytes));
    } else if (r.h.width != p.width || r.h.texel != p.texel || r.h.format != p.format) {
      r.h.missed++;  // another size in between
      return;
    }
    const Picture head{p.pair, p.ms};
    const auto* b = reinterpret_cast<const uint8_t*>(&head);
    r.data.insert(r.data.end(), b, b + sizeof head);
    for (uint32_t i = 0; i < p.rows; i++) r.data.insert(r.data.end(), p.data + size_t(p.pitch) * i, p.data + size_t(p.pitch) * i + row);
    r.h.count++;
    if (--g_left && r.data.size() + row * p.rows < kMostBytes) return;
    g_left = 0;
    done = std::move(g_now);
  }
  std::thread(write, std::move(done)).detach();
}

void record_missed() {
  if (!g_left) return;
  std::lock_guard lk(g_mu);
  if (g_now) g_now->h.missed++;
}

std::string record_json() {
  std::lock_guard lk(g_mu);
  return "{\"left\":" + std::to_string(g_left) + ",\"done\":\"" + g_done + "\"}";
}

}  // namespace aberrant
