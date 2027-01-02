// Host test of src/effects.cpp against a small model of what one world render uses up of the effects (STEP3.md,
// "Effects that only the first render draws"). The model without the fix must show the fault. Run: test/run
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "effects.h"
#include "engine.h"

using namespace overlap;

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

template <typename T>
static void put(uint8_t* p, size_t off, T v) { memcpy(p + off, &v, sizeof v); }
struct List { uint64_t count; uint8_t** data; };

static uint32_t frame = 100;
static bool hooked = false;

// ---- queries: polled at the start of a render, drawn at its end. A result is there from the next update on; polled
// before that it reads 0 pixels and is gone, as with the engine's inline poll (0x2258b60).
static uint32_t sees[2] = {500, 500};  // pixels the light has, for each eye
static int now_eye = 0;
static int late = 0;  // updates until a result can be read, beyond the first
struct Query {
  alignas(8) uint8_t b[0x90] = {};
  uint32_t result[4] = {}, at[4] = {};
  uint64_t drawn() { return field<uint64_t>(b, kQueryDrawn); }
  uint64_t read() { return field<uint64_t>(b, kQueryRead); }
  void poll(bool early = false) {
    for (uint64_t r = read(); r < drawn(); r++) {
      const uint32_t when = at[r & 3];
      if (when != frame && int(frame - when) < late + 1 + early) break;
      put<uint32_t>(b, kQueryPixels, when == frame ? 0 : result[r & 3]), put<uint32_t>(b, kQueryPolled, frame), put(b, kQueryRead, r + 1);
    }
  }
};
static Query query[2];
static int query_calls = 0, command_list = 0;  // commands left from the last call
static uint64_t f_draw_queries(void*, List* l) {
  query_calls++, command_list = 0;
  for (uint64_t i = 0; i < l->count; i++) {
    Query& q = *reinterpret_cast<Query*>(l->data[i]);
    const uint64_t d = q.drawn();
    if (d >= 3 && q.read() < d - 3) put(q.b, kQueryRead, d - 3);
    q.result[d & 3] = sees[now_eye], q.at[d & 3] = frame, put(q.b, kQueryDrawn, d + 1), command_list++;
  }
  return 0;
}

// ---- one flare: brightness = average of its last samples, faded in by a step per render
struct Flare {
  alignas(8) uint8_t b[0xa0] = {};
  float samples[8] = {};
};
static Flare flare;
static float brightness;
static uint64_t f_flares(void*, uint64_t, List* l) {
  brightness = -1;
  for (uint64_t i = 0; i < l->count; i++) {
    Flare& f = *reinterpret_cast<Flare*>(l->data[i]);
    uint64_t index, held;
    float fade;
    memcpy(&index, f.b + kFlareRing, 8), memcpy(&held, f.b + kFlareRing + 8, 8), memcpy(&fade, f.b + kFlareFade + 4, 4);
    auto* q = field<uint8_t*>(f.b, kFlareQueries[0]);
    if (field<uint32_t>(q, kQueryPolled) == frame) f.samples[index++ & 7] = float(field<uint32_t>(q, kQueryPixels)), held = std::min<uint64_t>(held + 1, 8);
    if (field<uint32_t>(f.b, kFlareSeen) != frame - 1) held = 0;
    fade = std::min(1.f, fade + 0.25f);
    put(f.b, kFlareSeen, frame), put(f.b, kFlareRing, index), put(f.b, kFlareRing + 8, held), put(f.b, kFlareFade + 4, fade);
    float sum = 0;
    for (uint64_t k = 0; k < held; k++) sum += f.samples[(index - 1 - k) & 7];
    brightness = held ? sum / float(held) * fade : 0;
  }
  return 0;
}
static uint64_t (*call_flares)(void*, uint64_t, List*) = f_flares;
static uint64_t (*call_queries)(void*, List*) = f_draw_queries;

// ---- videos
static float played[2];  // seconds, by location
static void f_videos(void*, uint8_t location, float seconds) { played[location] += seconds; }
static void (*call_videos)(void*, uint8_t, float) = f_videos;

