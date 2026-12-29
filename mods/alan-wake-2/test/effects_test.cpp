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
static uint32_t sees = 500;  // pixels the light has
struct Query {
  alignas(8) uint8_t b[0x90] = {};
  uint32_t result[4] = {}, at[4] = {};
  uint64_t drawn = 0, read = 0;
  void poll() {
    for (; read < drawn; read++) put<uint32_t>(b, kQueryPixels, at[read & 3] == frame ? 0 : result[read & 3]), put<uint32_t>(b, 0x84, frame);
  }
};
static Query query[2];
static int query_calls = 0, command_list = 0;  // commands left from the last call
static uint64_t f_draw_queries(void*, List* l) {
  query_calls++, command_list = 0;
  for (uint64_t i = 0; i < l->count; i++) {
    Query& q = *reinterpret_cast<Query*>(l->data[i]);
    if (q.drawn - q.read < 4) q.result[q.drawn & 3] = sees, q.at[q.drawn & 3] = frame, q.drawn++, command_list++;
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
    if (field<uint32_t>(q, 0x84) == frame) f.samples[index++ & 7] = float(field<uint32_t>(q, kQueryPixels)), held = std::min<uint64_t>(held + 1, 8);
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

// ---- the engine around them
alignas(8) static uint8_t image[16];  // vtables are addresses only
static std::map<uintptr_t, uint32_t> kinds;
namespace overlap {
const Build& build() { static Build b{0, 0, "", true}; return b; }
template <> uint8_t* global_at<uint8_t>(uintptr_t r) { return image + r; }
template <> uint32_t global<uint32_t>(uintptr_t r) { return kinds[r]; }
bool install(uintptr_t r, void* detour, void** original) {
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
  static std::string name(uint8_t* c) { return reinterpret_cast<Command*>(c)->name; }
  void render() {
    ran.clear();
    for (int k = 0; k < 3; k++) {  // the declaration, then the recording: each empties its lists
      auto l = field<EngineList>(b, kEffectLists[k]);
      for (uint32_t i = 0; i < l.count; i++) {
        uint8_t* c = static_cast<uint8_t**>(l.list)[i];
        ran += name(c) + (k == 2 ? "x" + std::to_string(field<uint32_t>(c, kParticleCount) + 3) : "") + " ";
        if (k == 2) put(c, kParticleCount, field<uint32_t>(c, kParticleCount) + 3);
      }
      put<uint32_t>(b, kEffectLists[k] + 8, 0);
    }
  }
};

// One update, with one render or two; what each eye's flare looks like.
struct Seen { float first, last; };
static Seen flare_update(bool pair, bool fix) {
  uint8_t* f = flare.b;
  uint8_t* q[2] = {query[0].b, query[1].b};
  Seen s{};
  for (int call = 1; call <= (pair ? 2 : 1); call++) {
    flares_call(pair && fix ? call : 0);
    for (auto& x : query) x.poll();
    List lf{1, &f}, lq{2, q};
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
  flare = {}, query[0] = query[1] = {}, sees = 500;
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
  auto fill = [&](Engine& e) {
    for (Command* c : {&step, &swap, &clear, &mask, &trail, &several, &odd}) e.queue(0, *c);
    e.queue(1, distort), put<uint32_t>(sparks.b, kParticleCount, 2), e.queue(2, sparks);
  };
  const std::string all = "step swap clear mask trail several odd distort sparksx5 ";
  Engine e;
  fill(e);
  e.render();
  CHECK(e.ran == all);
  e.render();
  CHECK(e.ran.empty());  // the fault: nothing left for the second render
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
  auto light = [](int i) { sees = i < 14 ? 500 : 0; };  // hidden from the 15th update on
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
    CHECK(s.first == mono[i] && s.last == mono[i]);
    CHECK(command_list == 2);  // drawn in the last render only
  }
  CHECK(query_calls == 48);  // the first render's call still happens: it empties the command list
  CHECK(query[0].drawn == 24);
  flare_reset();
  for (int i = 0; i < 24; i++) {  // 3D off, hooks in place
    light(i);
    CHECK(flare_update(false, true).last == mono[i]);
  }

  printf(fails ? "%d checks FAILED\n" : "PASSED\n", fails);
  return fails != 0;
}
