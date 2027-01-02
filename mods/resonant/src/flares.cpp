#include "flares.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "game.h"
#include "pair.h"

namespace aberrant {
namespace {

// (query), (engine, view, List*) twice.
constexpr Target kPollQuery{"poll occlusion query", 0x30ae3a0,
                            "40 53 48 83 ec 20 48 8b 05 ?? ?? ?? ?? 48 8b d9 48 89 81 88 00 00 00 48 8b 49 08 48 39 0b"};
constexpr Target kFlares{"lens flares", 0x31c90f0,
                         "48 89 54 24 10 48 89 4c 24 08 53 56 57 41 56 41 57 48 81 ec 90 02 00 00 49 8b 70 08 33 ff 4d 8b 00"};
constexpr Target kDrawQueries{"draw occlusion queries", 0x30aea50,
                              "48 8b c4 48 89 50 10 48 89 48 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 e8 f8 ff ff"};

struct List {
  uint64_t count;
  uint8_t** data;
};
template <typename T>
T& at(uint8_t* p, size_t off) {
  return *reinterpret_cast<T*>(p + off);
}

std::atomic<uint32_t> g_seen[2]{}, g_again{0}, g_drawn[2]{}, g_one_eye{0};

// The engine takes one step per render, but counts updates (game.h, kFlareRing): the second eye found every flare
// "seen in this update, not in the last", emptied its samples and drew none. So the second eye starts from what the
// first one started from, and both take the same step.
struct FlareState {
  uint8_t* flare;
  uint8_t ring[16], fade[8], seen[8];
};
std::vector<FlareState> g_states;  // from before the first eye; the pair in progress

// A query has four results in flight, and is polled before it is drawn. A poll after a draw in the same update
// returns what an older query left: its fence is only set by the next update's begin (0x1d674f0). So a query is
// drawn once per update. When both eyes have it they take turns, and both flares use the result of the eye
// that saw more of the light: one that is hidden from the left eye only still has its flare, in both.
struct Seen {
  uint32_t pixels = 0;
  uint64_t update = 0;  // 0: none yet
};
struct Query {
  uint8_t slot[4] = {1, 1, 1, 1};  // the eye that drew each of the results in flight
  Seen eye[2];
  uint64_t used = 0, second = 0;  // the last update that polled or drew it; that the second eye had it in
  uint64_t drawn = 0;             // that it was drawn in
};
std::unordered_map<uint8_t*, Query> g_queries;  // the renderer's thread only
constexpr uint64_t kOld = 16;                   // updates

uint64_t now() { return global<uint64_t>(kUpdateNumber); }

void (*o_poll_query)(uint8_t*);
void hk_poll_query(uint8_t* q) {
  const int eye = pair_eye();
  if (!eye) return o_poll_query(q);
  const uint64_t t = now();
  if (eye == 2 && at<uint64_t>(q, kQueryPolled) == t) return;
  Query& s = g_queries[q];
  s.used = t;
  // One result at a time, to know which eye each one is of.
  uint64_t &drawn = at<uint64_t>(q, kQueryDrawn), &read = at<uint64_t>(q, kQueryRead);
  const uint64_t all = drawn;
  do {
    const uint64_t i = read;
    if (i < all) drawn = i + 1;
    o_poll_query(q);
    drawn = all;
    if (read == i) break;  // nothing in flight, or not ready
    int e = s.slot[i & 3];
    s.eye[e - 1] = {at<uint32_t>(q, kQueryPixels), t};
  } while (read < all);
}

void (*o_draw_queries)(void*, void*, List*);
void hk_draw_queries(void* engine, void* view, List* list) {
  const int eye = pair_eye();
  if (!eye) return o_draw_queries(engine, view, list);
  const uint64_t t = now();
  static std::vector<uint8_t*> mine;
  static std::vector<uint64_t> before;
  mine.clear(), before.clear();
  for (uint64_t i = 0; i < list->count; i++) {
    uint8_t* q = list->data[i];
    Query& s = g_queries[q];
    s.used = t;
    const bool shared = s.second && t - s.second <= 1;
    if (eye == 2) s.second = t;
    if (eye == 1 ? shared && (t & 1) : s.drawn == t) continue;
    s.drawn = t;
    mine.push_back(q), before.push_back(at<uint64_t>(q, kQueryDrawn));
  }
  List l{mine.size(), mine.data()};
  o_draw_queries(engine, view, &l);
  for (size_t i = 0; i < mine.size(); i++)
    if (at<uint64_t>(mine[i], kQueryDrawn) != before[i]) g_queries[mine[i]].slot[before[i] & 3] = uint8_t(eye), g_drawn[eye - 1]++;
}

// The result both eyes' flares use, in the place the engine reads it from.
void choose(uint8_t* flare) {
  uint8_t* q[2] = {at<uint8_t*>(flare, kFlareVisible), at<uint8_t*>(flare, kFlareTotal)};
  if (!q[0] || !q[1]) return;
  auto a = g_queries.find(q[0]), b = g_queries.find(q[1]);
  if (a == g_queries.end() || b == g_queries.end()) return;
  const uint64_t t = now();
  const Seen *best = nullptr, *best_total = nullptr;
  uint32_t saw = 0, had = 0;
  for (int e = 0; e < 2; e++) {
    const Seen &v = a->second.eye[e], &n = b->second.eye[e];
    if (!v.update || !n.update || t - v.update > kOld || t - n.update > kOld) continue;
    had++, saw += v.pixels > 0;
    if (!best || v.pixels > best->pixels || (v.pixels == best->pixels && n.pixels > best_total->pixels)) best = &v, best_total = &n;
  }
  if (!best) return;
  if (had == 2 && saw == 1) g_one_eye++;
  at<uint32_t>(q[0], kQueryPixels) = best->pixels;
  at<uint32_t>(q[1], kQueryPixels) = best_total->pixels;
}

void (*o_flares)(void*, void*, List*);
void hk_flares(void* engine, void* view, List* list) {
  const int eye = pair_eye();
  if (eye) g_seen[eye - 1] += uint32_t(list->count);
  if (eye == 1) g_states.clear();
  for (uint64_t i = 0; eye && i < list->count; i++) {
    uint8_t* f = list->data[i];
    choose(f);
    if (eye == 1) {
      FlareState s{f, {}, {}, {}};
      memcpy(s.ring, f + kFlareRing, sizeof s.ring);
      memcpy(s.fade, f + kFlareFade, sizeof s.fade);
      memcpy(s.seen, f + kFlareSeen, sizeof s.seen);
      g_states.push_back(s);
      continue;
    }
    for (const FlareState& s : g_states) {
      if (s.flare != f) continue;
      memcpy(f + kFlareRing, s.ring, sizeof s.ring);
      memcpy(f + kFlareFade, s.fade, sizeof s.fade);
      memcpy(f + kFlareSeen, s.seen, sizeof s.seen);
      g_again++;
      break;
    }
  }
  o_flares(engine, view, list);
}

}  // namespace

bool flares_ok() { return target_ok(kPollQuery) && target_ok(kFlares) && target_ok(kDrawQueries); }
bool flares_install() {
  return target_hook(kPollQuery, (void*)hk_poll_query, (void**)&o_poll_query) &&
         target_hook(kFlares, (void*)hk_flares, (void**)&o_flares) &&
         target_hook(kDrawQueries, (void*)hk_draw_queries, (void**)&o_draw_queries);
}
void flares_begin() {
  g_states.clear();  // the first eye may have none
  // A query that is gone may come back as another one at the same address: forget it soon.
  const uint64_t t = now();
  std::erase_if(g_queries, [&](const auto& e) { return t - e.second.used > kOld; });
}

std::string flares_json() {
  char b[200];
  snprintf(b, sizeof b, "{\"seen\":[%u,%u],\"again\":%u,\"queries_drawn\":[%u,%u],\"one_eye\":%u}", g_seen[0].load(),
           g_seen[1].load(), g_again.load(), g_drawn[0].load(), g_drawn[1].load(), g_one_eye.load());
  return b;
}

}  // namespace aberrant
