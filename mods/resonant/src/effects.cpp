#include "effects.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <numeric>
#include <unordered_map>

#include "core/config.h"
#include "core/log.h"
#include "flames.h"
#include "game.h"

namespace aberrant {
namespace {

using namespace th;

std::atomic<bool> g_once{false};  // off until the present rule is seen to be right in the game (LAB.md)
std::atomic<bool> g_describe{false};
std::atomic<uint32_t> g_repeated{0}, g_lost{0}, g_held{0}, g_mixed{0};

template <typename T>
T get(const void* p, size_t off) {
  T v;
  memcpy(&v, static_cast<const uint8_t*>(p) + off, sizeof v);
  return v;
}

// What a command touches, read or written. `lasting`: textures and buffers that keep their contents from frame to
// frame, by the index in the resource table; `unsafe`: anything that can be of the eye's picture, or that we can't tell.
struct Uses {
  std::vector<uint32_t> lasting;
  bool unsafe = false;
};

// A handle is {u16 index, u16 generation}; index 0 is none. The engine's own resources (types 5 to 7), the textures
// set for each render (type 1: the picture is one) and what lives for one render only are unsafe.
void add_handle(uint32_t handle, Uses& u) {
  const uint32_t index = handle & 0xffff;
  if (!index) return;
  auto* table = global<uint8_t*>(kGfxResources);
  if (!table || index >= get<uint32_t>(table, kGfxCount)) return void(u.unsafe = true);
  const uint8_t* r = get<uint8_t*>(table, kGfxEntries) + size_t(index) * kGfxEntrySize;
  if (get<uint16_t>(r, kGfxGeneration) != handle >> 16) return void(u.unsafe = true);
  const uint8_t type = get<uint8_t>(r, kGfxType);
  const bool lasting = type == kGfxBuffer || (type == kGfxTexture && get<uint32_t>(r, kGfxTextureLife) == 1) ||
                       (type == kGfxDepth && get<uint32_t>(r, kGfxDepthLife) == 1);
  u.lasting.push_back(index);  // unsafe ones too: they join the commands that share them
  if (!lasting) u.unsafe = true;
}

// A compute dispatch's parameters: {pointer, u64 count} of {u32 name, u8 type, pointer to the value}. Numbers and
// vectors are fine, and handles are in the command's own list. A matrix may be the eye's, a texture given by its
// pointer anything.
void add_parameters(const uint8_t* params, Uses& u) {
  auto* p = get<const uint8_t*>(params, 0);
  const uint64_t n = get<uint64_t>(params, 8);
  if (n > 256) return void(u.unsafe = true);
  for (uint64_t i = 0; i < n; i++, p += 16)
    if (p[4] > kParamLastVector && (p[4] < kParamFirstHandle || p[4] > kParamLastHandle)) u.unsafe = true;
}

// Whether the command can be a step of a simulation: compute, or an exchange or clearing of textures. Drawing never is:
// what its materials read (the picture, for one) isn't in the command.
bool step_like(const uint8_t* c, Uses& u) {
  // What the engine declares for the command, inputs and outputs. In a full list some may be missing.
  const uint32_t handles = get<uint32_t>(c, kCmdHandleCount);
  if (handles >= kCmdHandleLimit) u.unsafe = true;
  for (uint32_t i = 0; i < std::min(handles, kCmdHandleLimit); i++) add_handle(get<uint32_t>(c, kCmdHandles + 4 * size_t(i)), u);
  switch (get<uintptr_t>(c, 0) - game_image().base) {
    case kCmdDispatch:
    case kCmdIndirect: add_parameters(c + 0x98, u); return true;
    case kCmdDispatches: {
      const uint32_t n = get<uint32_t>(c, 0x290);
      if (n > 64) return u.unsafe = true, true;
      for (uint32_t i = 0; i < n; i++) add_parameters(get<uint8_t*>(c, 0x90 + 8 * size_t(i)) + 8, u);
      return true;
    }
    case kCmdSwapTexture:
    case kCmdSwapDepth:
    case kCmdClearTexture:
    case kCmdClearDepth: return true;
  }
  return false;
}

// The commands without the pure steps of a simulation, so that both eyes use the first one's. Commands that share a
// resource, read or written, form a group, and a group is left out as a whole or not at all: only if each of its
// commands is compute, an exchange or a clearing, and everything they touch lasts and is known. So nothing the
// picture passes through is left out, on whatever way round.
std::vector<uint8_t*> without_steps(const std::vector<uint8_t*>& all) {
  std::vector<Uses> uses(all.size());
  std::vector<uint8_t> bad(all.size());
  std::vector<size_t> up(all.size());
  std::iota(up.begin(), up.end(), size_t(0));
  auto find = [&](size_t n) {
    while (up[n] != n) n = up[n] = up[up[n]];
    return n;
  };
  std::unordered_map<uint32_t, size_t> first;  // resource -> the first command with it
  for (size_t i = 0; i < all.size(); i++) {
    const bool step = step_like(all[i], uses[i]);
    bad[i] = !step || uses[i].unsafe || uses[i].lasting.empty();
    for (uint32_t r : uses[i].lasting) up[find(i)] = find(first.try_emplace(r, i).first->second);
  }
  std::vector<uint8_t> kept(all.size());
  for (size_t i = 0; i < all.size(); i++) kept[find(i)] |= bad[i];
  if (g_describe.exchange(false)) {  // once per switching on: which command does what, and what becomes of it
    for (size_t i = 0; i < all.size(); i++) {
      std::string of;
      for (uint32_t r : uses[i].lasting) of += " " + std::to_string(r);
      logf("effects: command %u/%u, vtable 0x%llx, group %u: %s;%s", unsigned(i), unsigned(all.size()),
           (unsigned long long)(get<uintptr_t>(all[i], 0) - game_image().base), unsigned(find(i)),
           !kept[find(i)] ? "held" : bad[i] ? "kept" : "kept for its group", of.c_str());
    }
  }
  std::vector<uint8_t*> keep;
  for (size_t i = 0; i < all.size(); i++) {
    if (!kept[find(i)]) {
      g_held++;
      continue;
    }
    if (!bad[i]) g_mixed++;  // a step by itself, but tied to something that isn't
    keep.push_back(all[i]);
  }
  return keep;
}

}  // namespace

Effects::Effects(void* renderer) : engine_(get<uint8_t*>(renderer, kSelfEffects)) {
  if (!engine_) return;
  for (int i = 0; i < 3; i++) lists_[i] = get<EngineList>(engine_, kEffectLists[i]);
  batch_ = get<EngineList>(engine_, kEffectBatch);
  auto** c = static_cast<uint8_t**>(lists_[0].list);
  commands_.assign(c, c + lists_[0].count);
  for (uint32_t i = 0; i < lists_[2].count; i++) particles_.push_back(get<uint32_t>(particle(i), kParticleCount));
}

void Effects::again(bool batch) const {
  if (batch && engine_ && batch_.count) {
    const EngineList now = get<EngineList>(engine_, kEffectBatch);
    if (!now.count && now.list == batch_.list) memcpy(engine_ + kEffectBatch + 8, &batch_.count, 4);
  }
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
  auto keep = g_once && counts[0] ? without_steps(commands_) : commands_;
  flames_leave_out(keep);
  if (keep.size() != commands_.size()) {
    memcpy(lists_[0].list, keep.data(), keep.size() * sizeof keep[0]);
    counts[0] = uint32_t(keep.size());
  }
  for (int i = 0; i < 3; i++) memcpy(engine_ + kEffectLists[i] + 8, &counts[i], 4);
  g_repeated++;
}

void effects_register() {
  cfg_listen("stereo.", [](const std::string& id, const std::string& v) {
    if (id != "stereo.effects_once") return;
    const bool on = v == "1" || v == "true" || v == "on" || v == "yes";
    if (on && !g_once) g_describe = true;
    g_once = on;
  });
}

std::string effects_json() {
  char b[160];
  snprintf(b, sizeof b, "{\"repeated\":%u,\"lost\":%u,\"steps_held\":%u,\"steps_mixed\":%u}", g_repeated.load(), g_lost.load(),
           g_held.load(), g_mixed.load());
  return b;
}

}  // namespace aberrant
