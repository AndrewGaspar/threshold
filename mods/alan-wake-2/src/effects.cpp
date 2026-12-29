#include "effects.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>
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

template <typename T>
T& at(uint8_t* p, size_t off) {
  return *reinterpret_cast<T*>(p + off);
}

std::atomic<int> g_call{0};
std::atomic<uint32_t> g_flares{0}, g_flares_again{0}, g_drawn[2]{}, g_one_eye{0};
std::mutex g_mu;  // all below: the recording may use other threads

// A flare takes one step per render, but notes the update it was last seen in: the second render found "not in the
// update before", emptied its samples and drew it black. Both renders now start from the same state, with the same
// query results, and take the same step.
struct FlareState {
  uint8_t* flare;
  uint8_t ring[16], fade[8], seen[4];
  uint64_t result[2];
};
std::vector<FlareState> g_states;  // from before the first render; the pair in progress

// A query has four results in flight. A render polls it first and draws it last, and a poll after a draw in the same
// update returns 0 pixels, since the query's begin hasn't run. So a query is drawn once per update. When both eyes have
// it they take turns, and both flares use the result of the eye that saw more of the light: one that is hidden from one
// eye only still has its flare, in both. (As in Aberrant, but there the poll is a function that can be hooked.)
struct Seen {
  uint32_t pixels = 0, update = 0;  // 0: none yet
};
struct Query {
  uint8_t slot[4] = {1, 1, 1, 1};  // the eye that drew each of the results in flight
  uint64_t read = ~0ull;           // the engine's count at our last look
  Seen eye[2];
  uint32_t used = 0, second = 0, drawn = 0;  // the last update that had it; that the second eye had it in; that drew it
};
std::unordered_map<uint8_t*, Query> g_queries;
// Drawn by the first render: counted as drawn only after the second one's poll, which would spoil the result.
std::vector<uint8_t*> g_hidden;
constexpr uint32_t kOld = 16;  // updates

uint32_t update_number() { return global<uint32_t>(rva::kTemporalFrame); }

void unhide() {
  for (uint8_t* q : g_hidden) at<uint64_t>(q, kQueryDrawn)++;
  g_hidden.clear();
}

// Has the engine's poll left a new result? Of which eye?
Query& look(uint8_t* q, uint32_t t) {
  Query& s = g_queries[q];
  s.used = t;
  const uint64_t read = at<uint64_t>(q, kQueryRead);
  if (read != s.read && read && at<uint32_t>(q, kQueryPolled) == t) s.eye[s.slot[(read - 1) & 3] - 1] = {at<uint32_t>(q, kQueryPixels), t};
  s.read = read;
  return s;
}

// The result this update's flare uses, in the place the engine reads it from.
void choose(uint8_t* flare, uint32_t t) {
  uint8_t* q[2] = {at<uint8_t*>(flare, kFlareQueries[0]), at<uint8_t*>(flare, kFlareQueries[1])};
  if (!q[0] || !q[1]) return;
  Query *a = &look(q[0], t), *b = &look(q[1], t);  // (references into the map stay good)
  const Seen *best = nullptr, *best_total = nullptr;
  int had = 0, saw = 0;
  bool fresh = false;
  for (int e = 0; e < 2; e++) {
    const Seen &v = a->eye[e], &n = b->eye[e];
    if (!v.update || !n.update || t - v.update > kOld || t - n.update > kOld) continue;
    had++, saw += v.pixels > 0;
    fresh |= t - n.update <= 1;  // the second render's poll may have taken the last update's
    if (!best || v.pixels > best->pixels || (v.pixels == best->pixels && n.pixels > best_total->pixels)) best = &v, best_total = &n;
  }
  if (!best) return;
  if (had == 2 && saw == 1) g_one_eye++;
  at<uint32_t>(q[0], kQueryPixels) = best->pixels, at<uint32_t>(q[1], kQueryPixels) = best_total->pixels;
  if (fresh) at<uint32_t>(q[0], kQueryPolled) = at<uint32_t>(q[1], kQueryPolled) = t;
}

uint64_t (*o_flares)(void*, uint64_t, List*);
uint64_t flares_hook(void* engine, uint64_t views, List* list) {
  const int call = g_call;
  if (call) {
    std::lock_guard lk(g_mu);
    const uint32_t t = update_number();
    for (uint64_t i = 0; i < list->count; i++) {
      uint8_t* f = list->data[i];
      choose(f, t);
      uint8_t* q[2] = {at<uint8_t*>(f, kFlareQueries[0]), at<uint8_t*>(f, kFlareQueries[1])};
      if (call == 1) {
        FlareState s{f, {}, {}, {}, {}};
        memcpy(s.ring, f + kFlareRing, sizeof s.ring);
        memcpy(s.fade, f + kFlareFade, sizeof s.fade);
        memcpy(s.seen, f + kFlareSeen, sizeof s.seen);
        for (int k = 0; k < 2; k++)
          if (q[k]) memcpy(&s.result[k], q[k] + kQueryPixels, 8);
        g_states.push_back(s);
        g_flares++;
        continue;
      }
      auto s = std::find_if(g_states.begin(), g_states.end(), [&](auto& x) { return x.flare == f; });
      if (s == g_states.end()) continue;  // only this eye has it: a step of its own
      memcpy(f + kFlareRing, s->ring, sizeof s->ring);
      memcpy(f + kFlareFade, s->fade, sizeof s->fade);
      memcpy(f + kFlareSeen, s->seen, sizeof s->seen);
      for (int k = 0; k < 2; k++)
        if (q[k]) memcpy(q[k] + kQueryPixels, &s->result[k], 8);
      g_flares_again++;
    }
  }
  return o_flares(engine, views, list);
}

