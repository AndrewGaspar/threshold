// Moving the player in the lab. How the game does it, and how each address was found: ../nav.md.
#include "nav.h"

#include <windows.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/hook.h"
#include "core/lab.h"
#include "core/log.h"
#include "game.h"

namespace aberrant {
namespace {

using namespace th;

// --- the engine's functions ------------------------------------------------------------------------------
// The system that carries out a jump, once per update of each ECS world: (PendingJumpPoint&, JumpPointNotification&, LuaEvents&,
// FixedUpdateState&, WorldKind&, Ptr<SharedStreamingState>&, VariableTime&, jump points, the player, World, World)
constexpr Target kApplyJump{"apply a jump", 0x1ae99f0,
                            "48 8b c4 48 89 58 10 4c 89 40 18 48 89 48 08 55 56 57 41 54 41 55 41 56 41 57 48 8d a8 68 fd ff ff "
                            "48 81 ec 60 03 00 00 c5 f8 29 70 b8"};
// (name, pending, fixed update state, flags): the jump by name that scripts ask for. It also stops fixed updates (so nobody falls)
// until the engine says that streaming is done.
constexpr Target kJumpName{"jump by name", 0x1ae9580,
                           "4c 8b dc 49 89 5b 10 49 89 6b 18 49 89 73 20 57 48 81 ec a0 00 00 00 41 0f b6 d9 49 8b e8 48 8b f2 "
                           "8b fb d1 ef 40 80 e7 01"};
// (transform, pending): the same to any place; without the stop
constexpr Target kJumpPlace{"jump to a place", 0x1ae9520,
                            "48 81 ec 98 00 00 00 48 8b c2 c5 fc 10 01 c5 fc 11 44 24 20 c6 44 24 70 01 c6 84 24 80 00 00 00 01"};
// Walking the two queries the system gets: (query, out) the first chunk of entities, (out, world, iterator) the next one.
constexpr Target kPlayers{"the player", 0x1aee810,
                          "48 89 5c 24 10 57 48 81 ec 80 00 00 00 48 8b 19 4c 8d 44 24 20 c5 f8 10 41 08 c5 fb 10 49 18 48 8b fa "
                          "48 8d 4c 24 40 48 83 c3 08 48 8b d3"};
constexpr Target kPlayersNext{"the player, next", 0x1aeeca0,
                              "40 53 56 57 48 81 ec a0 00 00 00 48 8b d9 49 8b f8 49 8d 48 08 48 8b f2 e8 ?? ?? ?? ?? 48 8b cf e8 "
                              "?? ?? ?? ?? 48 83 7f 30 00 75 45"};
constexpr Target kPoints{"jump points", 0x1aeea80,
                         "48 89 5c 24 08 57 48 81 ec 80 00 00 00 48 8b 39 4c 8d 44 24 20 c5 f8 10 41 08 c5 fb 10 49 18 48 8b da "
                         "48 8d 4c 24 40 48 83 c7 08 48 8b d7"};
constexpr Target kPointsNext{"jump points, next", 0x1aef010,
                             "48 89 5c 24 18 48 89 6c 24 20 57 48 83 ec 40 48 8b d9 49 8b f8 49 8d 48 08 48 8b ea e8 ?? ?? ?? ?? "
                             "48 8b cf e8 ?? ?? ?? ?? 48 83 7f 30 00"};
// heron::fast_travel::handle_request: (FastTravelRequest&, DistrictMarkerDatabase&, ZonesMetadata&, and seven more)
constexpr Target kTravel{"fast travel", 0x267b9d0,
                         "48 89 5c 24 10 48 89 74 24 18 55 57 41 56 48 8d 6c 24 f0 48 81 ec 10 01 00 00 4d 8b f1 49 8b f8 48 8b f1 "
                         "c6 41 18 00 80 79 08 00 0f 84"};
constexpr Target kTravelEntry{"travel point", 0x275e780,  // (id, DistrictMarkerDatabase): its entry, or null
                              "48 89 5c 24 10 48 89 4c 24 08 57 48 83 ec 30 49 ba b3 01 00 00 00 01 00 00 44 0f b6 c9 48 8b fa "
                              "48 b8 25 23 22 84 e4 9c f2 cb 4c 33 c8"};
constexpr Target kTravelData{"travel point's data", 0x1e187f0,  // (id, zone, ZonesMetadata): FastTravelMetadata, or null
                             "48 89 5c 24 08 48 89 74 24 18 48 89 54 24 10 57 48 83 ec 30 48 8b d9 44 0f b6 ca 49 8b f0 48 b8 25 23 "
                             "22 84 e4 9c f2 cb 4c 33 c8 49 b8 b3 01 00 00 00 01 00 00"};

struct Transform {
  float q[4], p[4];  // the rotation as a quaternion, x y z w; the place in metres, and the scale
};
static_assert(sizeof(Transform) == 32);
struct Text {  // std::basic_string_view
  const char* at;
  size_t size;
};
constexpr size_t kPendingHas = 0x70, kPendingWait = 0x89;  // u8 in PendingJumpPoint: a jump to do; streaming is waited for
enum : uint8_t { kFade = 1, kFadeShort = 4 };               // flags of kJumpName: black while streaming; 0.2 s back instead of 0.7

struct Iter {
  uint8_t b[0x38];
};
struct First {  // what kPlayers and kPoints fill in
  void* world;
  Iter iter;
  uint8_t* chunk;
  uint64_t count, index;
  uint8_t valid, pad[7];
  uint8_t* column[8];
};
struct Next {
  Iter iter;
  uint8_t* chunk;
  uint64_t count;
  uint8_t* column[8];
};
static_assert(offsetof(First, chunk) == 0x40 && offsetof(First, valid) == 0x58 && offsetof(First, column) == 0x60);
static_assert(offsetof(Next, chunk) == 0x38 && offsetof(Next, column) == 0x48);
// Columns of the player: PlayerIgnoresJumpTarget (null for most), Teleported, ResolvedParent, LocalTransform, WorldTransform,
// PreviousLocalTransform, PreviousWorldTransform, AlignPlayerCamera. Of a jump point: JumpPointComponent, WorldTransform, DebugName.
constexpr int kPlayerIgnores = 0, kPlayerWorld = 4, kPointData = 0, kPointWorld = 1;
constexpr size_t kPointSize = 0x28, kPointDefault = 0x08, kPointName = 0x0c;

using First_t = First* (*)(void* query, First* out);
using Next_t = Next* (*)(Next* out, void* world, Iter* iter);

// Calls f(columns, index) for every entity until it returns false.
template <typename F>
void walk(const Target& first, const Target& next, void* query, F&& f) {
  First a{};
  target_fn<First_t>(first)(query, &a);
  if (!a.valid) return;
  for (uint64_t i = a.index; i < a.count; i++)
    if (!f(a.column, i)) return;
  Iter at = a.iter;
  for (int chunks = 0; chunks < 10000; chunks++) {
    Next n{};
    target_fn<Next_t>(next)(&n, a.world, &at);
    if (!n.chunk) return;
    for (uint64_t i = 0; i < n.count; i++)
      if (!f(n.column, i)) return;
    at = n.iter;
  }
}

// The engine's short string: capacity (24 bits, in units of 8) and inline size (8 bits), length, then the text or a pointer to it.
std::string text_of(const uint8_t* s) {
  uint32_t head, size;
  memcpy(&head, s, 4);
  memcpy(&size, s + 4, 4);
  const uint32_t inl = head >> 24, in_place = inl < 0x80 ? inl * 8 : inl * 256 - 0x7c00;
  const char* at = reinterpret_cast<const char*>(s + 8);
  if ((head & 0xffffff) * 8 > in_place) memcpy(&at, s + 8, 8);
  return at && size < 1024 ? std::string(at, size) : "";
}

// --- angles: yaw 0 faces +Z, 90 faces +X; pitch below 0 looks down (as in docs/navigation.md) --------------------
constexpr double kDeg = 180 / 3.14159265358979323846;
double yaw_of(const Transform& t) {
  const double x = t.q[0], y = t.q[1], z = t.q[2], w = t.q[3];
  return std::atan2(2 * (x * z + w * y), 1 - 2 * (x * x + y * y)) * kDeg;
}
void set_yaw(Transform& t, double yaw) {
  t.q[0] = t.q[2] = 0;
  t.q[1] = float(std::sin(yaw / kDeg / 2));
  t.q[3] = float(std::cos(yaw / kDeg / 2));
}

// --- what the lab's thread and the game's share ---------------------------------------------------------------------
struct Seen {
  bool any = false;
  Transform player{};
  bool ignores = false, jumping = false, streaming = false;
  uint32_t kind = 0;
  ULONGLONG at = 0;
};
struct Camera {
  bool any = false;
  double pos[3]{}, yaw = 0, pitch = 0;
  ULONGLONG at = 0;
};
struct Jump {  // what a job in the jump system can use
  uint8_t* pending;
  void* fixed;
  void* points;
  Transform player;
  bool ignores;  // PlayerIgnoresJumpTarget: a jump would never be carried out
};
struct Travel {
  uint8_t* request;
  uint8_t* database;
  void* zones;
};
template <typename Context>
struct Job {
  std::function<std::string(const Context&, bool& ok)> run;
  std::string answer;
  bool ok = true, done = false;
};
std::mutex g_mu;
std::condition_variable g_cv;
Seen g_seen;
Camera g_camera;
bool g_has_back = false;
Transform g_back{};
std::shared_ptr<Job<Jump>> g_jump;
std::shared_ptr<Job<Travel>> g_travel;
bool g_jump_ok = false, g_travel_ok = false;

template <typename Context>
void serve(std::shared_ptr<Job<Context>>& slot, const Context& c) {  // on the game's thread
  std::shared_ptr<Job<Context>> j;
  {
    std::lock_guard lk(g_mu);
    j.swap(slot);
  }
  if (!j) return;
  bool ok = true;
  std::string a = j->run(c, ok);
  std::lock_guard lk(g_mu);
  j->answer = std::move(a), j->ok = ok, j->done = true;
  g_cv.notify_all();
}
template <typename Context>
std::string ask(std::shared_ptr<Job<Context>>& slot, bool& ok, std::function<std::string(const Context&, bool&)> run) {
  auto j = std::make_shared<Job<Context>>();
  j->run = std::move(run);
  std::unique_lock lk(g_mu);
  slot = j;
  if (!g_cv.wait_for(lk, std::chrono::seconds(5), [&] { return j->done; })) {
    if (slot == j) {  // nobody took it, and nobody will
      slot.reset();
      return ok = false, json_str("the game didn't get to it within 5 s: no player in a world?");
    }
    g_cv.wait(lk, [&] { return j->done; });
  }
  ok = j->ok;
  return j->answer;
}

// --- hooks ------------------------------------------------------------------------------------------------------------
using ApplyJump_t = void (*)(uint8_t* pending, void* told, void* lua, void* fixed, uint32_t* kind, void*** streaming, void* time,
                             void* points, void* players, void* world1, void* world2);
ApplyJump_t o_jump;

// SharedStreamingState starts with up to two {u32 kind, u8 streaming} and, at +0x10, how many: as the game's own test
// (0x1bcf790) reads it.
bool is_streaming(void*** state, uint32_t kind) {
  struct Kind {
    uint32_t kind;
    uint8_t streaming;
  };
  const auto* s = reinterpret_cast<const uint8_t*>(*state);
  uint64_t n;
  memcpy(&n, s + 0x10, 8);
  for (uint64_t i = 0; i < n && i < 2; i++) {
    Kind k;
    memcpy(&k, s + 8 * i, sizeof k);
    if (k.kind == kind) return k.streaming != 0;
  }
  return false;
}

void hk_jump(uint8_t* pending, void* told, void* lua, void* fixed, uint32_t* kind, void*** streaming, void* time, void* points,
             void* players, void* world1, void* world2) {
  Seen s;
  walk(kPlayers, kPlayersNext, players, [&](uint8_t** column, uint64_t i) {
    s.any = true;
    s.ignores = column[kPlayerIgnores] != nullptr;
    memcpy(&s.player, column[kPlayerWorld] + i * sizeof(Transform), sizeof(Transform));
    return s.ignores;  // the first that jumps
  });
  if (s.any) serve(g_jump, Jump{pending, fixed, points, s.player, s.ignores});
  o_jump(pending, told, lua, fixed, kind, streaming, time, points, players, world1, world2);
  if (!s.any) return;  // a world without a player
  s.kind = *kind;
  s.jumping = pending[kPendingHas] || pending[kPendingWait];
  s.streaming = is_streaming(streaming, *kind);
  s.at = GetTickCount64();
  std::lock_guard lk(g_mu);
  g_seen = s;
}

using Travel_t = void (*)(uint8_t* request, uint8_t* database, void* zones, void*, void*, void*, void*, void*, void*, void*);
Travel_t o_travel;
void hk_travel(uint8_t* request, uint8_t* database, void* zones, void* a, void* b, void* c, void* d, void* e, void* f, void* g) {
  serve(g_travel, Travel{request, database, zones});
  o_travel(request, database, zones, a, b, c, d, e, f, g);
}

// --- jobs -----------------------------------------------------------------------------------------------------------------
std::string num(double v) {
  char b[40];
  snprintf(b, sizeof b, "%.3f", v);
  return b;
}
std::string place(const Transform& t) {
  return "\"x\":" + num(t.p[0]) + ",\"y\":" + num(t.p[1]) + ",\"z\":" + num(t.p[2]);
}
std::string lower(std::string s) {
  for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

struct Point {
  std::string name;
  bool is_default;
  Transform at;
};
std::vector<Point> points_of(const Jump& j) {
  std::vector<Point> v;
  walk(kPoints, kPointsNext, j.points, [&](uint8_t** column, uint64_t i) {
    const uint8_t* c = column[kPointData] + i * kPointSize;
    Point p{text_of(c + kPointName), c[kPointDefault] != 0, {}};
    if (column[kPointWorld]) memcpy(&p.at, column[kPointWorld] + i * sizeof(Transform), sizeof(Transform));
    v.push_back(p);
    return v.size() < 20000;
  });
  return v;
}

void remember(const Transform& t) {
  std::lock_guard lk(g_mu);
  g_back = t, g_has_back = true;
}
void jump_name(const Jump& j, const std::string& name) {
  Text n{name.data(), name.size()};
  target_fn<void (*)(Text*, uint8_t*, void*, uint8_t)>(kJumpName)(&n, j.pending, j.fixed, kFade | kFadeShort);
}
// The jump by name first, for the stop of the fixed updates until streaming is done; the place then takes the name's place.
void jump_place(const Jump& j, const Transform& t) {
  jump_name(j, "lab");
  alignas(32) Transform at = t;
  target_fn<void (*)(Transform*, uint8_t*)>(kJumpPlace)(&at, j.pending);
}

std::string settled(std::string answer, bool& ok, DWORD ms) {  // until the jump is over
  const ULONGLONG from = GetTickCount64();
  Sleep(200);
  for (;;) {
    {
      std::lock_guard lk(g_mu);
      if (g_seen.any && g_seen.at > from + 100 && !g_seen.jumping) return answer;
    }
    if (GetTickCount64() - from > ms) return ok = false, json_str("the jump isn't over after " + std::to_string(ms / 1000) + " s");
    Sleep(50);
  }
}
constexpr DWORD kSettle = 90000;
const char* cannot(const Jump& j) {  // why not to jump now, or null
  if (j.ignores) return "the game has the player ignore jumps now";
  if (j.pending[kPendingHas] || j.pending[kPendingWait]) return "a jump is going on";  // ours would replace the game's
  return nullptr;
}

// --- verbs ------------------------------------------------------------------------------------------------------------------
std::string verb_where(const std::vector<std::string>&, bool& ok) {
  Seen s;
  Camera c;
  {
    std::lock_guard lk(g_mu);
    s = g_seen, c = g_camera;
  }
  if (!g_jump_ok) return ok = false, json_str("not hooked: see the log");
  const ULONGLONG now = GetTickCount64();
  if (!s.any || now - s.at > 3000) return ok = false, json_str("no player in a world");
  std::string o = "{" + place(s.player) + ",\"facing\":" + num(yaw_of(s.player)) + ",\"camera\":";
  if (c.any && now - c.at < 3000)
    o += "{\"x\":" + num(c.pos[0]) + ",\"y\":" + num(c.pos[1]) + ",\"z\":" + num(c.pos[2]) + ",\"yaw\":" + num(c.yaw) +
         ",\"pitch\":" + num(c.pitch) + "}";
  else
    o += "null";
  auto flag = [](bool b) { return b ? "true" : "false"; };
  return o + ",\"jumping\":" + flag(s.jumping) + ",\"streaming\":" + flag(s.streaming) + ",\"ignores_jumps\":" + flag(s.ignores) +
         ",\"world\":" + std::to_string(s.kind) + ",\"age_ms\":" + std::to_string(now - s.at) + "}";
}

bool number(const std::string& s, double& v) {
  char* end = nullptr;
  v = strtod(s.c_str(), &end);
  return end != s.c_str() && !*end && std::isfinite(v);
}

// teleport X Y Z [YAW [PITCH]] [via=JUMP POINT] | back
std::string verb_teleport(const std::vector<std::string>& args, bool& ok) {
  double v[5]{};
  size_t n = 0;
  std::string via;
  const bool back = !args.empty() && args[0] == "back";
  for (const auto& a : args) {
    if (back) break;
    if (a.rfind("via=", 0) == 0) via = a.substr(4);
    else if (n == 5 || !number(a, v[n++])) return ok = false, json_str("teleport X Y Z [YAW [PITCH]] [via=JUMP POINT], or back; not " + a);
  }
  if (!back && n < 3) return ok = false, json_str("teleport X Y Z [YAW [PITCH]] [via=JUMP POINT], or back");
  if (!via.empty()) {
    std::string r = ask<Jump>(g_jump, ok, [&](const Jump& j, bool& good) {
      if (auto* why = cannot(j)) return good = false, json_str(why);
      for (const Point& p : points_of(j))
        if (lower(p.name) == lower(via)) return remember(j.player), jump_name(j, p.name), std::string();
      return good = false, json_str("no jump point " + via + " in what is loaded");
    });
    if (ok) r = settled(r, ok, kSettle);
    if (!ok) return r;
  }
  std::string r = ask<Jump>(g_jump, ok, [&](const Jump& j, bool& good) {
    if (auto* why = cannot(j)) return good = false, json_str(why);
    Transform t = j.player;
    if (back) {
      std::lock_guard lk(g_mu);
      if (!g_has_back) return good = false, json_str("nowhere to go back to");
      t = g_back;
    } else {
      for (int i = 0; i < 3; i++) t.p[i] = float(v[i]);
      if (n > 3) set_yaw(t, v[3]);
    }
    if (via.empty()) remember(j.player);
    jump_place(j, t);
    TH_LOG("nav: teleport to %.2f %.2f %.2f, facing %.1f", t.p[0], t.p[1], t.p[2], yaw_of(t));
    std::string o = "{" + place(t) + ",\"facing\":" + num(yaw_of(t));
    if (n > 4) o += ",\"want\":{\"yaw\":" + num(v[3]) + ",\"pitch\":" + num(v[4]) + "}";
    return o + "}";
  });
  return ok ? settled(r, ok, kSettle) : r;
}

// jump list [PART] | jump NAME (or the only name with that in it)
std::string verb_jump(const std::vector<std::string>& args, bool& ok) {
  if (args.empty()) return ok = false, json_str("jump list [PART], or jump NAME");
  const bool list = args[0] == "list";
  const std::string part = lower(list ? args.size() > 1 ? args[1] : "" : args[0]);
  std::string r = ask<Jump>(g_jump, ok, [&](const Jump& j, bool& good) -> std::string {
    if (auto* why = list ? nullptr : cannot(j)) return good = false, json_str(why);
    std::vector<Point> all = points_of(j), found;
    for (const Point& p : all)
      if (lower(p.name).find(part) != std::string::npos) found.push_back(p);
    if (list) {
      std::string o = "[";
      for (const Point& p : found)
        o += (o.size() > 1 ? ",{" : "{") + ("\"name\":" + json_str(p.name)) + "," + place(p.at) + ",\"yaw\":" + num(yaw_of(p.at)) +
             (p.is_default ? ",\"default\":true}" : "}");
      return o + "]";
    }
    for (const Point& p : found)
      if (lower(p.name) == part) found = {Point(p)};
    if (found.size() != 1) {
      good = false;
      return json_str(std::to_string(found.size()) + " of the " + std::to_string(all.size()) + " loaded jump points have that in their name");
    }
    remember(j.player);
    jump_name(j, found[0].name);
    TH_LOG("nav: jump to %s", found[0].name.c_str());
    return "{\"name\":" + json_str(found[0].name) + "," + place(found[0].at) + "}";
  });
  return ok && !list ? settled(r, ok, kSettle) : r;
}

// travel list | travel ID: the game's own fast travel, with its loading. An id is from the list.
// DistrictMarkerDatabase: entries {u64 id, u64 zone, ...} of 24 bytes at +0x10, their number at +0x18.
std::string verb_travel(const std::vector<std::string>& args, bool& ok) {
  if (!g_travel_ok) return ok = false, json_str("not hooked: see the log");
  if (args.empty()) return ok = false, json_str("travel list, or travel ID");
  return ask<Travel>(g_travel, ok, [&](const Travel& t, bool& good) -> std::string {
    const uint8_t* entries;
    uint32_t n;
    memcpy(&entries, t.database + 0x10, 8);
    memcpy(&n, t.database + 0x18, 4);
    if (!entries || n > 4096) return good = false, json_str("the list of travel points isn't as expected");
    std::string o = "[";
    for (uint32_t i = 0; i < n; i++) {
      uint64_t id, zone;
      memcpy(&id, entries + 24 * i, 8);
      memcpy(&zone, entries + 24 * i + 8, 8);
      char b[32];
      snprintf(b, sizeof b, "%016llx", (unsigned long long)id);
      const bool known = target_fn<const uint8_t* (*)(uint64_t, const uint8_t*)>(kTravelEntry)(id, t.database) == entries + 24 * i;
      const uint8_t* data = known ? target_fn<const uint8_t* (*)(uint64_t, uint64_t, void*)>(kTravelData)(id, zone, t.zones) : nullptr;
      const std::string name = data ? text_of(data + 8) : "";
      if (args[0] == b) {
        if (name.empty()) return good = false, json_str("that point leads nowhere");
        memcpy(t.request, &id, 8);
        t.request[8] = 1;
        TH_LOG("nav: fast travel to %s", name.c_str());
        return "{\"id\":\"" + args[0] + "\",\"jump_point\":" + json_str(name) + "}";
      }
      o += (o.size() > 1 ? ",{\"id\":\"" : "{\"id\":\"") + std::string(b) + "\",\"jump_point\":" + json_str(name) + "}";
    }
    if (args[0] != "list") return good = false, json_str("no travel point " + args[0]);
    return o + "]";
  });
}

}  // namespace

void nav_view(const uint8_t* view) {
  if (!g_jump_ok) return;
  double m[12];  // rows right, up, forward, position
  memcpy(m, view + kView.view_to_world, sizeof m);
  Camera c{true, {m[9], m[10], m[11]}, std::atan2(m[6], m[8]) * kDeg, std::asin(std::fmax(-1, std::fmin(1, m[7]))) * kDeg, GetTickCount64()};
  std::lock_guard lk(g_mu);
  g_camera = c;
}

void nav_start() {
  if (!lab_active()) return;
  bool jump = true, travel = true;
  for (const Target* t : {&kApplyJump, &kJumpName, &kJumpPlace, &kPlayers, &kPlayersNext, &kPoints, &kPointsNext}) jump &= target_ok(*t);
  for (const Target* t : {&kTravel, &kTravelEntry, &kTravelData}) travel &= target_ok(*t);
  hook_batch_begin();
  g_jump_ok = jump && target_hook(kApplyJump, (void*)hk_jump, (void**)&o_jump);
  g_travel_ok = travel && target_hook(kTravel, (void*)hk_travel, (void**)&o_travel);
  hook_batch_end();
  TH_LOG("nav (lab only): moving the player %s, fast travel %s", g_jump_ok ? "available" : "off", g_travel_ok ? "available" : "off");
  lab_verb("where", verb_where);
  if (g_jump_ok) lab_verb("teleport", verb_teleport), lab_verb("jump", verb_jump);
  lab_verb("travel", verb_travel);
}

}  // namespace aberrant
