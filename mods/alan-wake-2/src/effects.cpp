#include "effects.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <unordered_map>

#include "engine.h"

namespace overlap {
namespace {

std::atomic<uint32_t> g_repeated{0}, g_lost{0}, g_held{0}, g_mixed{0};

// ---- commands (the filter is Aberrant's, mods/resonant/src/effects.cpp)

// What a command writes. `lasting`: textures that keep their contents from frame to frame, by the
// index in the resource table; `passing`: something of this render only (or something we can't tell).
struct Writes {
  std::vector<uint32_t> lasting;
  bool passing = false;
};
enum class Kind { other, dispatch, swap, clear, draw };

// A handle is {u16 index, u16 generation}; index 0 is none.
void add_handle(const uint8_t* engine, uint32_t handle, Writes& w) {
  const uint32_t index = handle & 0xffff;
  if (!index) return;
  if (index >= field<uint32_t>(engine, kGfxCount)) return void(w.passing = true);
  const uint8_t* r = field<uint8_t*>(engine, kGfxEntries) + size_t(index) * kGfxEntrySize;
  if (field<uint16_t>(r, kGfxGeneration) != handle >> 16) return void(w.passing = true);
  const uint8_t type = field<uint8_t>(r, kGfxType);
  const bool lasting = (type == kGfxTexture && field<uint32_t>(r, kGfxTextureLife) == 1) ||
                       (type == kGfxDepth && field<uint32_t>(r, kGfxDepthLife) == 1);
  if (lasting) w.lasting.push_back(index);
  else w.passing = true;
}

// A compute dispatch's parameters: {pointer, u64 count} of {u32 name, u8 type, pointer to the value}.
void add_parameters(const uint8_t* engine, const uint8_t* params, Writes& w) {
  auto* p = field<const uint8_t*>(params, 0);
  const uint64_t n = field<uint64_t>(params, 8);
  if (n > 256) return void(w.passing = true);
  for (uint64_t i = 0; i < n; i++, p += 16) {
    const int32_t name = field<int32_t>(p, 0);
    if (name < 0 || name >= kNameLimit) return void(w.passing = true);
    const uint32_t kind = global<uint32_t>(rva::kNameKinds + 4 * uintptr_t(name));
    if (kind != 5 && kind != 6 && kind != 7) continue;  // read only; 6 and 7 write buffers in CONTROL Resonant
    const uint8_t type = p[4];
    if (type == 0x0d || type == 0x0f) add_handle(engine, field<uint32_t>(field<const uint8_t*>(p, 8), 0), w);
    else w.passing = true;
  }
}

Kind classify(const uint8_t* engine, const uint8_t* c, Writes& w) {
  const uintptr_t vt = field<uintptr_t>(c, 0) - reinterpret_cast<uintptr_t>(global_at<uint8_t>(0));
  switch (vt) {
    case rva::kCmdDispatch:
      add_parameters(engine, c + 0x98, w);
      return Kind::dispatch;
    case rva::kCmdDispatches: {
      const uint32_t n = field<uint32_t>(c, 0x290);
      if (n > 64) return w.passing = true, Kind::dispatch;
      for (uint32_t i = 0; i < n; i++) add_parameters(engine, field<uint8_t*>(c, 0x90 + 8 * size_t(i)) + 8, w);
      return Kind::dispatch;
    }
    case rva::kCmdSwapTexture:
    case rva::kCmdSwapDepth:
      add_handle(engine, field<uint32_t>(c, 0x90), w), add_handle(engine, field<uint32_t>(c, 0x94), w);
      return Kind::swap;
    case rva::kCmdClearTexture:
    case rva::kCmdClearDepth:
      add_handle(engine, field<uint32_t>(c, 0x90), w);
      return Kind::clear;
    case rva::kCmdDrawToTexture:
      // The colour target, else the engine's own one, else a depth buffer. Beside a colour target, depth is for testing.
      for (size_t at : {0x290, 0x294, 0x298, 0x29c})
        if (field<uint16_t>(c, at)) return add_handle(engine, field<uint32_t>(c, at), w), Kind::draw;
      return Kind::draw;
  }
  return Kind::other;
}

// The commands without those that only carry a lasting texture one step on: compute dispatches,
// swaps, and drawing on top of what was there. Both eyes then use the first one's step. What is cleared and drawn
// anew stays (it may be of the eye's view), and so does all that shares an output with a command that
// also writes something of this render only, which the second eye needs for itself.
std::vector<uint8_t*> without_steps(const uint8_t* engine, const std::vector<uint8_t*>& all) {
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
    cs[i].kind = classify(engine, all[i], cs[i].w);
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

// ---- flares and queries

struct List {
  uint64_t count;
  uint8_t** data;
};

std::atomic<int> g_call{0};
std::atomic<uint32_t> g_flares{0}, g_flares_again{0}, g_draws_held{0};

// A flare takes one step per render, but notes the update it was last seen in: the second render found "not in the
// update before", emptied its samples and drew it black. Both renders now start from the same state.
struct FlareState {
  uint8_t* flare;
  uint8_t ring[16], fade[8], seen[4];
  uint32_t pixels[2];
};
std::vector<FlareState> g_states;  // of the pair in progress; the two recordings never overlap

uint32_t* pixels(uint8_t* flare, int i) {
  auto* q = field<uint8_t*>(flare, kFlareQueries[i]);
  return q ? reinterpret_cast<uint32_t*>(q + kQueryPixels) : nullptr;
}

uint64_t (*o_flares)(void*, uint64_t, List*);
uint64_t flares_hook(void* engine, uint64_t views, List* list) {
  const int call = g_call;
  if (call == 1) {
    for (uint64_t i = 0; i < list->count; i++) {
      uint8_t* f = list->data[i];
      FlareState s{f, {}, {}, {}, {}};
      memcpy(s.ring, f + kFlareRing, sizeof s.ring);
      memcpy(s.fade, f + kFlareFade, sizeof s.fade);
      memcpy(s.seen, f + kFlareSeen, sizeof s.seen);
      for (int k = 0; k < 2; k++)
        if (auto* p = pixels(f, k)) s.pixels[k] = *p;
      g_states.push_back(s);
    }
    g_flares += uint32_t(list->count);
  } else if (call == 2) {
    for (uint64_t i = 0; i < list->count; i++) {
      uint8_t* f = list->data[i];
      auto s = std::find_if(g_states.begin(), g_states.end(), [&](auto& x) { return x.flare == f; });
      if (s == g_states.end()) continue;
      memcpy(f + kFlareRing, s->ring, sizeof s->ring);
      memcpy(f + kFlareFade, s->fade, sizeof s->fade);
      memcpy(f + kFlareSeen, s->seen, sizeof s->seen);
      for (int k = 0; k < 2; k++)  // a result that arrived between the two waits for the next update's poll
        if (auto* p = pixels(f, k)) *p = s->pixels[k];
      g_flares_again++;
    }
  }
  return o_flares(engine, views, list);
}

// A query polled after it was drawn in the same update returns 0 pixels, since its begin hasn't run. So only the last
// render draws them, as many as the game would alone. The first still calls: it has to empty the command list.
uint64_t (*o_draw_queries)(void*, List*);
uint64_t draw_queries_hook(void* engine, List* list) {
  if (g_call != 1) return o_draw_queries(engine, list);
  g_draws_held++;
  List none{0, list->data};
  return o_draw_queries(engine, &none);
}

}  // namespace

Effects::Effects(uint8_t* engine) : engine_(engine) {
  if (!engine_) return;
  for (int i = 0; i < 3; i++) lists_[i] = field<EngineList>(engine_, kEffectLists[i]);
  auto** c = static_cast<uint8_t**>(lists_[0].list);
  commands_.assign(c, c + lists_[0].count);
  for (uint32_t i = 0; i < lists_[2].count; i++) particles_.push_back(field<uint32_t>(particle(i), kParticleCount));
}

void Effects::again(bool steps_too) const {
  if (!engine_ || !(lists_[0].count | lists_[1].count | lists_[2].count)) return;
  for (int i = 0; i < 3; i++) {
    const auto now = field<EngineList>(engine_, kEffectLists[i]);
    if (now.count || now.list != lists_[i].list) {  // not emptied, or moved: not what we know
      g_lost++;
      return;
    }
  }
  for (uint32_t i = 0; i < lists_[2].count; i++) memcpy(particle(i) + kParticleCount, &particles_[i], 4);
  uint32_t counts[3] = {lists_[0].count, lists_[1].count, lists_[2].count};
  if (!steps_too && counts[0]) {
    const auto keep = without_steps(engine_, commands_);
    std::copy(keep.begin(), keep.end(), static_cast<uint8_t**>(lists_[0].list));
    counts[0] = uint32_t(keep.size());
  }
  for (int i = 0; i < 3; i++) memcpy(engine_ + kEffectLists[i] + 8, &counts[i], 4);
  g_repeated++;
}

bool flares_prepare() {
  static const bool ok = install(rva::kFlares, reinterpret_cast<void*>(flares_hook), reinterpret_cast<void**>(&o_flares)) &&
                         install(rva::kDrawQueries, reinterpret_cast<void*>(draw_queries_hook), reinterpret_cast<void**>(&o_draw_queries));
  return ok;
}

void flares_call(int call) {
  if (call == 1) g_states.clear();
  g_call = call;
}

std::string effects_status() {
  char b[200];
  snprintf(b, sizeof b, "effect lists repeated %u, not as expected %u, steps held back %u, mixed %u; flares %u, again %u; query draws held back %u",
           g_repeated.load(), g_lost.load(), g_held.load(), g_mixed.load(), g_flares.load(), g_flares_again.load(), g_draws_held.load());
  return b;
}

}  // namespace overlap
