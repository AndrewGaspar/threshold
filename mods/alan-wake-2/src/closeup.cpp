#include "closeup.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "core/log.h"
#include "engine.h"
#include "flat.h"
#include "places.h"
#include "stereo_common/comfort.h"
#include "stereo_common/rows.h"

struct ID3D12CommandQueue;

namespace overlap {
namespace {

using namespace th::stereo_common;

// Runs for each player camera in every update of the game, on a game thread.
constexpr uint64_t kSignalMs = 250;  // a timeline had the camera this recently: a cutscene
std::atomic<uint64_t> g_held_at{0}, g_heard_at{0};
uint64_t (*o_cameras)(const uint8_t*, void*, void*, void*, void*);
uint64_t cameras_hook(const uint8_t* entity, void* a, void* b, void* c, void* d) {
  const uint8_t* active = field<const uint8_t*>(entity, kTimelineCameras);
  const uint64_t i = field<uint64_t>(entity, kTimelineIndex), now = GetTickCount64();
  if (active && field<uint32_t>(active, size_t(i) * 0x10 + 8)) g_held_at = now;
  g_heard_at = now;
  return o_cameras(entity, a, b, c, d);
}
bool recent(uint64_t at) { return at && GetTickCount64() - at < kSignalMs; }

constexpr int kRows = 32, kCols = 160;  // about so many samples: the most rows there can be, and the last one is near the lower edge
// What counts as near: something over this share of the picture. A clue at the lower edge covers 4 % of the case board's.
constexpr double kNearFraction = 0.05, kNearHeld = 0.02, kNearBoard = 0.003;
constexpr double kPollMs = 100;  // between readings; every update while a new shot has none

// What the picture shows, which says how strict the limit is.
//   play     loose and slow (comfort.h)
//   cutscene stereo.max_crossed, quick
//   held     something is looked at closely (an object, a note, a keypad, evidence): stereo.max_crossed_held, quick
//   board    the map or the case board: stereo.max_crossed, quick, and everything counts that isn't a speck. The screen distance is the
//            board's (stereo.flat_views), so that the limit is one on what stands out from the board
enum Kind { play, cutscene, held, board };
constexpr const char* kKinds[] = {"play", "cutscene", "held view", "board"};
std::atomic<double> g_held_limit{5}, g_lift{0.15};
std::atomic<bool> g_flat{true};

// The board's view goes on without a tick of its camera while the picture stands still (a pause of the game), or for a moment.
struct BoardView {
  bool on = false;
  uint32_t ticks = 0;
  double quiet = 0;  // s
  Pose last;
  // True: entered, left, or cut from one board to the other.
  bool update(uint32_t now, const Pose& p, bool cut, double dt) {
    if (places_camera(p.pos) == Whose::player) now = ticks, cut |= on;  // whatever that camera does, it isn't the one shown
    double d = 0;
    for (int k = 0; k < 3; k++) d += (p.pos[k] - last.pos[k]) * (p.pos[k] - last.pos[k]);
    const bool ticked = now != ticks, jumped = cut || d > 1.5 * 1.5 || dot3(p.fwd, last.fwd) < 0.9;
    quiet = ticked ? 0 : quiet + dt;
    ticks = now, last = p;
    const bool was = on;
    on = ticked || (on && quiet < 0.25 && !jumped);
    return on != was || (on && jumped);
  }
} g_view_of_board;
Board g_board;
Kind g_kind = play;
std::atomic<int> g_kind_now{0};
std::atomic<double> g_board_m{0};
double g_away = 0;  // s the camera hasn't been the player's
markers::Grid g_grid;
bool g_every = false;  // markers want each pair's depth

stereo_comfort::Limiter g_limit;
uint64_t g_pair = 0, g_want = 0;  // g_want: the update whose depth Present reads
std::atomic<uint32_t> g_read{0}, g_missed{0}, g_limited{0}, g_steps{0}, g_cuts{0}, g_lag{0};
std::atomic<double> g_near{0}, g_mm{0}, g_asked{0};
std::atomic<const char*> g_miss_why{""};

// In some cutscenes the engine's cut flag is up on every other update for seconds, with 3D off too [live, overlap-sync r1].
// Each would throw the shot's depth reading away and restart our history. Only the first of such a series is a
// cut; a camera that jumps meanwhile is one by the limiter's own test.
constexpr double kCutGap = 0.25;  // s without the flag before it counts again
bool new_cut(bool flag, double dt) {
  static double since = 1e9;
  since += dt;
  const bool cut = flag && since >= kCutGap;
  if (flag) since = 0;
  return cut;
}

double seconds() {
  static LARGE_INTEGER freq{}, last{};
  LARGE_INTEGER now;
  if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
  QueryPerformanceCounter(&now);
  const double dt = last.QuadPart ? double(now.QuadPart - last.QuadPart) / double(freq.QuadPart) : 0;
  last = now;
  return dt;
}

// The d3d texture of the last eye's linear depth, in the list of textures the graph keeps (as 0x12ee3b0 looks it up).
const void* linear_depth() {
  auto* list = global<const uint8_t*>(rva::kKeptTextures);
  const uint32_t n = global<uint32_t>(rva::kKeptTextures + 8);
  if (!list || n > 256) return nullptr;
  for (uint32_t i = 0; i < n; i++, list += kKeptSize) {
    auto* pooled = field<const uint8_t*>(list, kKeptTexture);
    if (field<uint64_t>(list, 0) == kLinearDepthName && !field<uint32_t>(list, kKeptKind) && pooled) return field<const void*>(pooled, 0);
  }
  return nullptr;
}

Kind kind_of(const Pose& p, double dt) {
  if (g_view_of_board.on) return board;
  if (recent(g_held_at)) return g_away = 0, cutscene;
  g_away = places_camera(p.pos) == Whose::other ? g_away + dt : 0;
  return g_held_limit > 0 && (places_cursor().on || g_away > 0.1) ? held : play;
}

}  // namespace

void closeup_config(const std::string& id, const std::string& v) {
  const double x = atof(v.c_str());
  if (id == "stereo.max_crossed_held") g_held_limit = std::clamp(x, 0.0, 20.0);
  else if (id == "stereo.flat_lift") g_lift = std::clamp(x, -2.0, 2.0);
  else if (id == "stereo.flat_views") g_flat = !(v == "0" || v == "false" || v == "off" || v == "no");
}

void closeup_prepare() {
  static const bool ok = install(rva::kTimelineCameras, reinterpret_cast<void*>(cameras_hook), reinterpret_cast<void**>(&o_cameras));
  static bool said = false;
  if (!ok && !said) said = true, TH_LOG("stereo: no cutscene signal: the close-up limit treats cutscenes like play (slow)");
  places_prepare();
}

const markers::Grid& closeup_grid() { return g_grid; }
void closeup_every_pair(bool on) { g_every = on; }
bool closeup_play() { return g_kind == play; }

void closeup_apply(Options& o, const void* view, bool cut, bool* step) {
  *step = false;
  const bool on = o.max_crossed > 0;
  const double m00 = field<double>(view, kView.view_to_clip);
  double m[12];
  memcpy(m, static_cast<const uint8_t*>(view) + kView.view_to_world, sizeof m);
  stereo_comfort::Frame f;
  f.id = ++g_pair;
  f.dt = seconds();
  f.separation = o.separation_mm / 1000;
  f.m00 = m00 > 0.05 && m00 < 50 ? m00 : 0;
  Pose p;
  for (int k = 0; k < 3; k++) f.pos[k] = p.pos[k] = m[9 + k], f.fwd[k] = p.fwd[k] = m[6 + k];
  f.cut = new_cut(cut, f.dt);
  const bool turned = g_view_of_board.update(places_board_ticks(), p, f.cut, f.dt);
  const Kind kind = kind_of(p, f.dt);
  if (turned) f.cut = true, *step = true;
  if (kind == board) g_board.update(f.id, p, turned || g_kind != board, f.dt);
  g_kind = kind, g_kind_now = kind;
  // In a board's view it only gets stricter: a clue that is picked up, carried and put down again changes the depth once at most.
  g_limit.s.up_hold = kind == board ? 1e9 : stereo_comfort::Settings{}.up_hold;
  g_limit.s.max_crossed = !on ? 0 : (kind == held ? g_held_limit.load() : o.max_crossed) / 100;
  f.cinematic = on && kind != play;
  const bool flat = kind == board && g_flat;
  if (on || flat || g_every) {
    static std::vector<float> z;
    uint64_t tag = 0;
    if (rows_result(z, std::max(4, global<int32_t>(rva::kRenderW) / kCols), &tag)) {
      g_grid = {kRows, int(z.size()) / kRows, z, tag};
      if (flat) *step |= g_board.measured(tag, board_depth(z));  // the first reading of a board: what it changes is a step
      z = g_grid.z;
      g_limit.measured(tag, stereo_comfort::near_depth(z, kind == board ? kNearBoard : kind == held ? kNearHeld : kNearFraction));
      g_read++;
      g_lag = uint32_t(f.id - tag);
    }
  }
  g_board_m = 0;
  if (flat && f.m00 > 0)
    if (const double d = g_board.distance(p); d > 0) o.convergence_m = screen_for(d, g_lift / 100, g_mm > 0 ? g_mm / 1000 : f.separation, f.m00), g_board_m = d;
  g_grid.board = g_board_m, g_grid.board_then = g_board_m > 0 ? g_board.distance_at(g_grid.pair) : 0;
  f.screen = o.convergence_m;
  const double e = g_limit.update(f);
  if (on || flat || g_every) {
    static double since = 1e9;  // ms
    since += f.dt * 1000;
    if (g_every || g_limit.waiting() || (flat && !g_board_m) || since >= kPollMs) g_want = f.id, since = 0;
  }
  if (on && g_limit.snapped()) *step = true;
  if (*step) g_steps++;
  if (e < f.separation) g_limited++;
  g_near = g_limit.near_m(), g_mm = e * 1000, g_asked = g_limit.requested_disparity() * 100;
  g_cuts = uint32_t(g_limit.cuts());
  o.separation_mm = e * 1000;
}

// The copy goes to the game's own queue, behind the update it is of. Not to the swap chain's: with frame generation that is one of
// Streamline's, which waits for its turn to present, and by then the game has often cleared the texture for its next update.
void closeup_present() {
  const uint64_t want = g_want;
  if (!want) return;
  g_want = 0;
  const void* d = linear_depth();
  const uint8_t* direct = global<const uint8_t*>(rva::kDirectQueue);
  auto* queue = direct ? field<ID3D12CommandQueue*>(direct, kQueueD3d) : nullptr;
  if (d && rows_request(kD3dTexture, d, global<uint32_t>(rva::kRenderW), global<uint32_t>(rva::kRenderH), queue, kRows, want))
    return;
  g_miss_why = d ? rows_why() : "no linear depth";
  if (!g_missed++) TH_LOG("stereo: the close-up limit has no depth reading: %s", g_miss_why.load());
}

std::string closeup_status() {
  char b[500];
  snprintf(b, sizeof b,
           "separation %.2f mm, near %.2f m, it asks for %.2f %%, %s, board at %.2f m, cutscene %s (signal %s), readings %u (%u updates old), missed "
           "%u%s%s, limited in %u updates, steps %u, cuts %u",
           g_mm.load(), g_near.load(), g_asked.load(), kKinds[g_kind_now], g_board_m.load(), recent(g_held_at) ? "yes" : "no",
           recent(g_heard_at) ? "alive" : "silent", g_read.load(),
           g_lag.load(), g_missed.load(), g_missed ? ": " : "", g_missed ? g_miss_why.load() : "", g_limited.load(), g_steps.load(), g_cuts.load());
  return b;
}

}  // namespace overlap
