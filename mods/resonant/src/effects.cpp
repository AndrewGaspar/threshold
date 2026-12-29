#include "effects.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <numeric>
#include <unordered_map>

#include "core/config.h"
#include "game.h"

namespace aberrant {
namespace {

using namespace th;

std::atomic<bool> g_once{false};  // on, it takes the picture itself along: both halves show the first eye (LAB.md)
std::atomic<uint32_t> g_repeated{0}, g_lost{0}, g_held{0}, g_mixed{0};

template <typename T>
T get(const void* p, size_t off) {
  T v;
  memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v);
  return v;
}

// What a command writes. `lasting`: textures and buffers that keep their contents from frame to frame, by the
// index in the resource table; `passing`: something of this render only (or something we can't tell).
struct Writes {
  std::vector<uint32_t> lasting;
  bool passing = false;
};
enum class Kind { other, dispatch, swap, clear, draw };

// A handle is {u16 index, u16 generation}; index 0 is none.
void add_handle(uint32_t handle, Writes& w) {
  const uint32_t index = handle & 0xffff;
  if (!index) return;
  auto* table = global<uint8_t*>(kGfxResources);
  if (!table || index >= get<uint32_t>(table, kGfxCount)) return void(w.passing = true);
  const uint8_t* r = get<uint8_t*>(table, kGfxEntries) + size_t(index) * kGfxEntrySize;
  if (get<uint16_t>(r, kGfxGeneration) != handle >> 16) return void(w.passing = true);
  const uint8_t type = get<uint8_t>(r, kGfxType);
  const bool lasting = type == kGfxBuffer || (type == kGfxTexture && get<uint32_t>(r, kGfxTextureLife) == 1) ||
                       (type == kGfxDepth && get<uint32_t>(r, kGfxDepthLife) == 1);
  if (lasting) w.lasting.push_back(index);
  else w.passing = true;
}

// A compute dispatch's parameters: {pointer, u64 count} of {u32 name, u8 type, pointer to the value}.
void add_parameters(const uint8_t* params, Writes& w) {
  auto* p = get<const uint8_t*>(params, 0);
  const uint64_t n = get<uint64_t>(params, 8);
  if (n > 256) return void(w.passing = true);
  for (uint64_t i = 0; i < n; i++, p += 16) {
    const int32_t name = get<int32_t>(p, 0);
    if (name < 0 || name >= kNameLimit) return void(w.passing = true);
    const uint32_t kind = global<uint32_t>(kNameKinds + 4 * uintptr_t(name));
    if (kind != 5 && kind != 6 && kind != 7) continue;  // read only
    const uint8_t type = p[4];
    if (type == 0x0d || type == 0x0e) add_handle(get<uint32_t>(get<const uint8_t*>(p, 8), 0), w);
    else w.passing = true;
  }
}

Kind classify(const uint8_t* c, Writes& w) {
  const uintptr_t vt = get<uintptr_t>(c, 0) - game_image().base;
  switch (vt) {
    case kCmdDispatch:
    case kCmdIndirect:
      add_parameters(c + 0x98, w);
      return Kind::dispatch;
    case kCmdDispatches: {
      const uint32_t n = get<uint32_t>(c, 0x290);
      if (n > 64) return w.passing = true, Kind::dispatch;
      for (uint32_t i = 0; i < n; i++) add_parameters(get<uint8_t*>(c, 0x90 + 8 * size_t(i)) + 8, w);
      return Kind::dispatch;
    }
    case kCmdSwapTexture:
    case kCmdSwapDepth:
      add_handle(get<uint32_t>(c, 0x90), w), add_handle(get<uint32_t>(c, 0x94), w);
      return Kind::swap;
    case kCmdClearTexture:
    case kCmdClearDepth:
      add_handle(get<uint32_t>(c, 0x90), w);
      return Kind::clear;
    case kCmdDrawToTexture:
      // The colour target, else the engine's own one, else a depth buffer. Beside a colour target, depth is for testing.
      for (size_t at : {0x290, 0x294, 0x298, 0x29c})
        if (get<uint16_t>(c, at)) return add_handle(get<uint32_t>(c, at), w), Kind::draw;
      return Kind::draw;
  }
  return Kind::other;
}

// The commands without those that only carry a lasting texture or buffer one step on: compute dispatches,
// swaps, and drawing on top of what was there. Both eyes then use the first one's step. What is cleared and drawn
// anew stays (it may be of the eye's view), and so does all that shares an output with a command that
// also writes something of this render only, which the second eye needs for itself.
std::vector<uint8_t*> without_steps(const std::vector<uint8_t*>& all) {
  struct Command {
    Kind kind;
    Writes w;
  };
  std::vector<Command> cs(all.size());
  std::unordered_map<uint32_t, size_t> nodes;  // resource -> node
  std::vector<size_t> up;
  auto find = [&](size_t n) {
    while (up[n] != n) n = up[n] = up[up[n]];
    return n;
  };
  auto node = [&](uint32_t r) {
    auto [it, fresh] = nodes.try_emplace(r, up.size());
    if (fresh) up.push_back(it->second);
    return it->second;
  };
  std::vector<uint32_t> cleared;
  for (size_t i = 0; i < all.size(); i++) {
    cs[i].kind = classify(all[i], cs[i].w);
    if (cs[i].kind == Kind::clear) cleared.insert(cleared.end(), cs[i].w.lasting.begin(), cs[i].w.lasting.end());
    for (uint32_t r : cs[i].w.lasting) up[find(node(r))] = find(node(cs[i].w.lasting[0]));
  }
  std::vector<uint8_t> step(up.size()), mixed(up.size());
  for (const Command& c : cs) {
    if (c.w.lasting.empty()) continue;
    const size_t g = find(node(c.w.lasting[0]));
    mixed[g] |= c.w.passing;
    bool s = c.kind == Kind::dispatch || c.kind == Kind::swap;
    if (c.kind == Kind::draw)
      for (uint32_t r : c.w.lasting) s |= std::find(cleared.begin(), cleared.end(), r) == cleared.end();
    step[g] |= s;
  }
  std::vector<uint8_t*> keep;
  for (size_t i = 0; i < all.size(); i++) {
    const Command& c = cs[i];
    const size_t g = c.w.lasting.empty() ? 0 : find(node(c.w.lasting[0]));
    if (!c.w.lasting.empty() && step[g] && !mixed[g]) {
      g_held++;
      continue;
    }
    if (!c.w.lasting.empty() && step[g]) g_mixed++;
    keep.push_back(all[i]);
  }
  return keep;
}

}  // namespace