uint64_t (*o_draw_queries)(void*, List*);
uint64_t draw_queries_hook(void* engine, List* list) {
  const int call = g_call;
  if (!call) return o_draw_queries(engine, list);
  std::lock_guard lk(g_mu);
  if (call == 2) unhide();
  const uint32_t t = update_number();
  std::vector<uint8_t*> mine;
  std::vector<uint64_t> before;
  for (uint64_t i = 0; i < list->count; i++) {
    uint8_t* q = list->data[i];
    Query& s = g_queries[q];
    s.used = t;
    const bool shared = s.second && t - s.second <= 1;
    if (call == 2) s.second = t;
    if (call == 1 ? shared && (t & 1) : s.drawn == t) continue;
    s.drawn = t;
    mine.push_back(q), before.push_back(at<uint64_t>(q, kQueryDrawn));
  }
  List l{mine.size(), mine.data()};  // also when empty: the call empties its command list first
  const uint64_t r = o_draw_queries(engine, &l);
  for (size_t i = 0; i < mine.size(); i++) {
    if (at<uint64_t>(mine[i], kQueryDrawn) == before[i]) continue;  // the camera is inside it: skipped
    g_queries[mine[i]].slot[before[i] & 3] = uint8_t(call);
    g_drawn[call - 1]++;
    if (call == 1) at<uint64_t>(mine[i], kQueryDrawn)--, g_hidden.push_back(mine[i]);
  }
  return r;
}

// ---- videos

std::atomic<uint32_t> g_videos_at{0}, g_videos_held{0};
void (*o_videos)(void*, uint8_t, float);
void videos_hook(void* factory, uint8_t location, float seconds) {
  if (location == 1) {  // the HUD has others. It may run as a job, but a render waits for the job of the one before
    const uint32_t t = update_number();
    if (g_videos_at.exchange(t) == t && g_call) return void(g_videos_held++);
  }
  o_videos(factory, location, seconds);
}

}  // namespace

Effects::Effects(uint8_t* engine) : engine_(engine) {
  if (!engine_) return;
  for (int i = 0; i < 3; i++) lists_[i] = field<EngineList>(engine_, kEffectLists[i]);
  auto** c = static_cast<uint8_t**>(lists_[0].list);
  commands_.assign(c, c + lists_[0].count);
  for (uint32_t i = 0; i < lists_[2].count; i++) particles_.push_back(field<uint32_t>(particle(i), kParticleCount));
}

namespace {
void (*g_reset_batches)(void*) = nullptr;
}
bool effects_prepare() {
  static const bool ok = (g_reset_batches = reinterpret_cast<void (*)(void*)>(function(rva::kResetBatches))) != nullptr;
  return ok;
}
void Effects::again(bool steps_too) const {
  if (!g_reset_batches || !engine_ || !(lists_[0].count | lists_[1].count | lists_[2].count)) return;
  for (int i = 0; i < 3; i++) {
    const auto now = field<EngineList>(engine_, kEffectLists[i]);
    if (now.count || now.list != lists_[i].list) {  // not emptied, or moved: not what we know
      g_lost++;
      return;
    }
  }
  for (uint32_t i = 0; i < lists_[2].count; i++) {
    memcpy(particle(i) + kParticleCount, &particles_[i], 4);
    // The first render's entries: of the other eye, and their memory is used again (r21's crash).
    if (auto* draws = field<uint8_t*>(particle(i), kParticleDraws)) {
      memset(draws + kDrawsFirst, 0, 8), memset(draws + kDrawsCount, 0, 4), memset(draws + kDrawsOther, 0, 4);
      if (void* batches = field<void*>(draws, 0)) g_reset_batches(batches);
    }
  }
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

bool videos_prepare() {
  static const bool ok = install(rva::kVideos, reinterpret_cast<void*>(videos_hook), reinterpret_cast<void**>(&o_videos));
  return ok;
}

void flares_call(int call) {
  if (call != 2) {
    std::lock_guard lk(g_mu);
    unhide();
    g_states.clear();
    // A query that is gone may come back as another one at the same address: forget it soon.
    const uint32_t t = update_number();
    std::erase_if(g_queries, [&](const auto& e) { return t - e.second.used > kOld; });
  }
  g_call = call;
}

std::string effects_status() {
  char b[320];
  snprintf(b, sizeof b,
           "effect lists repeated %u, not as expected %u, steps held back %u, mixed %u; flares %u, again %u; queries drawn by the first eye %u, "
           "by the second %u; lights only one eye saw %u; video steps held back %u",
           g_repeated.load(), g_lost.load(), g_held.load(), g_mixed.load(), g_flares.load(), g_flares_again.load(),
           g_drawn[0].load(), g_drawn[1].load(), g_one_eye.load(), g_videos_held.load());
  return b;
}

}  // namespace overlap