// ---- the engine around them
alignas(8) static uint8_t image[16];  // vtables are addresses only
static std::map<uintptr_t, uint32_t> kinds;
namespace overlap {
const Build& build() { static Build b{0, 0, "", true}; return b; }
template <> uint8_t* global_at<uint8_t>(uintptr_t r) { return image + r; }
template <> uint32_t global<uint32_t>(uintptr_t r) { return r == rva::kTemporalFrame ? frame : kinds[r]; }
static int batches_reset = 0;
static bool no_function = false;
void* function(uintptr_t r) { return r == rva::kResetBatches && !no_function ? reinterpret_cast<void*>(+[](void* b) { *static_cast<int*>(b) = 0, batches_reset++; }) : nullptr; }
bool install(uintptr_t r, void* detour, void** original) {
  if (r == rva::kVideos) return *original = (void*)f_videos, call_videos = (decltype(call_videos))detour, true;
  hooked = true;
  if (r == rva::kFlares) return *original = (void*)f_flares, call_flares = (decltype(call_flares))detour, true;
  return *original = (void*)f_draw_queries, call_queries = (decltype(call_queries))detour, r == rva::kDrawQueries;
}
}  // namespace overlap

enum : uint16_t { kNone, kSim, kSimOld, kSwapped, kSwappedOld, kScreen, kMask, kTrail, kCount };  // textures
struct Command {
  alignas(8) uint8_t b[0x940] = {};
  std::string name;
  explicit Command(std::string n, uintptr_t vt = 0x10) : name(std::move(n)) { put(b, 0, image + vt); }
};
struct Parameters {
  struct P { int32_t name; uint8_t type; const uint32_t* value; };
  std::vector<P> p;
  std::vector<uint32_t*> values;
  ~Parameters() { for (auto* v : values) delete v; }
  void add(int32_t name, uint8_t type, uint32_t handle) { values.push_back(new uint32_t(handle)), p.push_back({name, type, values.back()}); }
  void into(uint8_t* at) { put(at, 0, p.data()), put<uint64_t>(at, 8, p.size()); }
};

struct Engine {
  alignas(8) uint8_t b[0x100] = {};
  uint8_t table[kCount * kGfxEntrySize] = {};
  std::vector<Command*> all;
  uint8_t* lists[3][32] = {};
  Engine() {
    put(b, kGfxEntries, table), put<uint32_t>(b, kGfxCount, kCount);
    for (uint16_t i = 0; i < kCount; i++) {
      uint8_t* r = table + i * kGfxEntrySize;
      r[kGfxType] = kGfxTexture, put<uint16_t>(r, kGfxGeneration, 7);
      put<uint32_t>(r, kGfxTextureLife, i != kScreen);
    }
  }
  static uint32_t handle(uint16_t i) { return i | 7u << 16; }
  void queue(int list, Command& c) {
    auto l = field<EngineList>(b, kEffectLists[list]);
    lists[list][l.count] = c.b;
    put(b, kEffectLists[list], EngineList{lists[list], l.count + 1, 32});
  }
  std::string ran;  // what a render did
  // A particle draw's list. Its entries come from a scratch memory that starts over with each render, so what an earlier
  // render left in a list points to entries that are something else by now.
  struct Entry { int render; int pad; void* pad2; Entry* next; };
  struct Draws { int* batches; Entry* first; uint32_t count, a; uint64_t c; uint32_t d; };
  Entry scratch[64];
  int renders = 0;
  bool stale = false;  // the pass walked into an earlier render's entries: the crash of r21
  static std::string name(uint8_t* c) { return reinterpret_cast<Command*>(c)->name; }
  void render() {
    ran.clear();
    Entry* next = scratch;
    renders++;
    for (auto& s : scratch) s = {-1, 0, nullptr, reinterpret_cast<Entry*>(8)};
    for (int k = 0; k < 3; k++) {  // the declaration, then the recording: each empties its lists
      auto l = field<EngineList>(b, kEffectLists[k]);
      for (uint32_t i = 0; i < l.count; i++) {
        uint8_t* c = static_cast<uint8_t**>(l.list)[i];
        ran += name(c) + (k == 2 ? "x" + std::to_string(field<uint32_t>(c, kParticleCount) + 3) : "") + " ";
        if (k == 2) {
          put(c, kParticleCount, field<uint32_t>(c, kParticleCount) + 3);
          auto* d = reinterpret_cast<Draws*>(field<uint8_t*>(c, 0x330));
          for (int n = 0; n < 3; n++) *next = {renders, 0, nullptr, d->first}, d->first = next++, d->count++, ++*d->batches;
          uint32_t good = 0;
          for (Entry* x = d->first; x && good < 64 && x->render == renders; x = x->next) good++;
          stale |= good != d->count || *d->batches != 3 || d->d;
        }
      }
      put<uint32_t>(b, kEffectLists[k] + 8, 0);
    }
  }
};