Effects::Effects(void* renderer) : engine_(get<uint8_t*>(renderer, kSelfEffects)) {
  if (!engine_) return;
  for (int i = 0; i < 3; i++) lists_[i] = get<EngineList>(engine_, kEffectLists[i]);
  auto** c = static_cast<uint8_t**>(lists_[0].list);
  commands_.assign(c, c + lists_[0].count);
  for (uint32_t i = 0; i < lists_[2].count; i++) particles_.push_back(get<uint32_t>(particle(i), kParticleCount));
}

void Effects::again() const {
  if (!engine_ || !(lists_[0].count | lists_[1].count | lists_[2].count)) return;
  for (int i = 0; i < 3; i++) {
    EngineList now = get<EngineList>(engine_, kEffectLists[i]);
    if (now.count || now.list != lists_[i].list) {  // not emptied, or moved: not what we know
      g_lost++;
      return;
    }
  }
  for (uint32_t i = 0; i < lists_[2].count; i++) memcpy(particle(i) + kParticleCount, &particles_[i], 4);
  uint32_t counts[3] = {lists_[0].count, lists_[1].count, lists_[2].count};
  if (g_once && counts[0]) {
    auto keep = without_steps(commands_);
    memcpy(lists_[0].list, keep.data(), keep.size() * sizeof keep[0]);
    counts[0] = uint32_t(keep.size());
  }
  for (int i = 0; i < 3; i++) memcpy(engine_ + kEffectLists[i] + 8, &counts[i], 4);
  g_repeated++;
}

void effects_register() {
  cfg_listen("stereo.", [](const std::string& id, const std::string& v) {
    if (id == "stereo.effects_once") g_once = v == "1" || v == "true" || v == "on" || v == "yes";
  });
}

std::string effects_json() {
  char b[160];
  snprintf(b, sizeof b, "{\"repeated\":%u,\"lost\":%u,\"steps_held\":%u,\"steps_mixed\":%u}", g_repeated.load(), g_lost.load(),
           g_held.load(), g_mixed.load());
  return b;
}

}  // namespace aberrant