// One update, with one render or two; what each eye's flare looks like.
struct Seen { float first, last; };
static bool has[2] = {true, true};  // whether the eye's lists have the flare
static Seen flare_update(bool pair, bool fix) {
  uint8_t* f = flare.b;
  uint8_t* q[2] = {query[0].b, query[1].b};
  Seen s{};
  for (int call = 1; call <= (pair ? 2 : 1); call++) {
    flares_call(pair && fix ? call : 0);
    now_eye = call - 1;
    for (auto& x : query) x.poll(call == 1 && late);  // the GPU goes on between the two polls
    List lf{has[now_eye], &f}, lq{has[now_eye] ? 2u : 0u, q};
    call_flares(nullptr, 1, &lf);
    call_queries(nullptr, &lq);
    if (call == 1) s.first = brightness;
    s.last = brightness;
  }
  flares_call(0);
  frame++;
  return s;
}
static void flare_reset() {
  frame += 20, flares_call(0);  // long enough for the old ones to be forgotten
  flare = {}, query[0] = query[1] = {}, sees[0] = sees[1] = 500;
  put(flare.b, kFlareQueries[0], query[0].b), put(flare.b, kFlareQueries[1], query[1].b);
}

int main() {
  // The lists. In order: a simulation step (reads its old state, writes the new), its swap, a clear and a draw of a
  // lasting mask, a draw on top of a lasting trail, a dispatch into this render's own picture, something unknown.
  kinds[rva::kNameKinds + 4 * 1] = 5, kinds[rva::kNameKinds + 4 * 2] = 1;
  Command step("step", rva::kCmdDispatch), swap("swap", rva::kCmdSwapTexture), clear("clear", rva::kCmdClearTexture),
      mask("mask", rva::kCmdDrawToTexture), trail("trail", rva::kCmdDrawToTexture), several("several", rva::kCmdDispatches),
      odd("odd"), distort("distort"), sparks("sparks");
  Parameters ps, pg;
  ps.add(1, 0x0d, Engine::handle(kSim)), ps.add(2, 0x0d, Engine::handle(kSimOld)), ps.into(step.b + 0x98);
  put(swap.b, 0x90, Engine::handle(kSim)), put(swap.b, 0x94, Engine::handle(kSimOld));
  put(clear.b, 0x90, Engine::handle(kMask)), put(mask.b, 0x290, Engine::handle(kMask)), put(trail.b, 0x290, Engine::handle(kTrail));
  alignas(8) uint8_t group[0x18] = {};
  pg.add(1, 0x0d, Engine::handle(kScreen)), pg.into(group + 8), put(several.b, 0x90, group), put<uint32_t>(several.b, 0x290, 1);
  int batches = 0;
  Engine::Draws draws{};
  auto fill = [&](Engine& e) {
    for (Command* c : {&step, &swap, &clear, &mask, &trail, &several, &odd}) e.queue(0, *c);
    e.queue(1, distort), put<uint32_t>(sparks.b, kParticleCount, 2), e.queue(2, sparks);
    draws = {&batches, nullptr, 0, 0, 0, 0}, batches = 0, put(sparks.b, 0x330, &draws);  // a new command's
  };
  const std::string all = "step swap clear mask trail several odd distort sparksx5 ";
  Engine e;
  fill(e);
  e.render();
  CHECK(e.ran == all);
  e.render();
  CHECK(e.ran.empty());  // the fault: nothing left for the second render
  {  // without the engine's function: no second try, rather than a list with the first render's entries
    no_function = true;
    fill(e);
    Effects fx(e.b);
    e.render(), fx.again(true), e.render();
    CHECK(e.ran.empty() && !e.stale);
    no_function = false;
  }
  CHECK(effects_prepare());
  for (bool steps_too : {true, false}) {
    fill(e);
    Effects fx(e.b);
    e.render();
    CHECK(e.ran == all);
    fx.again(steps_too);
    e.render();
    CHECK(e.ran == (steps_too ? all : "clear mask several odd distort sparksx5 "));
    e.render();
    CHECK(e.ran.empty());  // and nothing for the next update
    CHECK(!e.stale && batches_reset);
  }
  {  // a stale handle, and a name beyond the table: not known, so the step is repeated
    Parameters pp;
    pp.add(1, 0x0d, kSim | 6u << 16), pp.into(step.b + 0x98);
    fill(e);
    Effects fx(e.b);
    e.render(), fx.again(false), e.render();
    CHECK(e.ran.starts_with("step "));
    pp.p[0].name = kNameLimit;
    fill(e);
    Effects f2(e.b);
    e.render(), f2.again(false), e.render();
    CHECK(e.ran.starts_with("step "));
    ps.into(step.b + 0x98);
  }
  {  // a list that wasn't emptied is left alone
    fill(e);
    Effects fx(e.b);
    fx.again(true);
    CHECK(field<uint32_t>(e.b, kEffectLists[0] + 8) == 7);
    e.render();
    Effects none(e.b), missing(nullptr);
    none.again(true), missing.again(true);
    e.render();
    CHECK(e.ran.empty());
  }

  // The flare: as with one render, in both eyes.
  std::vector<float> mono;
  auto light = [](int i) { sees[0] = sees[1] = i < 14 ? 500 : 0; };  // hidden from the 15th update on
  flare_reset();
  for (int i = 0; i < 24; i++) light(i), mono.push_back(flare_update(false, false).last);
  CHECK(mono[13] == 500 && mono[23] == 0 && mono[15] > 0);
  flare_reset();
  bool fault = false;
  for (int i = 0; i < 14; i++) fault |= i > 8 && flare_update(true, false).last != 500;
  CHECK(fault);
  CHECK(!hooked);
  CHECK(flares_prepare() && flares_prepare());
  flare_reset();
  query_calls = 0;
  for (int i = 0; i < 24; i++) {
    light(i);
    const Seen s = flare_update(true, true);
    // Once hidden it goes an update later: until then the other eye's last look counts.
    CHECK(s.first == s.last && s.last == mono[i < 15 ? i : i - 1]);
    CHECK(query[0].drawn() == uint64_t(i + 1) && query[1].drawn() == uint64_t(i + 1));  // once per update
  }
  CHECK(query_calls == 48);  // the first render's call still happens: it empties the command list
  // A light that one eye sees: the flare is steady, and the same in both.
  for (int blind : {0, 1})
    for (int l : {0, 1, 2}) {
      late = l;
      flare_reset();
      for (int i = 0; i < 40; i++) {
        sees[blind] = 0;
        const Seen s = flare_update(true, true);
        CHECK(s.first == s.last);
        if (i > 16) CHECK(s.last == 500);
      }
      sees[1 - blind] = 0;  // and hidden from both it goes
      for (int i = 0; i < 40; i++) {
        const Seen s = flare_update(true, true);
        CHECK(s.first == s.last && (i < 30 || s.last == 0));
      }
    }
  late = 0;
  // A flare that only one eye's list has: that eye draws it, with steps of its own.
  for (int only : {0, 1}) {
    flare_reset();
    has[1 - only] = false;
    for (int i = 0; i < 20; i++) {
      const Seen s = flare_update(true, true);
      CHECK((only ? s.last : s.first) == mono[i < 14 ? i : 13]);
      CHECK(query[0].drawn() == uint64_t(i + 1));
    }
    has[1 - only] = true;
    for (int i = 0; i < 20; i++) {  // and then both
      const Seen s = flare_update(true, true);
      CHECK(s.first == 500 && s.last == 500);
    }
  }
  flare_reset();
  for (int i = 0; i < 24; i++) {  // 3D off, hooks in place
    light(i);
    CHECK(flare_update(false, true).last == mono[i]);
  }

  // Videos: one step per update in the world, the HUD's untouched, the same with one render.
  CHECK(videos_prepare());
  for (int renders : {1, 2, 2, 1, 2}) {
    for (int call = 1; call <= renders; call++) flares_call(renders == 2 ? call : 0), call_videos(nullptr, 1, 0.5f);
    call_videos(nullptr, 0, 0.25f), call_videos(nullptr, 0, 0.25f);
    flares_call(0), frame++;
  }
  CHECK(played[1] == 2.5f && played[0] == 2.5f);

  printf(fails ? "%d checks FAILED\n" : "PASSED\n", fails);
  return fails != 0;
}
