// A stand-in for CONTROLResonant.exe: loads the built dxgi.dll and checks what its hooks do, without
// the game or a GPU (test/run, under Wine). It maps memory at the game's RVAs, gives itself the game's
// header fields, and puts there the published first bytes of each hooked function, continued by code of
// our own. So it checks signatures, hook relocation, the camera copy and the trace; not the game.
#include <windows.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

extern "C" IMAGE_DOS_HEADER __ImageBase;
static uint8_t* volatile const g_base = reinterpret_cast<uint8_t*>(&__ImageBase);  // volatile: past its declared size
static uint8_t* const base = g_base;
static int fails = 0;
#define CHECK(c) \
  do { \
    bool ok_ = (c); \
    printf("%s line %d: %s\n", ok_ ? "ok  " : "FAIL", __LINE__, #c); \
    fails += !ok_; \
  } while (0)

static std::vector<uint8_t> hex(const char* s) {
  std::vector<uint8_t> v;
  for (; *s; s++) {
    if (*s == ' ') continue;
    v.push_back(s[0] == '?' ? 0 : uint8_t(strtoul(std::string(s, 2).c_str(), nullptr, 16)));
    s++;
  }
  return v;
}
static void rel32(uint8_t* at, const uint8_t* target) {  // `at` = the 4 bytes of a call/jmp
  int32_t d = int32_t(target - (at + 4));
  memcpy(at, &d, 4);
}
static uint8_t* thunk(uint8_t* p, void* fn) {  // mov rax, fn; jmp rax
  p[0] = 0x48, p[1] = 0xb8;
  memcpy(p + 2, &fn, 8);
  p[10] = 0xff, p[11] = 0xe0;
  return p;
}

struct alignas(32) Opt {
  uint8_t b[0x2e8];
};
static const uint8_t* seen_ptr;
static Opt seen;
static int renders, ends, presents;
static uint8_t self_obj[0x800];

template <typename... A>
static void game(uintptr_t rva, A... a) {
  reinterpret_cast<void (*)(A...)>(base + rva)(a...);
}
template <typename T>
static T& at_of(void* p, size_t offset) {
  return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + offset);
}
template <typename T>
static T& at(uintptr_t rva) {
  return *reinterpret_cast<T*>(base + rva);
}

// What a real renderFrame does that the pair depends on, one record per call.
struct Kept {
  void* list;
  uint32_t count, capacity;
};
struct Call {
  double x;               // the camera's position
  bool hud, cut;
  uint32_t viewport;      // Streamline's
  double previous;        // the camera position the previous frame left
  float jitter;           // and its jitter
  void* kept;             // the graph's textures of the previous frame
  int stores, paints, culls;
  // What begin or the update's messages left for this call, before the call uses it up.
  bool constants, scene_reset, history_reset;
  size_t ssao;            // the call that made the ambient occlusion history, + 1
  size_t volume, light, taa;  // the call that made each of these histories, + 1
  bool volume_valid;
  uint32_t effects, passes, particles, particle_draws;
  std::vector<int> steps;   // the effect commands it ran, by number
  uint32_t shapes = 0;      // it drew, its own included
  int videos;               // steps of a video, in the world and in the HUD
  uint32_t out[2] = {}, in[2] = {};      // output and render width and height
  uint32_t shape = 0;                    // the output width that the picture's shape comes from, 0: the reads disagree
  uint32_t ui_width = 0, ui_painted = 0, ui_from = 0;  // of the HUD texture laid over it: width, when painted, painted how wide
  const void* ui_shown = nullptr;        // the texture itself
  uint32_t ui_back_width = 0, ui_back_of = 0;  // and the backdrop its panels show: the width the page took it for, the render it is of
};
static std::vector<Call> calls;

// begin's part and the once-per-update data (feasibility.md section 13). The GPU is always done here, so
// a frame's memory goes at the first end that finds its fence: freed_early counts frames still in use.
struct Fence {
  uint64_t frame, fence[2];
};
struct Command {
  uint8_t b[0x700];
  uint32_t& particles() { return *reinterpret_cast<uint32_t*>(b + 0x648); }
};
static Fence fences[64];
static Command commands[16];
static void* command_lists[3][16];
static std::vector<int> queued_commands{0, 1, 2};  // the effect commands of an update
static uint8_t constants_obj[16], fx_obj[0x100], ssao_obj[0x200], volume_obj[0x100], light_obj[0x100], taa_obj[0x900];
static int freed_early;
static int ui_queue, ui_worst;                  // UI frames queued by the updates; the most one paint found
static void (*between)();                       // runs after the next first eye, before the second
static bool nothing_to_draw;                    // end leaves the back buffer as it is
static bool scene_reset, settings_changed;  // for the next update

// Lens flares as the engine does them (LAB.md, Results of the main session): a sample per render, but the time counted
// in updates; and their occlusion queries, polled before and drawn after. A query has four results in flight. One that is
// polled in the update that drew it returns what an older query left there: here, far too many pixels.
struct Query {
  uint64_t f[0x20];
  uint32_t result[4];
  uint64_t drawn_in[4];
  uint64_t& drawn() { return f[0]; }
  uint64_t& read() { return f[1]; }
  uint32_t& pixels() { return *reinterpret_cast<uint32_t*>(f + 0x10); }
  uint64_t& polled() { return f[0x11]; }
};
struct Flare {
  uint8_t b[0x90];
  float samples[4];
  Query*& query(int k) { return *reinterpret_cast<Query**>(b + 0x38 + 8 * k); }  // pixels seen, and in all
  uint64_t& index() { return *reinterpret_cast<uint64_t*>(b + 0x48); }
  uint64_t& held() { return *reinterpret_cast<uint64_t*>(b + 0x50); }
  float& fade() { return *reinterpret_cast<float*>(b + 0x6c); }
  uint64_t& seen() { return *reinterpret_cast<uint64_t*>(b + 0x80); }
};
struct List {
  uint64_t count;
  void* data;
};
constexpr int kFlares = 5;
static Query queries[2 * kFlares];
static Flare flares[kFlares];
static std::vector<int> flares_in[2];  // which are in view for odd and even calls (left and right eye in a pair)
static bool hidden[2][kFlares];        // behind something, for that eye
static std::vector<float> light[kFlares];  // each flare's brightness, per time it was drawn
static int polled_early, query_draws[2 * kFlares];
static void t_poll(Query* q) {
  for (; q->read() < q->drawn(); q->read()++) {
    const int i = q->read() & 3;
    if (q->drawn_in[i] == at<uint64_t>(0x6172590)) polled_early++, q->pixels() = 7777;
    else q->pixels() = q->result[i];
  }
}
static void t_flares(void*, void*, uint64_t n, Flare** list) {
  const uint64_t now = at<uint64_t>(0x6172590);
  for (uint64_t i = 0; i < n; i++) {
    Flare& f = *list[i];
    Query &seen = *f.query(0), &all = *f.query(1);
    const bool fresh = seen.polled() == now && all.polled() == now;
    f.samples[f.index()] = fresh && all.pixels() ? float(seen.pixels()) / float(all.pixels()) : 0;
    f.index() = (f.index() + 1) % 4, f.held() = std::min<uint64_t>(f.held() + 1, 4);
    if (f.seen() != now - 1) f.index() = f.held() = 0, std::fill(f.samples, f.samples + 4, 0.f);
    f.seen() = now;
    f.fade() = std::min(f.fade() + .25f, 1.f);
    float sum = 0;
    for (uint64_t k = 0; k < f.held(); k++) sum += f.samples[k];
    light[&f - flares].push_back(f.held() ? f.fade() * sum / f.held() : 0);
  }
}
static void t_draw_queries(void*, void*, List* l) {
  for (uint64_t i = 0; i < l->count; i++) {
    Query* q = static_cast<Query**>(l->data)[i];
    const int n = int(q - queries), slot = q->drawn() & 3;
    if (q->drawn() >= 3) q->read() = std::max(q->read(), q->drawn() - 3);
    q->result[slot] = n % 2 || !hidden[calls.size() % 2][n / 2] ? 100 : 0;
    q->drawn_in[slot] = at<uint64_t>(0x6172590);
    q->drawn()++, query_draws[n]++;
  }
}

// Videos: a step per call.
static int videos;
static uint8_t video_obj[0x40];
static void t_videos(void*, float, float, uint8_t which) { videos += which; }

// The cinematics system: whether a timeline controls the camera, and takes the controls away.
static bool cinematic;
static uint8_t cine_env[4], cine_events[0x400];
static void t_cinematics(uint8_t* env) { env[0] = cinematic; }

static uint32_t& fx_count(int off) { return *reinterpret_cast<uint32_t*>(fx_obj + off + 8); }
static void fake_begin() {
  ++at<uint32_t>(0x5ed7400), ++at<uint64_t>(0x6172590);
  ui_queue++;
  static uint8_t tokens[8];
  at<const void*>(0x5cd49e0) = &tokens[at<uint32_t>(0x5ed7400) % 8];
  at<void*>(0x6172618) = constants_obj;
  at<uint8_t>(0x611975b) = std::exchange(scene_reset, false);
  if (std::exchange(settings_changed, false)) at<uint8_t>(0x611975e) = 1;
  fx_count(0x28) = uint32_t(queued_commands.size()), fx_count(0x38) = 1, fx_count(0x48) = 1;
  for (size_t i = 0; i < queued_commands.size(); i++) command_lists[0][i] = &commands[queued_commands[i]];
  commands[2].particles() = 1;
}
static int stores, paints, culls, draw_path;
static uint8_t view_obj[0x600], cull_obj[0x100], ctx[0x1000], src_obj[0x100];
static void* ctx_ptr = ctx;
static constexpr int W = 1920, H = 1080;

// The back buffer: what was drawn where since the last clear.
struct Box {
  int x, y, w, h;
  bool operator==(const Box&) const = default;
};
struct Drawn {
  Box at, clip;
  size_t call;
};
static std::vector<Drawn> screen;
static Box vp, clip;
static void t_clear(void*, void*, const float*) { screen.clear(); }
static void* bound;
static void t_bind(void*, void* target, void*);
static void t_viewport(void*, int x, int y, int w, int h) { vp = {x, y, w, h}; }
static void t_scissor(void*, int l, int t, int r, int b) { clip = {l, t, r - l, b - t}; }
static void* t_context() { return &ctx_ptr; }
static bool fg_draws();  // into the picture without HUD, not onto the screen
static void t_draw() {
  if (!fg_draws()) screen.push_back({vp, clip, calls.size() - 1});
}
// The HUD: a view's texture is painted at the size asked for, and laid over the picture texel by texel.
struct UiTexture {
  const void* d3d = &size;
  uint32_t w, h, pad = 1;
  uint8_t format;
  uint32_t size[32] = {w, h, 0, 0, 0, format};  // the resource is at 0x58
  uint32_t painted = 0, from = 0;  // which paint, and how wide it was then
  uint32_t back_width = 0, back_of = 0;  // the backdrop it was painted with: the width the page was told, and whose picture it holds
  bool shader = false;             // what it may be used for now: read by a shader, or drawn into
};
struct UiNode {  // of a std::map
  UiNode *left, *parent, *right;
  uint8_t colour, end;
  uint8_t b[0x80 - 0x1a + 0x18];
  uint8_t& shown() { return reinterpret_cast<uint8_t*>(this)[0x38]; }
  uint32_t& kind() { return *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(this) + 0x8c); }
  UiTexture*& texture() { return *reinterpret_cast<UiTexture**>(reinterpret_cast<uint8_t*>(this) + 0x98); }
};
alignas(16) static uint8_t ui_nodes[5][0x100];  // the end, then in order: 1 full-screen, 2 hidden, 3 in the world, 4 full-screen
static uint8_t ui_obj[0x100], ui_inner[0x900];
static UiNode* ui_node(int i) { return reinterpret_cast<UiNode*>(ui_nodes[i]); }
static std::vector<UiTexture*> ui_taken;  // from the pool, by the mod
static int ui_faults, ui_draws;
static UiTexture ui_scene{.w = 1, .h = 1, .format = 0x0a};  // the picture so far; `painted` = the render that made it
static const uint32_t* ui_backdrop;  // the page's: registered when the texture or its size changes, as the game does it
static uint32_t ui_back_width, ui_registered;
static bool ui_library;  // the paint goes through the library (fake_ui.h)
static UiTexture* ui_layer;
static UiTexture* ui_of(const void* d3d) {
  if (d3d == ui_scene.d3d) return &ui_scene;
  if (ui_library && ui_layer && d3d == ui_layer->d3d) return ui_layer;
  for (UiTexture* t : ui_taken) if (t->d3d == d3d) return t;
  for (int i = 1; i < 5; i++) if (UiTexture* t = ui_node(i)->texture(); t && t->d3d == d3d) return t;
  return nullptr;
}
#include "fake_ui.h"
static void ui_make() {
  UiNode *end = ui_node(0), *n[5] = {end, ui_node(1), ui_node(2), ui_node(3), ui_node(4)};
  end->end = 1, end->left = n[1], end->parent = n[3], end->right = n[4];
  *n[3] = {n[2], end, n[4], 1, 0, {}}, *n[2] = {n[1], n[3], end, 1, 0, {}};
  *n[1] = {end, n[2], end, 0, 0, {}}, *n[4] = {end, n[3], end, 1, 0, {}};
  n[1]->shown() = n[3]->shown() = n[4]->shown() = 1, n[3]->kind() = 1;
  void *head = end, *inner = ui_inner;
  memcpy(ui_obj + 0x20, &head, 8), memcpy(ui_obj + 0x50, &inner, 8);
}
static void t_barrier_target(void* d3d) { if (UiTexture* t = ui_of(d3d)) t->shader = false; else ui_faults++; }
static void t_barrier_shader(void* d3d) { if (UiTexture* t = ui_of(d3d)) t->shader = true; else ui_faults++; }
static UiTexture* hall_take(const uint32_t* desc);  // fake_hall.h
static bool hall_give(UiTexture* t);
static void hall_render(const uint8_t* options);
static bool hall_on;
static void depth_render();  // fake_depth.h
static void depth_present();
static bool depth_on;
static void t_take(void* pool, const uint32_t* desc, const char* name, UiTexture** out) {
  if (desc[4] == 0x77 || (hall_on && desc[4] == 4)) return void(*out = hall_take(desc));
  ui_faults += pool != ui_inner || *out || !*name || desc[2] != 1 || desc[3] != 1 || desc[5] != 1 || desc[10] != ~0u;
  ui_taken.push_back(*out = new UiTexture{.w = desc[0], .h = desc[1], .format = uint8_t(desc[4])});
  if (ui_library) at_of<void*>((void*)(*out)->d3d, 0x58) = ui_resource();
}
static void t_draw_gamma(void* from, void* to) {  // binds the target itself, like the game's
  for (UiTexture* t : ui_taken) {
    if (t != to) continue;
    UiTexture* f = ui_of(*static_cast<void**>(from));  // all it reads of the source: the d3d texture
    ui_faults += t->shader || !f->shader, ui_draws++;
    if (ui_library) ui_pictures[t->d3d] = ui_pictures[f->d3d];
    t->painted = f->painted, t->from = f->from, t->back_width = f->back_width, t->back_of = f->back_of;
    return;
  }
  game(0x1d70540, (void*)ctx, to, (void*)nullptr);
  t_draw();
}
static void t_backdrop(void*, const uint32_t* d3d) {
  if (d3d != ui_backdrop || d3d[0] != ui_back_width) ui_registered++;
  ui_backdrop = d3d, ui_back_width = d3d[0];
}
// Where in the picture (0..1) a panel shows it at `x` (0..1) of the page: nowhere past the backdrop's edge.
static double panel_shows(const Call& c, double x) {
  const double at = x * c.ui_from / std::max(c.ui_back_width, 1u);
  return at <= 1 ? at : -1;
}
static void t_cull(void*) { culls++; }
static void t_store() { stores++; }
static void t_paint(void*, uint32_t w, uint32_t h) {
  paints++;
  for (int i : {1, 2, 3, 4}) {
    UiNode* n = ui_node(i);
    if (n->kind()) w = h = 64;
    if (UiTexture*& t = n->texture(); !t || t->w != w || t->h != h) delete t, t = new UiTexture{.w = w, .h = h, .format = 0x0f};
    n->texture()->painted = uint32_t(paints), n->texture()->from = w, n->texture()->shader = true;
    if (UiTexture* b = ui_of(ui_backdrop)) ui_faults += !b->shader && b != &ui_scene, n->texture()->back_width = ui_back_width, n->texture()->back_of = b->painted;
    else ui_faults++;
    if (ui_library) {
      if (!at_of<void*>((void*)n->texture()->d3d, 0x58)) at_of<void*>((void*)n->texture()->d3d, 0x58) = ui_resource();
      at_of<const void*>(ui_backend, 0x858) = ui_backdrop;
      game(0x353d580, (void*)ui_obj, (void*)(ui_nodes[i] + 0x28), int(w), int(h), char(0));
    }
    if (n->kind()) w = at<uint32_t>(0x6172540) * (ui_node(1)->texture()->w / std::max(at<uint32_t>(0x6172540), 1u)), h = at<uint32_t>(0x6172544);
  }
  ui_worst = std::max(ui_worst, std::exchange(ui_queue, 0));
}

// The effect graphs' sizes (0x1b252a0): the game's globals into the graphs' resource {render, post, output, .., changed}.
static uint32_t graph[10];
static int graph_changes;
static void t_graph_sizes(void*, const uint8_t* enabled, void*, uint8_t* sizes) {
  if (!*enabled) return;
  sizes[0x24] = memcmp(sizes, base + 0x5cb6768, 0x18) != 0;
  memcpy(sizes, base + 0x5cb6768, 0x18);
  graph_changes += sizes[0x24];
}

// Frame generation as the game does it: the settings go into the renderer and two globals (0x30174f0), the
// swapchain is made for them (0x3018de0: 0 plain, 1 DLSS, 2 FSR), and Streamline's switch follows in the frame.
static uint32_t& fg_dlss = *reinterpret_cast<uint32_t*>(self_obj + 0x61c);
static uint32_t& fg_fsr = *reinterpret_cast<uint32_t*>(self_obj + 0x620);
static int swapchain_kind, fg_frames;  // fg_frames: ends and presents that found it on, either kind
static void t_mode(void*, int dlss, int fsr) { swapchain_kind = dlss ? 1 : fsr ? 2 : 0; }
static void swapchain_mode() {
  game(0x3018de0, (void*)self_obj, 1920, 1080, 1920, 1080, 1, int(fg_dlss), int(fg_fsr));
}
static void set_fg(uint32_t dlss, uint32_t fsr) {
  fg_dlss = dlss, fg_fsr = fsr;
  at<uint32_t>(0x611a228) = dlss, at<uint8_t>(0x611975a) = dlss == 6;
  swapchain_mode();
}
static void count_fg() { fg_frames += at<uint32_t>(0x5cd4a24) || at<uint8_t>(0x5cd4a1d) || swapchain_kind || fg_fsr; }

// Streamline's part (feasibility.md section 15): tags per viewport and frame, options per viewport, and at each present what
// it would generate from. The game copies its pictures for it into five textures, made where there is none.
struct Texture {
  uint8_t b[0x40];
  size_t call;  // the render whose picture it holds
  uint32_t w, h;
  Box drawn;  // where end drew into it, for the picture without HUD
};
struct SlView {
  uint32_t mode = 0, frames = 0, flags = 0;
  float target = 0;
  uint32_t part[4]{};  // part: top, left, width, height; no width: all of it
  int options = 0;                                      // times the options came
  const void* tagged = nullptr;                         // the frame its pictures were tagged for
  Texture* pictures[5]{};
};
static std::map<uint32_t, SlView> sl;
static constexpr uintptr_t kFgPictures[] = {0x5cd4a38, 0x5cd4a40, 0x5cd4a48, 0x5cd4a50, 0x5cd4a58};
static int hud_pictures;  // made without HUD
static int textures_made, textures_ended, textures_freed, sl_refuses;  // sl_refuses: this viewport's options
// The end's target decides the viewport (0x1d70867): the screen, or the picture without HUD.
static void t_bind(void*, void* target, void*) {
  auto* t = at<Texture*>(0x5cd4a40);
  bound = target;
  vp = clip = t && target == t ? Box{0, 0, int(t->w), int(t->h)} : Box{0, 0, W, H};
}
static bool fg_draws() {
  auto* t = at<Texture*>(0x5cd4a40);
  if (!t || bound != t) return false;
  return t->drawn = vp == clip ? vp : Box{}, true;
}
static void t_make_picture(Texture** kept, const char* name, uint32_t w, uint32_t h, uint8_t format) {
  ui_faults += !*name || format != 24;
  if (*kept && (*kept)->w == w && (*kept)->h == h) return;
  *kept = new Texture{.w = w, .h = h}, hud_pictures++;
}
static void t_tag_pictures(void*, uint8_t format) {
  if (!at<uint32_t>(0x5cd4a24)) return;
  SlView& v = sl[at<uint32_t>(0x5cd49d0)];
  v.tagged = at<const void*>(0x5cd49e0);
  for (int i = 0; i < 5; i++) {
    auto*& t = at<Texture*>(kFgPictures[i]);
    // Without HUD, as shown, distortion: as wide as the output; depth and motion as the render. Made anew at another size.
    const uint32_t w = at<uint32_t>(i == 2 || i == 3 ? 0x6172548 : 0x6172540);
    if (i == 1) game(0x1d9e580, (void*)&t, (void*)"picture", at<uint32_t>(0x6172540), at<uint32_t>(0x6172544), format);
    else if (!t || t->w != w) t = new Texture{.w = w}, textures_made++;
    t->call = calls.size(), v.pictures[i] = t;
  }
}
static int t_set_tag(const void* token, const uint8_t* viewport, const uint8_t* tag, uint32_t n, void*) {
  uint32_t view, type;
  memcpy(&view, viewport + 0x20, 4), memcpy(&type, tag + 0x28, 4);
  if (n != 1 || type != 53 || token != at<const void*>(0x5cd49e0) || *reinterpret_cast<void* const*>(tag + 0x20)) return 9;
  memcpy(sl[view].part, tag + 0x30, 16);
  return 0;
}
// What sl.dlss_g.dll 2.12.130 makes of the viewports at a present (feasibility.md section 15): one count for all of them. Fixed:
// the highest asked for. Dynamic: from the time since the frame before and the highest target, or the monitor's rate.
static uint32_t sl_now = 1, sl_dynamic = 0;  // pictures for the last present; dynamic mode's last count
static float sl_rate = 60, sl_refresh = 240, sl_target;  // pairs per second, as the test says; what was aimed at
static int sl_apart, sl_alone;               // presents whose viewports disagreed; with one half generated and the other not
static std::vector<uint32_t> sl_shown;
static void sl_present() {
  uint32_t mode = 0, most = 0, on = 0;
  float target = 0;
  const SlView* first = nullptr;
  bool part = false;
  for (auto& [n, v] : sl) {
    if (!v.mode) continue;
    if (first && (v.mode != first->mode || v.frames != first->frames || v.flags != first->flags || v.target != first->target)) sl_apart++;
    if (!first) first = &v;
    on++, part |= v.part[2] != 0;
    most = std::max(most, v.frames), target = std::max(target, v.target);
    if (mode != 1) mode = v.mode;
  }
  sl_alone += part && on != 2;
  if (mode == 3) {
    sl_target = target > 0 ? target : sl_refresh;
    const float x = sl_target / sl_rate - 1;
    sl_dynamic = std::clamp(fabsf(x - float(sl_dynamic)) < .8f ? int(sl_dynamic) : int(roundf(x)), 0, 5), most = sl_dynamic;
  }
  sl_shown.push_back(sl_now = mode ? most + 1 : 1);
}
static int t_get_state(const uint8_t*, uint8_t* state, const void*) {
  state[0x30] = uint8_t(sl_now), state[0x34] = 5, state[0x50] = 1;
  return 0;
}
static int t_send_options(const uint8_t* viewport, const uint8_t* o) {
  uint32_t view;
  memcpy(&view, viewport + 0x20, 4);
  if (sl_refuses == int(view) && *reinterpret_cast<const uint32_t*>(o + 0x20)) return 7;  // off is always taken
  SlView& v = sl[view];
  memcpy(&v.mode, o + 0x20, 12), memcpy(&v.target, o + 0x74, 4), v.options++;
  return 0;
}
static void t_fg_options() {
  uint8_t state[0x58]{}, o[0x78]{};
  auto& get = at<int (*)(const uint8_t*, uint8_t*, const void*)>(0x5ed7938);
  auto& send = at<int (*)(const uint8_t*, const uint8_t*)>(0x5ed7940);
  if (!get) get = t_get_state;
  get(&at<uint8_t>(0x5cd49b0), state, nullptr);
  const uint32_t type = 0xfac5f1cb, mode = at<uint8_t>(0x5cd4a1d) ? 3 : at<uint32_t>(0x5cd4a24) != 0,
                 more[] = {mode, std::min(std::max(at<uint32_t>(0x5cd4a24), 1u), 5u), 8};
  memcpy(o + 8, &type, 4), memcpy(o + 0x20, more, 12);
  const uint64_t version = 5;
  memcpy(o + 0x18, &version, 8);
  if (mode == 3) memcpy(o + 0x74, &at<float>(0x5cd4a20), 4);
  if (!send) send = t_send_options;
  send(&at<uint8_t>(0x5cd49b0), o);
}
static void t_end_texture(uint8_t*) { textures_ended++; }
static void t_free_texture(void*) { textures_freed++; }

// The probe ([debug] probe): a constant and a shader per render; at a cut the second render lacks both.
static bool lacks;       // from the next cut on
static int constants_set, shaders_found;
static void t_constant() { constants_set++; }
static void t_shader() { shaders_found++; }
static void probe_draws() {
  if (!lacks || calls.size() % 2 == 0) {
    const float fade[4] = {lacks ? 1.f : 0.f};
    game(0x1da3c10, 5, (const void*)fade, uint64_t(0));
    struct { const char* p; size_t n; } name{"to_black", 8};
    static uint8_t program[0x100];
    const uint32_t string[2] = {0x10000000, 4};
    memcpy(program + 0x68, string, 8), memcpy(program + 0x70, "fade", 4);
    game(0x31dfed0, (void*)program, (void*)&name);
  }
}

// The shape engine: a queue the update fills (a fade), to which each render adds a shape of its own; end empties it.
static uint8_t shape_obj[14 * 0xe8];
static uint32_t& shapes(size_t at = 0x88, int queue = 3) { return *reinterpret_cast<uint32_t*>(shape_obj + queue * 0xe8 + at); }
static int shape_frees, shape_frees_run;
static void t_shapes_clear() {
  for (size_t at : {0x68, 0x88, 0x98, 0xa8}) shapes(at) = 0;
  shape_frees_run += int(std::exchange(shapes(0x78), 0));
}

// The scene for the rays: a mesh is built, its size read two counted renders later, its old memory freed one after that. The
// graphics card is an update behind, as it may be: work that comes sooner than two updates after its cause is a fault.
struct RayScene {
  uint8_t b[0x600];
  uint64_t& count() { return *reinterpret_cast<uint64_t*>(b + 0x550); }
};
static RayScene ray_scene;
static int ray_begins, ray_updates, ray_faults;
static bool ray_ready, ray_traced_old;  // built in this update; some eye traced without that
static uint64_t mesh_count, mesh_update;
// The histories in globals, one of the pool's textures each: made when missing, and it holds the call that drew it last.
constexpr uintptr_t kRayKept[] = {0x611fcc0, 0x611fcc8, 0x611fd00, 0x611fd08, 0x611fd58, 0x6120240, 0x61196e0, 0x61196e8, 0x6119b10};
static int pool_used;
static std::vector<size_t> ray_history[9];  // per call: the call that made what it found, + 1
static void t_give_back(size_t* t) {
  if (hall_on && hall_give(reinterpret_cast<UiTexture*>(t))) return;
  if (auto i = std::find(ui_taken.begin(), ui_taken.end(), reinterpret_cast<UiTexture*>(t)); i != ui_taken.end()) {
    delete *i, ui_taken.erase(i);
    return;
  }
  delete t, pool_used--;
}
static void t_ray_begin() { ray_begins++; }
static void t_ray_update() {
  ray_updates++;
  if (mesh_update && ray_scene.count() == mesh_count + 2) {
    ray_faults += at<uint64_t>(0x6172590) < mesh_update + 2;
    mesh_update = 0;
  }
  if (!mesh_update) mesh_count = ray_scene.count(), mesh_update = at<uint64_t>(0x6172590);
}
static void t_ray_build() { ray_scene.count()++, ray_ready = true; }
static void ray_passes() {
  const float camera[4] = {};
  game(0x3040040, (void*)&ray_scene);
  game(0x30411a0, (void*)&ray_scene);
  game(0x3042820, (void*)&ray_scene, (void*)camera, camera);
  ray_traced_old |= !ray_ready;
  for (int i = 0; i < 9; i++) {
    size_t*& t = at<size_t*>(kRayKept[i]);
    if (!t) t = new size_t(0), pool_used++;
    ray_history[i].push_back(std::exchange(*t, calls.size() + 1));
  }
}

// The instructions that read the output width for the picture's shape: what they read now.
constexpr uintptr_t kShapeReads[] = {0x2ff6abd, 0x2ff6ce9, 0x2ff3301};
static uint32_t shape_width() {
  uint32_t w = 0;
  for (uintptr_t r : kShapeReads) {
    int32_t d;
    memcpy(&d, base + r + 4, 4);
    const uint32_t v = at<uint32_t>(r + 8 + d);
    if (w && v != w) return 0;
    w = v;
  }
  return w;
}
static Call* ui_call;
static void t_composite(void* ui, const uint32_t* target) {
  ui_faults += ui != ui_obj;
  for (int i : {1, 4}) {
    UiTexture* t = ui_node(i)->texture();
    ui_faults += !t->shader || t->h != target[1] || (!ui_library && t->painted != uint32_t(paints));  // this update's
    if (i == 4 && !ui_library) ui_faults += t->w != ui_call->ui_width || t->painted != ui_call->ui_painted;
    ui_call->ui_width = t->w, ui_call->ui_painted = t->painted, ui_call->ui_from = t->from;
    if (i == 1) ui_call->ui_shown = t->d3d;
    ui_call->ui_back_width = t->back_width, ui_call->ui_back_of = t->back_of;
  }
}

#include "fake_cull.h"

static DWORD slow_ms;
static void fake_render(void* self, const uint8_t* o) {
  renders++;
  seen_ptr = o;
  memcpy(&seen, o, sizeof seen);
  auto* me = static_cast<uint8_t*>(self);
  swapchain_mode();
  at<uint32_t>(0x5cd4a24) = at<uint32_t>(0x611a228), at<uint8_t>(0x5cd4a1d) = at<uint8_t>(0x611975a);
  double x;
  memcpy(&x, o + 0x10 + 0xb0, 8);
  Call c{x, o[9] != 0, at<uint8_t>(0x6172561) != 0, at<uint32_t>(0x5cd49d0), 0, 0, at<Kept>(0x6119610).list, stores, paints, culls};
  c.videos = videos;
  memcpy(&c.previous, view_obj + 0x3b0, 8);
  memcpy(&c.jitter, me + 0x498, 4);
  if (o[8]) {
    game(0x3000100, self);
    game(0x321f900);
    if (at<uint8_t>(0x61190f3)) ray_passes();
  }
  memcpy(c.out, &at<uint32_t>(0x6172540), 8), memcpy(c.in, &at<uint32_t>(0x6172548), 8);
  c.shape = shape_width();
  if (o[9]) {
    ui_scene.w = ui_scene.size[0] = c.out[0], ui_scene.h = ui_scene.size[1] = c.out[1], ui_scene.shader = false;
    ui_scene.painted = uint32_t(calls.size() + 1);
    game(0x353dee0, (void*)ui_obj, (void*)ui_scene.d3d);
    game(0x353e010, (void*)ui_obj, (void*)&at<uint32_t>(0x6172540));
    game(0x353e040, (void*)ui_obj, c.out[0], c.out[1], 0, 0);
    ui_call = &c;
    game(0x353e3c0, (void*)ui_obj, (void*)c.out, (void*)nullptr, (void*)nullptr, char(0), (void*)(me + 0x5b0));
  }
  if (o[8]) game(0x1d9d240, (void*)src_obj, uint8_t(24));
  if (o[8] && at<int>(0x5ed7d10 + 5 * 0x10 + 8)) probe_draws();
  if (o[8]) {
    std::vector<Flare*> in;
    std::vector<Query*> q;
    for (int i : flares_in[calls.size() % 2]) {
      in.push_back(&flares[i]);
      for (int k = 0; k < 2; k++) q.push_back(flares[i].query(k) = &queries[2 * i + k]);
    }
    game(0x2f2cc70, (void*)video_obj, 0.01f, 0.01f, uint8_t(1));
    for (Query* x : q) game(0x30ae3a0, x);
    List l{in.size(), in.data()}, lq{q.size(), q.data()};
    game(0x31c90f0, self, self, &l);
    game(0x30aea50, self, self, &lq);
  }
  if (o[9]) game(0x2f2cd90, (void*)video_obj, 0.01f, 0.01f, uint8_t(2));
  for (size_t at : {0x68, 0x88, 0x98, 0xa8, 0x78}) shapes(at)++;
  shape_frees++, c.shapes = shapes();
  c.videos = videos - c.videos;
  c.stores = stores - c.stores, c.paints = paints - c.paints;
  if (at<uint8_t>(0x611975e)) at<uint8_t>(0x611975e) = 0, at<uint8_t>(0x611975d) = 1;
  c.constants = at<void*>(0x6172618) == constants_obj;
  c.scene_reset = std::exchange(at<uint8_t>(0x611975b), 0);
  c.history_reset = at<uint8_t>(0x611975d);
  const uint32_t odd = at<uint32_t>(0x5ed7400) & 1;
  for (int off : {0x148, 0x158}) {
    auto* t = reinterpret_cast<size_t*>(ssao_obj + off);
    c.ssao = t[!odd];
    t[odd] = calls.size() + 1, t[!odd] = 0;
  }
  // Volumetric lighting: this frame's result is the next one's history. TAA: three frames by number.
  c.volume_valid = std::exchange(volume_obj[0x81], 1);
  c.volume = std::exchange(*reinterpret_cast<size_t*>(volume_obj), calls.size() + 1);
  c.light = std::exchange(*reinterpret_cast<size_t*>(light_obj + 0x10), calls.size() + 1);
  const uint32_t n = at<uint32_t>(0x5ed7400);
  c.taa = *reinterpret_cast<size_t*>(taa_obj + 0x2e8 + 0x2d8 * ((n + 2) % 3));
  *reinterpret_cast<size_t*>(taa_obj + 0x2e8 + 0x2d8 * (n % 3)) = calls.size() + 1;
  for (uint32_t i = 0; i < fx_count(0x28); i++) c.steps.push_back(int(static_cast<Command*>(command_lists[0][i]) - commands));
  c.effects = std::exchange(fx_count(0x28), 0), c.passes = std::exchange(fx_count(0x38), 0);
  c.particles = std::exchange(fx_count(0x48), 0);
  if (c.particles) c.particle_draws = commands[2].particles() += 5;
  if (hall_on) hall_render(o);
  if (cull_on) cull_render(o);
  calls.push_back(c);
  static char lists[0x10000];
  at<Kept>(0x6119610) = {lists + renders, 1, 1};
  if (depth_on) depth_render();
  float j = float(renders);
  memcpy(me + 0x498, &j, 4);
  if (slow_ms && calls.size() % 2 == 0) Sleep(slow_ms);
  reinterpret_cast<void (*)(void*)>(base + 0x3012070)(self);
  at<void*>(0x6172618) = nullptr, at<uint8_t>(0x611975d) = 0;
  memcpy(view_obj + 0x3b0, &x, 8);
  if (between && calls.size() % 2) std::exchange(between, nullptr)();
}
static void fake_end(void*) {
  game(0x2fce650, (void*)shape_obj);
  ends++;
  count_fg();
  auto& queued = at<Kept>(0x5ed7390);
  for (uint32_t i = 0; i < queued.count; i++) freed_early += fences[i].frame == at<uint32_t>(0x5ed7400);
  queued = {fences, 1, 64};
  fences[0].frame = at<uint32_t>(0x5ed7400);
  at<uint8_t>(0x6172561) = 0;
  static const float black[4] = {};
  game(0x1d714a0, (void*)ctx, (void*)src_obj, black, true);
  game(0x1d70540, (void*)ctx, (void*)src_obj, (void*)nullptr);
  game(0x1d70ce0, (void*)ctx, 0, 0, W, H, 0.f, 1.f);
  if (nothing_to_draw) return;
  if (draw_path == 0) game(0x3085b20, (void*)src_obj, (void*)src_obj, 1, 2.2f, char(0));
  else if (draw_path == 1) game(0x31e1180, (void*)src_obj, (void*)src_obj);
  else game(0x3085040);
  auto* without_hud = at<void*>(0x5cd4a40);  // drawn the same way, but for the HUD
  if (!at<uint32_t>(0x5cd4a24) || !without_hud) return;
  game(0x1d70540, (void*)ctx, without_hud, (void*)nullptr);
  if (draw_path == 2) game(0x3085040);
  else game(0x3085b20, (void*)src_obj, without_hud, 1, 2.2f, char(0));
}
static void fake_present(void*) {
  presents++;
  count_fg();
  if (swapchain_kind == 1) game(0x1d9d5f0);
  sl_present();
  if (depth_on) depth_present();
}

// "Apply settings" as far as it matters here: the block becomes the renderer's own, and one that doesn't fit is corrected.
static int applied;
static void t_apply(uint8_t* self, const uint8_t* block, int force) {
  applied += force ? 100 : 1;
  memcpy(self + 0x5b0, block, 0xdc);
  memcpy(&at<uint32_t>(0x6172540), self + 0x654, 8), memcpy(&at<uint32_t>(0x6172548), self + 0x664, 8);
  if (!self[0x634] && *reinterpret_cast<uint32_t*>(self + 0x5fc) > 2) *reinterpret_cast<uint32_t*>(self + 0x5fc) = 2;
  at<uint32_t>(0x611a228) = fg_dlss, at<uint8_t>(0x611975a) = fg_dlss == 6;
}
static bool ui_wanted;
static void* t_name_id(uint32_t* out, const void* name);
static void* t_pool_desc(uint32_t* out, const void* e);
static void build_code() {
  uint8_t* scratch = base + 0x2000000;
  uint8_t* ret = scratch;
  *ret = 0xc3;
  uint8_t* t_render = thunk(scratch + 0x20, (void*)fake_render);
  uint8_t* t_end = thunk(scratch + 0x40, (void*)fake_end);
  uint8_t* t_present = thunk(scratch + 0x60, (void*)fake_present);

  auto put = [](uint8_t*& p, const char* h) {
    auto v = hex(h);
    memcpy(p, v.data(), v.size());
    p += v.size();
  };
  uint8_t* p = base + 0x3012a20;
  put(p, "4c 89 4c 24 20 4c 89 44 24 18 48 89 54 24 10 48 89 4c 24 08 53 56 57 41 54 41 55 41 56 41 57 b8 d0 15 00 00 e8");
  rel32(p, ret);  // the stack probe
  p += 4;
  put(p, "48 2b e0 c5 f8 29 b4 24 c0 15 00 00");
  put(p, "48 8b 8c 24 10 16 00 00");  // mov rcx, [rsp+0x15d0+0x38+8]
  put(p, "48 8b 94 24 18 16 00 00");  // mov rdx, [.. +0x10]
  put(p, "e8");
  rel32(p, t_render);
  p += 4;
  put(p, "48 81 c4 d0 15 00 00 41 5f 41 5e 41 5d 41 5c 5f 5e 5b c3");

  p = base + 0x3012070;
  put(p,
      "48 8b c4 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 18 ff ff ff 48 81 ec a8 01 00 00 c5 f8 29 70 a8 "
      "c5 f8 29 78 98 48 8b f1 48 8b 49 58 48 85 c9 74 05 e8");
  rel32(p, ret);
  p += 4;
  put(p, "48 8b ce e8");
  rel32(p, t_end);
  p += 4;
  put(p, "48 81 c4 a8 01 00 00 41 5f 41 5e 41 5d 41 5c 5f 5e 5b 5d c3");

  // The functions the pair hooks or calls: the game's first bytes, then our own body and the matching end.
  int n = 4;
  auto fn = [&](uintptr_t rva, const char* head, void* body, const char* tail) {
    uint8_t* q = base + rva;
    put(q, head);
    put(q, "e8");
    rel32(q, thunk(scratch + 0x20 * n++, body));
    q += 4;
    put(q, tail);
  };
  fn(0x2ff9600, "48 85 c9 0f 84 7f 00 00 00 48 89 5c 24 10 48 89 6c 24 18 48 89 74 24 20 57 41 56 41 57 48 83 ec 20 48 8b f1 4c 8b 3d 85 e0 11 03", (void*)t_give_back,
     "48 8b 5c 24 48 48 8b 6c 24 50 48 8b 74 24 58 48 83 c4 20 41 5f 41 5e 5f c3");
  fn(0x3040040, "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 48 89 7c 24 20 41 56 48 83 ec 20 48 8b f1 48 8b 99 00 03 00 00", (void*)t_ray_begin,
     "48 8b 5c 24 30 48 8b 6c 24 38 48 8b 74 24 40 48 8b 7c 24 48 48 83 c4 20 41 5e c3");
  fn(0x30411a0, "48 8b c4 53 56 57 41 54 41 55 41 56 41 57 48 81 ec 00 01 00 00 c5 f8 29 70 b8 c5 f8 29 78 a8 4c 8b f1", (void*)t_ray_update,
     "48 81 c4 00 01 00 00 41 5f 41 5e 41 5d 41 5c 5f 5e 5b c3");
  fn(0x3042820, "48 89 5c 24 20 4c 89 44 24 18 48 89 54 24 10 55 56 57 41 54 41 55 41 56 41 57 48 81 ec 80 00 00 00 48 8b e9 48 8b 81 50 05 00 00", (void*)t_ray_build,
     "48 81 c4 80 00 00 00 41 5f 41 5e 41 5d 41 5c 5f 5e 5d 48 8b 5c 24 20 c3");
  fn(0x353e3c0, "48 8b c4 48 89 58 08 4c 89 48 20 48 89 50 10 55 56 57 41 54 41 55 41 56 41 57 48 8d 6c 24 90 48 81 ec 70 01 00 00 "
     "c5 f8 29 70 b8 4c 8b ea", (void*)t_composite, "48 81 c4 70 01 00 00 41 5f 41 5e 41 5d 41 5c 5f 5e 5d 48 8b 5c 24 08 c3");
  fn(0x353dee0, "48 85 d2 0f 84 16 01 00 00 57 48 83 ec 20 48 8b f9 48 89 5c 24 30 48 8b 49 50", (void*)t_backdrop,
     "48 8b 5c 24 30 48 83 c4 20 5f c3");
  fn(0x2ff9af0, "48 89 5c 24 20 4c 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8d 6c 24 d9 48 81 ec d0 00 00 00 4d 8b e9 49 8b f0",
     (void*)t_take, "48 81 c4 d0 00 00 00 41 5f 41 5e 41 5d 41 5c 5f 5e 5d 48 8b 5c 24 20 c3");
  fn(0x1d6d830, "48 89 5c 24 08 57 48 83 ec 40 65 48 8b 04 25 58 00 00 00 48 8b f9 8b 15 00 00 00 00 48 8b 1c d0", (void*)t_barrier_target,
     "48 83 c4 40 5f 48 8b 5c 24 08 c3");
  fn(0x1d6d580, "48 89 5c 24 08 57 48 83 ec 40 65 48 8b 04 25 58 00 00 00 48 8b d9 8b 15 00 00 00 00 48 8b 3c d0", (void*)t_barrier_shader,
     "48 83 c4 40 5f 48 8b 5c 24 08 c3");
  for (uintptr_t r : {0x1d6d830, 0x1d6d580}) rel32(base + r + 24, scratch + 0x900);
  fn(0x1b252a0, "48 89 5c 24 08 48 89 74 24 18 57 41 54 41 55 41 56 41 57 48 81 ec b0 02 00 00 c5 f8 29 b4 24 a0 02 00 00 4d 8b f8 4c 8b e9 "
     "80 3a 00 0f 84 00 00 00 00", (void*)t_graph_sizes,
     "c5 f8 28 b4 24 a0 02 00 00 48 81 c4 b0 02 00 00 41 5f 41 5e 41 5d 41 5c 5f 48 8b 5c 24 08 48 8b 74 24 18 c3");
  fn(0x2f98a20, "48 89 5c 24 18 48 89 6c 24 20 57 48 83 ec 40 48 8b da 48 8b f9 c7 01 00 00 00 00 48 83 7a 08 00", (void*)t_name_id,
     "48 83 c4 40 5f 48 8b 5c 24 18 48 8b 6c 24 20 c3");
  fn(0x31b57a0, "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 48 89 7c 24 20 41 56 48 83 ec 20 48 63 42 1c 48 8b f2 48 8b f9 83 f8 3f",
     (void*)t_pool_desc, "48 83 c4 20 41 5e 48 8b 5c 24 08 48 8b 6c 24 10 48 8b 74 24 18 48 8b 7c 24 20 c3");
  if (ui_wanted) ui_code(put, ret, scratch + 0x4000);
  cull_code(scratch + 0x5000, ret);
  p = base + 0x353e010;
  put(p, "4c 8b 41 50 48 8b 02 49 89 80 48 08 00 00 c3");
  for (auto [r, bytes] : {std::pair{0x2ff6abd, "c5 f2 2a 0d 7b ba 17 03"}, {0x2ff6ce9, "c5 3a 2a 05 4f b8 17 03"}, {0x2ff3301, "c5 ca 2a 35 37 f2 17 03"}})
    p = base + r, put(p, bytes);
  at<void*>(0x61176b0) = ui_inner;  // the pool: only passed on
  ui_make();
  uint8_t* t_colour = thunk(scratch + 0x800, (void*)t_draw);
  fn(0x1d714a0, "48 89 5c 24 08 48 89 74 24 10 57 48 83 ec 30 48 83 7a 68 00 49 8b f0 48 8b da 48 8b f9 74 32", (void*)t_clear,
     "48 8b 5c 24 40 48 8b 74 24 48 48 83 c4 30 5f c3");
  fn(0x1d70540, "48 8b c4 48 89 58 08 48 89 68 10 48 89 70 18 57 41 54 41 55 41 56 41 57 48 81 ec 90 01 00 00 48 8b 32",
     (void*)t_bind, "4c 8d 9c 24 90 01 00 00 49 8b 5b 30 49 8b 6b 38 49 8b 73 40 49 8b e3 41 5f 41 5e 41 5d 41 5c 5f c3");
  fn(0x3085b20, "48 89 5c 24 08 48 89 74 24 10 c5 fa 11 5c 24 20 57 41 56 41 57 48 81 ec 70 01 00 00 41 8b f0 4c 8b f1",
     (void*)t_draw_gamma, "48 81 c4 70 01 00 00 41 5f 41 5e 5f 48 8b 5c 24 08 48 8b 74 24 10 c3");
  p = base + 0x31e1180;
  put(p, "48 83 ec 38 8b 42 04 45 33 c9 89 44 24 28 45 33 c0 8b 02 89 44 24 20 e8");
  rel32(p, t_colour);
  p += 4;
  put(p, "48 83 c4 38 c3");
  p = base + 0x3085040;
  put(p, "40 53 48 83 ec 30 e8");
  rel32(p, base + 0x1d9f9c0);
  p += 4;
  put(p, "48 8b 15 00 00 00 00 48 8b d8 48 8b 08 e8");
  rel32(p, t_colour);
  p += 4;
  put(p, "48 83 c4 30 5b c3");
  uint8_t* zero = scratch + 0x900;  // a zero for the relative loads
  fn(0x1d9f9c0, "40 53 48 83 ec 20 65 48 8b 04 25 58 00 00 00 8b 0d 00 00 00 00 48 8b 1c c8 b8 e0 e3 03 00", (void*)t_context,
     "48 83 c4 20 5b c3");
  rel32(base + 0x1d9f9c0 + 17, zero);
  fn(0x1d70ce0, "48 81 ec e8 00 00 00 c5 f8 57 c0 c5 f0 57 c9 c5 fa 2a c2 c4 c1 72 2a c8 c5 fa 11 81 28 09 00 00 "
     "8b 84 24 10 01 00 00 89 44 24 20", (void*)t_viewport, "48 81 c4 e8 00 00 00 c3");
  fn(0x1d70c40, "48 89 5c 24 08 48 89 74 24 10 57 48 81 ec b0 00 00 00 8b 84 24 e0 00 00 00 48 8d 7c 24 40 89 44 24 20",
     (void*)t_scissor, "48 8b 9c 24 c0 00 00 00 48 8b b4 24 c8 00 00 00 48 81 c4 b0 00 00 00 5f c3");
  p = base + 0x309e7d0;
  put(p, "45 33 d2 4c 8b c9 41 8b c2 39 41 20 76 2c 66 90 49 8b 49 18 8b d0 ff c0 4c 69 c2 a0 05 00 00");
  thunk(base + 0x309e7d0 + 0x3a, (void*)t_cull);
  fn(0x3000100, "40 53 55 56 57 41 54 41 55 41 56 41 57 48 83 ec 68 48 8b f1 c6 84 24 b0 00 00 00 00", (void*)t_store,
     "48 83 c4 68 41 5f 41 5e 41 5d 41 5c 5f 5e 5d 5b c3");
  p = base + 0x321f900;
  put(p, "48 89 5c 24 08 44 8b 1d 00 00 00 00 33 db 44 8b d3 4d 85 db 74 4f");
  rel32(base + 0x321f900 + 8, zero);
  p += 0x4f;
  put(p, "48 83 ec 28 e8");
  rel32(p, thunk(scratch + 0x20 * n++, (void*)t_store));
  p += 4;
  put(p, "48 83 c4 28 48 8b 5c 24 08 c3");
  fn(0x353e040, "48 89 5c 24 20 44 89 44 24 18 89 54 24 10 55 56 57 41 54 41 55 41 56 41 57 48 83 ec 60", (void*)t_paint,
     "48 83 c4 60 41 5f 41 5e 41 5d 41 5c 5f 5e 5d 48 8b 5c 24 20 c3");
  fn(0x30ae3a0, "40 53 48 83 ec 20 48 8b 05 e3 41 0c 03 48 8b d9 48 89 81 88 00 00 00 48 8b 49 08 48 39 0b 48 8b cb", (void*)t_poll,
     "48 83 c4 20 5b c3");
  fn(0x31c90f0, "48 89 54 24 10 48 89 4c 24 08 53 56 57 41 56 41 57 48 81 ec 90 02 00 00 49 8b 70 08 33 ff 4d 8b 00 4c 8b ce",
     (void*)t_flares, "48 81 c4 90 02 00 00 41 5f 41 5e 5f 5e 5b c3");
  fn(0x30aea50, "48 8b c4 48 89 50 10 48 89 48 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 e8 f8 ff ff 48 81 ec d8 07 00 00",
     (void*)t_draw_queries, "48 81 c4 d8 07 00 00 41 5f 41 5e 41 5d 41 5c 5f 5e 5b 5d c3");
  fn(0x18c5f20, "4c 8b dc 55 56 57 41 54 41 56 41 57 48 81 ec 88 00 00 00 0f b6 69 03 4c 8b f1 c6 41 03 00 4c 8b e2 66 c7 41 01 "
     "00 00 41 8b 80 38 03 00 00", (void*)t_cinematics, "48 81 c4 88 00 00 00 41 5f 41 5e 41 5c 5f 5e 5d c3");
  fn(0x2f2cc70, "40 53 48 81 ec 80 00 00 00 80 3d 00 00 00 00 00 48 8b d9 c5 f8 29 74 24 70 c5 f8 29 7c 24 60", (void*)t_videos,
     "48 81 c4 80 00 00 00 5b c3");
  p = base + 0x2f2cd90;
  put(p, "80 3d 00 00 00 00 00 74 21 4c 8b 41 10 8b 41 18 49 8d 14 c0 4c 3b c2 74 11");
  thunk(p, (void*)t_videos);
  base[0x2f2cd90 + 0x2a] = 0xc3;
  video_obj[0x18] = 1;  // there is a video
  fn(0x2fce650, "48 89 5c 24 08 48 89 6c 24 18 48 89 74 24 20 57 41 56 41 57 48 83 ec 20 48 8d 71 78 bd 0e 00 00 00", (void*)t_shapes_clear,
     "48 83 c4 20 41 5f 41 5e 5f 48 8b 6c 24 18 48 8b 74 24 20 c3");
  shape_obj[3 * 0xe8] = 1;
  void* shape_engine = shape_obj;
  memcpy(self_obj + 0xa8, &shape_engine, 8);
  fn(0x1da3c10, "48 89 6c 24 10 48 89 74 24 18 57 48 83 ec 20 48 63 c1 48 8b f2 48 03 c0 48 8d 0d 00 00 00 00", (void*)t_constant,
     "48 83 c4 20 5f 48 8b 6c 24 10 48 8b 74 24 18 c3");
  fn(0x31dfed0, "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 57 48 83 ec 10 48 8b 41 50 8b 49 58", (void*)t_shader, "48 83 c4 10 5f c3");
  fn(0x1d9d240, "48 89 5c 24 08 57 48 81 ec 50 02 00 00 83 3d d0 77 f3 03 00 0f b6 fa 48 8b d9 0f 86 00 00 00 00", (void*)t_tag_pictures,
     "48 81 c4 50 02 00 00 5f 48 8b 5c 24 08 c3");
  fn(0x1d9e580, "48 89 5c 24 18 48 89 54 24 10 55 56 57 41 56 41 57 48 83 ec 50 41 8b f1 45 8b f0 4c 8b fa 48 8b d9 48 8b 09 0f b6 ac 24 a0 00 00 00 "
     "8a 84 24 a0 00 00 00 88 44 24 20 48 8b cb 49 8b d7 45 8b c6 44 8b ce",  // our own: the arguments again, for the body
     (void*)t_make_picture, "48 8b 9c 24 90 00 00 00 48 83 c4 50 41 5f 41 5e 5f 5e 5d c3");
  fn(0x1d9d5f0, "48 89 5c 24 08 55 48 8d 6c 24 a9 48 81 ec 00 01 00 00 33 db 38 1d e9 73 f3 03 0f 84 00 00 00 00", (void*)t_fg_options,
     "48 81 c4 00 01 00 00 5d 48 8b 5c 24 08 c3");
  fn(0x1d4d3b0, "40 53 48 83 ec 20 48 8b d9 80 79 1c 00 74 07 48 c7 01 00 00 00 00 48 83 c1 30", (void*)t_end_texture, "48 83 c4 20 5b c3");
  fn(0x3304140, "48 85 c9 74 1d 53 48 83 ec 20 48 8b d9", (void*)t_free_texture, "48 83 c4 20 5b c3");
  p = base + 0x3a35ca2;
  put(p, "ff 25 90 65 15 00");
  at<void*>(0x3a35ca8 + 0x156590) = (void*)t_set_tag;
  at<uint32_t>(0x5cd49d0) = 1, at<uint8_t>(0x5cd49f3) = 1;
  // Its 7th and 8th arguments become the body's 2nd and 3rd.
  p = base + 0x3018de0;
  put(p, "48 89 5c 24 10 48 89 6c 24 18 48 89 74 24 20 57 41 54 41 55 41 56 41 57 48 83 ec 60 41 8b f1 45 8b e0 44 8b ea "
         "48 8b d9 8b 94 24 c0 00 00 00 44 8b 84 24 c8 00 00 00 e8");
  rel32(p, thunk(scratch + 0x20 * n++, (void*)t_mode));
  p += 4;
  put(p, "4c 8d 5c 24 60 49 8b 5b 38 49 8b 6b 40 49 8b 73 48 49 8b e3 41 5f 41 5e 41 5d 41 5c 5f c3");
  src_obj[0x68] = 1;  // a target with a view: clear takes the path that isn't a jump
  void* v = view_obj;
  memcpy(self_obj + 0x580, &v, 8);
  v = cull_obj;
  memcpy(self_obj + 0xc8, &v, 8);
  v = fx_obj;
  memcpy(self_obj + 0xe8, &v, 8);
  v = ssao_obj;
  memcpy(self_obj + 0x108, &v, 8);
  v = volume_obj;
  memcpy(self_obj + 0x1b0, &v, 8);
  v = light_obj;
  memcpy(self_obj + 0x110, &v, 8);
  v = taa_obj;
  memcpy(self_obj + 0x168, &v, 8);
  for (int i = 0; i < 3; i++) *reinterpret_cast<uint64_t*>(taa_obj + 0x18 + 0x2d8 * i) = 0x77;  // the views' vtables
  for (int i = 0; i < 3; i++) {
    for (int k = 0; k < 16; k++) command_lists[i][k] = &commands[i == 0 ? k % 3 : i];
    *reinterpret_cast<Kept*>(fx_obj + 0x28 + 0x10 * i) = {command_lists[i], 0, 16};
  }
  // Checked, never called: the code that owns the once-per-update data.
  for (auto [rva, head] : std::initializer_list<std::pair<uintptr_t, const char*>>{
           {0x300f020, "49 8b 85 90 04 00 00 c5 f8 11 00 49 8b 85 90 04 00 00 48 89 05 df 35 16 03"},
           {0x1d575b0, "48 89 5c 24 08 48 89 74 24 10 57 48 83 ec 50 e8 4c 06 00 00 48 89 44 24 30 33 d2 48 8d 4c 24 20 e8"},
           {0x1d57700, "48 89 5c 24 10 48 89 6c 24 18 48 89 74 24 20 57 41 56 41 57 48 83 ec 20 33 f6 39 35 78 fc 17 04"},
           {0x2fa9b70, "48 8b c4 4c 89 40 18 48 89 50 10 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 98 fd ff ff"},
           {0x2f20e00, "48 8b c4 48 89 50 10 48 89 48 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8d a8 98 fd ff ff"},
           {0x2f232d0, "48 8b c4 48 89 50 10 53 56 57 41 54 41 55 41 56 41 57 48 81 ec d0 0e 00 00"},
           {0x2f20350, "48 8b c4 53 56 57 41 54 41 55 41 56 41 57 48 81 ec 10 02 00 00 c5 f8 29 70 b8"},
           {0x31b0eb0, "48 89 54 24 10 48 89 4c 24 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8d 6c 24 e1 48 81 ec c8 00 "
                       "00 00 4c 8b fa 4c 8b d1"},
           {0x31b1380, "48 8b c4 48 89 58 10 48 89 68 18 48 89 70 20 57 41 54 41 55 41 56 41 57 48 81 ec 50 01 00 00 4c "
                       "8b fa 4c 8b e9"}}) {
    p = base + rva;
    put(p, head);
  }
  at<uint32_t>(0x6172538) = W, at<uint32_t>(0x617253c) = H;
  at<uint32_t>(0x6172540) = W, at<uint32_t>(0x6172544) = H;
  at<uint32_t>(0x6117cd4) = 2, at<uint32_t>(0x5cd49d0) = 1;

  p = base + 0x30174f0;
  put(p, "48 8b c4 55 41 56 48 8d a8 98 fe ff ff 48 81 ec 58 02 00 00 e8");
  rel32(p, thunk(scratch + 0x20 * n++, (void*)t_apply));
  p += 4;
  put(p, "48 81 c4 58 02 00 00 41 5e 5d c3");

  p = base + 0x30173e0;
  put(p, "40 53 48 83 ec 20 48 8b d9 48 8b 49 48 e8");
  rel32(p, t_present);
  p += 4;
  put(p, "e8");
  rel32(p, ret);
  p += 4;
  put(p, "48 8b 4b 48 48 83 c4 20 5b e9");
  rel32(p, ret);
}

static void write_ini(const char* text) {
  wchar_t w[MAX_PATH];
  GetModuleFileNameW(nullptr, w, MAX_PATH);
  std::wstring s(w);
  FILE* f = _wfopen((s.substr(0, s.find_last_of(L'\\')) + L"\\aberrant.ini").c_str(), L"wb");
  fputs(text, f);
  fclose(f);
}

static std::string read_log() {
  std::string s;
  if (FILE* f = fopen("aberrant.log", "rb")) {
    char b[4096];
    for (size_t n; (n = fread(b, 1, sizeof b, f)) > 0;) s.append(b, n);
    fclose(f);
  }
  return s;
}
static int count_of(const std::string& s, const char* what) {
  int n = 0;
  for (size_t p = 0; (p = s.find(what, p)) != std::string::npos; p++) n++;
  return n;
}
// The tag the mod wants on the window, "" for none, "never" if it never asked (the log says so).
static std::string last_tag() {
  std::string s = read_log();
  size_t a = s.rfind("hyprland: keeping window tag "), b = s.rfind("the window's 3D tag is taken off");
  if (a == std::string::npos) return "never";
  if (b != std::string::npos && b > a) return "";
  a += 29;
  return s.substr(a, s.find(' ', a) - a);
}

// What the mod last told Quiver about the picture, and how often it said anything.
static std::string last_layout(int* times = nullptr) {
  static const char say[] = "quiver SDK: stereo layout ";
  std::string s = read_log();
  if (times) *times = count_of(s, say);
  size_t a = s.rfind(say);
  if (a == std::string::npos) return "never";
  a += sizeof say - 1;
  return s.substr(a, s.find_first_of("\r\n", a) - a);
}

// An unrotated camera at (100, 2, -300) with an infinite reversed-Z projection.
static Opt make_options(bool world, bool hud, double x = 100) {
  Opt o{};
  o.b[8] = world, o.b[9] = hud;
  uint8_t* v = o.b + 0x10;
  void* vt = base + 0x49d6460;
  memcpy(v, &vt, 8);
  double w2v[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, -x, -2, 300}, v2w[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, x, 2, -300};
  double sx = 0.9, sy = 1.6, n = 0.05;
  double p[16] = {sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, 0, 1, 0, 0, n, 0};
  double ip[16] = {1 / sx, 0, 0, 0, 0, 1 / sy, 0, 0, 0, 0, 0, 1 / n, 0, 0, 1, 0};
  double w2c[16] = {sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, 0, 1, -x * sx, -2 * sy, n, 300};
  double c2w[16] = {1 / sx, 0, 0, 0, 0, 1 / sy, 0, 0, x / n, 2 / n, -300 / n, 1 / n, 0, 0, 1, 0};
  memcpy(v + 0x08, w2v, sizeof w2v), memcpy(v + 0x68, v2w, sizeof v2w), memcpy(v + 0xc8, p, sizeof p);
  memcpy(v + 0x148, ip, sizeof ip), memcpy(v + 0x1c8, w2c, sizeof w2c), memcpy(v + 0x248, c2w, sizeof c2w);
  return o;
}
static double field(const Opt& o, int off) {
  double d;
  memcpy(&d, o.b + 0x10 + off, 8);
  return d;
}

static void frame(const Opt& o) {
  fake_begin();
  ray_ready = false;
  reinterpret_cast<void (*)(void*, const void*, void*, void*)>(base + 0x3012a20)(self_obj, &o, nullptr, nullptr);
  reinterpret_cast<void (*)(void*)>(base + 0x30173e0)(self_obj);
}
static void frames(const Opt& o, int ms) {
  for (DWORD t = GetTickCount(); GetTickCount() - t < DWORD(ms); Sleep(5)) frame(o);
}

static const Box kFull{0, 0, W, H}, kLeft{0, 0, W / 2, H}, kRight{W / 2, 0, W / 2, H};
// Two pictures, the first call's in the left half, the second's in the right one.
static bool halves(size_t first, size_t second) {
  return screen.size() == 2 && screen[0].at == kLeft && screen[0].clip == kLeft && screen[0].call == first &&
         screen[1].at == kRight && screen[1].clip == kRight && screen[1].call == second;
}
static void sbs(char stage, const char* more = "") {
  write_ini((std::string("[stereo]\nmode = sbs\nseparation = 50\nconvergence = 4\nstage = ") + stage + "\n" + more +
             "[trace]\nenabled = 1\ninterval_ms = 1000\n").c_str());
  Sleep(600);
}

// The effect commands of the second eye: no pure step of a simulation, everything else. The stand-in runs them on
// numbers, one per resource, so that a picture that passes through a step shows: the second eye's must be its own.
struct FakeStep {
  std::vector<int> in, out;
  bool swap = false;
};
static std::map<int, FakeStep> fake_steps;
static double fake_value[16];
enum { kScene = 15 };  // the picture of the eye that renders, as an external texture
static double run_steps(const std::vector<int>& ran, double eye, int shown) {
  fake_value[kScene] = eye;
  for (int c : ran) {
    const auto it = fake_steps.find(c);
    if (it == fake_steps.end()) continue;
    if (it->second.swap) {
      std::swap(fake_value[it->second.in[0]], fake_value[it->second.in[1]]);
      continue;
    }
    double sum = 0;
    for (int r : it->second.in) sum += fake_value[r];
    for (int r : it->second.out) fake_value[r] = sum;
  }
  return fake_value[shown];
}

static void test_steps(const Opt& world) {
  enum { kA = 1, kB, kPassing, kPoints, kMask, kTrail, kShared, kStale, kHistory, kCopy, kGlow, kOwn, kNoise, kCount = 16 };
  static uint8_t table[0x100], entries[kCount][0x1c0];
  struct Param {
    uint32_t name;
    uint8_t type;
    const void* value;
  };
  static uint32_t handles[kCount];
  static Param params[64];
  static const float numbers[16]{};
  auto resource = [&](int i, uint8_t type, uint32_t kept) {
    memset(entries[i], 0, sizeof entries[i]);
    entries[i][0x1a0] = type;
    memcpy(entries[i] + (type == 4 ? 0x08 : 0x18), &kept, 4);
    const uint16_t generation = uint16_t(40 + i);
    memcpy(entries[i] + 0x1b0, &generation, 2);
    handles[i] = uint32_t(generation) << 16 | uint32_t(i);
  };
  for (int i : {kA, kB, kMask, kTrail, kStale, kHistory, kCopy, kGlow, kNoise}) resource(i, 3, 1);
  resource(kPassing, 3, 0), resource(kPoints, 2, 0), resource(kShared, 2, 0), resource(kOwn, 5, 0), resource(kScene, 1, 0);
  handles[kStale] += 0x10000;  // freed since
  void* p = entries;
  memcpy(table + 0x88, &p, 8), table[0x90] = kCount;
  at<void*>(0x61727f8) = table;
  int used = 0;
  auto declare = [&](uint8_t* b, int r) {  // as the engine's constructors do: inputs and outputs, each once
    uint32_t n;
    memcpy(&n, b + 0x88, 4);
    for (uint32_t i = 0; i < n; i++)
      if (!memcmp(b + 8 + 4 * i, &handles[r], 4)) return;
    memcpy(b + 8 + 4 * n, &handles[r], 4), n++;
    memcpy(b + 0x88, &n, 4);
  };
  auto command = [&](int i, uintptr_t vtable) {
    memset(&commands[i], 0, sizeof commands[i]);
    void* v = base + vtable;
    memcpy(commands[i].b, &v, 8);
    return commands[i].b;
  };
  // Parameters: a resource, or a type of parameter as a negative number; the outputs last.
  enum { kReads = 10, kWrites };  // shader names
  at<uint32_t>(0x5cd4ab0 + 4 * kReads) = 2, at<uint32_t>(0x5cd4ab0 + 4 * kWrites) = 5;
  auto parameters = [&](uint8_t* where, std::vector<int> of, size_t outputs) {
    const void* a = &params[used];
    const uint64_t n = of.size();
    for (size_t k = 0; k < n; k++) {
      const int r = of[k];
      const uint32_t name = k + outputs < n ? kReads : kWrites;
      Param& q = params[used++];
      if (r < 0) q = {name, uint8_t(-r), numbers};
      else if (r == kNoise) q = {name, 0x12, &handles[r]};
      else q = {name, uint8_t(r == kPoints || r == kShared ? 0x0d : r == kOwn ? 0x0f : 0x0e), &handles[r]};
    }
    memcpy(where, &a, 8), memcpy(where + 8, &n, 8);
  };
  fake_steps.clear();
  auto dispatch = [&](int i, std::vector<int> in, std::vector<int> out, uintptr_t vtable = 0x52065a8) {
    uint8_t* b = command(i, vtable);
    std::vector<int> all = in;
    all.insert(all.end(), out.begin(), out.end());
    parameters(b + 0x98, all, out.size());
    std::erase_if(in, [](int r) { return r < 0; });
    for (int r : in) declare(b, r);
    for (int r : out) declare(b, r);
    fake_steps[i] = {in, out};
  };
  auto swap = [&](int i, int r, int q) {
    uint8_t* b = command(i, 0x5206498);
    memcpy(b + 0x90, &handles[r], 4), memcpy(b + 0x94, &handles[q], 4), declare(b, r), declare(b, q);
    fake_steps[i] = {{r, q}, {}, true};
  };
  auto target = [&](int i, uintptr_t vtable, size_t where, int r) {
    uint8_t* b = command(i, vtable);
    memcpy(b + where, &handles[r], 4), declare(b, r);
  };
  // Runs one update with these commands; what the second eye ran.
  auto second = [&](std::vector<int> all, const char* once) {
    queued_commands = all;
    sbs('e', once);
    calls.clear();
    frame(world);
    CHECK(calls.size() == 2 && calls[0].steps == all && calls[1].particles == 1 && calls[1].passes == 1);
    return calls[1].steps;
  };
  using V = std::vector<int>;
  const char *on = "effects_once = 1\n", *off = "effects_once = 0\n";

  // What each kind of command is, by itself.
  command(2, 0);  // the particle command, in the other list
  dispatch(3, {kA, kNoise, -0x05, -0x0a}, {kB}), swap(4, kA, kB);  // a simulation: B from A, and exchange them
  static uint8_t sub[0x40];
  uint8_t* b = command(5, 0x52065d0);  // points that move
  parameters(sub + 8, {-0x02, kPoints}, 1);
  p = sub, memcpy(b + 0x90, &p, 8), b[0x290] = 1, declare(b, kPoints);
  CHECK((second({3, 4, 5}, off) == V{3, 4, 5}));  // the default
  CHECK(second({3, 4, 5}, on).empty());
  dispatch(6, {kB}, {kPassing});                                     // something for this render, from the simulation:
  CHECK((second({3, 4, 5, 6}, on) == V{3, 4, 6}));                    // all of that one stays, the points don't
  target(7, 0x5206458, 0x90, kMask), target(8, 0x5206438, 0x290, kMask);  // a mask, drawn anew
  target(9, 0x5206438, 0x290, kTrail);                               // drawn on top of what was there: from what, isn't told
  command(10, 0x52063f0);                                            // in a pass of the picture
  CHECK((second({5, 7, 8, 9, 10}, on) == V{7, 8, 9, 10}));
  dispatch(11, {}, {kShared}, 0x52065f0), dispatch(12, {}, {kShared, kPassing});  // shares its output with the next
  dispatch(13, {}, {kStale});                                        // not in the table any more
  dispatch(6, {kOwn}, {kGlow}), dispatch(8, {-0x0b}, {kTrail}), dispatch(9, {-0x0c}, {kCopy});  // engine's, matrix, pointer
  CHECK((second({5, 6, 8, 9, 11, 12, 13}, on) == V{6, 8, 9, 11, 12, 13}));
  b = command(6, 0x52065a8);  // declared, but in no parameter; and a full list, which may lack some
  declare(b, kA), declare(b, kScene);
  b = command(8, 0x52065a8), declare(b, kB);
  for (uint32_t i = 0; i < 32; i++) memcpy(b + 8 + 4 * i, &handles[kB], 4);
  b[0x88] = 32;
  CHECK((second({5, 6, 8}, on) == V{6, 8}));

  // The picture passes through steps: the scene is copied into a lasting texture, mixed with an effect that lasts, and
  // shown from there. The second eye must show its own picture, not the first's. (The rule of d76a608 held these.)
  dispatch(6, {kScene}, {kCopy});
  dispatch(7, {kCopy, kHistory}, {kGlow});
  dispatch(8, {kGlow}, {kA}), swap(9, kA, kB);
  const V picture{5, 6, 7, 8, 9};
  for (const char* once : {off, on}) {
    second(picture, once);
    std::fill(std::begin(fake_value), std::end(fake_value), 0);
    const double left = run_steps(calls[0].steps, 1, kB), right = run_steps(calls[1].steps, 2, kB);
    CHECK(left == 1 && right == 2);
    CHECK(calls[1].steps == (once == off ? picture : V{6, 7, 8, 9}));
  }
  for (int i = 0; i < 16; i++) memset(&commands[i], 0, sizeof commands[i]);
  queued_commands = {0, 1, 2};
  sbs('e', off);
}

// The close-up limit. There is no depth to read here (rows_test.cpp does that): a cutscene's cut assumes 0.8 m for a few
// frames, which at 50 mm is 4.5 % of the picture's width.
static void test_closeup() {
  const Opt world = make_options(true, true), far_away = make_options(true, true, 120);
  auto offset = [](size_t i) { return (calls[i + 1].x - calls[i].x) / 2; };
  auto shot = [&](bool cut) {
    game(0x18c5f20, (void*)cine_env, (void*)nullptr, (void*)cine_events);
    at<uint8_t>(0x6172561) = cut;
    calls.clear();
    frame(world);
    return offset(0);
  };
  sbs('e', "max_crossed = 3\n");
  frame(world);
  CHECK(fabs(shot(true) - .05) < 1e-9);  // play
  cinematic = true;
  CHECK(fabs(shot(true) - .05 * 3 / 4.5) < 1e-9 && calls[0].cut && calls[1].cut);
  CHECK(fabs(shot(false) - .05 * 3 / 4.5) < 1e-9 && !calls[0].cut && !calls[1].cut);
  for (int i = 0; i < 200; i++) shot(false), Sleep(10);  // eases back: about 1.1 s
  CHECK(fabs(shot(false) - .05) < 1e-9 && !calls[0].cut);  // no depth came: the setting again
  calls.clear();
  frame(far_away);  // a cut the engine doesn't report
  CHECK(fabs(offset(0) - .05 * 3 / 4.5) < 1e-9 && calls[0].cut && calls[1].cut);
  Sleep(700);  // the system doesn't run any more
  at<uint8_t>(0x6172561) = 1;
  calls.clear();
  frame(world);
  CHECK(fabs(offset(0) - .05) < 1e-9);
  sbs('e', "max_crossed = 0\n");
  CHECK(fabs(shot(true) - .05) < 1e-9);
  cinematic = false;
  shot(false);
}

static void test_pair(const Opt& world) {
  const Opt menu = make_options(false, true);
  const uint32_t one = 1;
  // At every stage: the second call finds what begin made, and nothing of the frame is freed under it.
  auto shared = [&] {
    calls.clear();
    freed_early = 0;
    settings_changed = scene_reset = true;
    frame(world), frame(world);
    CHECK(calls.size() == 4 && freed_early == 0);
    for (auto& c : calls) CHECK(c.constants);
    CHECK(calls[0].history_reset && calls[1].history_reset && !calls[2].history_reset && !calls[3].history_reset);
    CHECK(calls[0].scene_reset && calls[1].scene_reset && !calls[2].scene_reset && !calls[3].scene_reset);
  };
  // a: two calls with the game's camera, the last one's picture full size.
  calls.clear();
  sbs('a');
  frame(world);
  CHECK(calls.size() == 2 && calls[0].x == 100 && calls[1].x == 100 && calls[0].cut && calls[1].cut);
  CHECK(calls[0].hud && calls[1].hud && calls[1].culls > calls[0].culls);
  CHECK(calls[0].stores == 2 && calls[1].stores == 2 && calls[1].viewport == one);
  CHECK(screen.size() == 1 && screen[0].at == kFull && screen[0].call == 1);
  shared();
  // 3D off and on, and a change between the two calls: both work on what the update began with.
  ui_queue = ui_worst = 0;
  for (int i = 0; i < 5; i++) {
    write_ini("[stereo]\nmode = off\nstage = a\n[trace]\nenabled = 1\n");
    Sleep(600);
    calls.clear();
    for (int k = 0; k < 9; k++) frame(world);
    CHECK(calls.size() == 9 && calls[0].cut && !calls[1].cut);
    sbs('a');
    calls.clear();
    for (int k = 0; k < 9; k++) frame(world);
    CHECK(calls.size() == 18);
  }
  // b: each in its half, whichever way the game draws it.
  sbs('b');
  for (draw_path = 0; draw_path < 3; draw_path++) {
    calls.clear();
    frame(world);
    CHECK(calls.size() == 2 && calls[0].x == 100 && halves(0, 1));
  }
  draw_path = 0;
  calls.clear();
  between = [] {
    write_ini("[stereo]\nmode = off\n[trace]\nenabled = 1\n");
    Sleep(600);
  };
  frame(world);
  CHECK(calls.size() == 2 && halves(0, 1));
  frame(world);
  CHECK(calls.size() == 3 && calls[2].cut && screen.size() == 1 && screen[0].at == kFull);
  sbs('b');
  calls.clear();
  frame(menu);  // no world and no pair yet: the game's picture. After a pair: the one picture in both halves
  CHECK(calls.size() == 1 && !calls[0].cut && screen.size() == 1 && screen[0].at == kFull && calls[0].paints == 1);
  CHECK(last_layout() == "mono" && last_tag() == "");
  frame(world), frame(menu);
  CHECK(calls.size() == 4 && !calls[3].cut && halves(3, 3) && calls[3].paints == 1);
  CHECK(last_layout() == "hsbs" && last_tag() == "stereo-hsbs");
  // c: each eye's camera.
  sbs('c');
  calls.clear();
  frame(world);
  CHECK(calls.size() == 2 && fabs(calls[0].x - 99.95) < 1e-9 && fabs(calls[1].x - 100.05) < 1e-9 && halves(0, 1));
  CHECK(calls[0].cut && calls[1].cut && calls[0].stores == 2);
  shared();
  // d: each eye's own history.
  sbs('d');
  calls.clear();
  for (int i = 0; i < 4; i++) frame(world);
  CHECK(calls.size() == 8 && calls[0].cut && calls[1].cut);  // the first pair starts over
  for (size_t i = 2; i < 8; i++) {
    CHECK(!calls[i].cut && fabs(calls[i].previous - calls[i - 2].x) < 1e-12);
    CHECK(calls[i].jitter == calls[i - 2].jitter + 2 || i < 4);
    CHECK(calls[i].viewport == one + i % 2 && calls[i].stores == (i % 2 ? 2 : 0));
    CHECK(calls[i].ssao == i - 2 + 1);
    CHECK(i < 4 || static_cast<char*>(calls[i].kept) == static_cast<char*>(calls[i - 2].kept) + 2);
  }
  CHECK(at<uint32_t>(0x5cd49d0) == one);
  calls.clear();
  at<uint8_t>(0x6172561) = 1;  // the game's own cut reaches both eyes, once
  frame(world), frame(world);
  CHECK(calls[0].cut && calls[1].cut && !calls[2].cut && !calls[3].cut);
  calls.clear();
  at<uint32_t>(0x6172548) = 1280;  // a new render size: seen after the first eye, and never again
  frame(world), frame(world);
  CHECK(!calls[0].cut && calls[1].cut && !calls[2].cut && !calls[3].cut);
  calls.clear();
  frame(menu), frame(world);  // after a menu the pair starts over
  CHECK(calls.size() == 3 && calls[1].cut && calls[2].cut);
  // Refused settings: the game's own picture from that update on, Quiver and the display told, and a restart of the
  // histories, once.
  for (uintptr_t flag : {0x61190f3, 0x6119109, 0x5cd49f7}) {
    frame(world);
    calls.clear();
    at<uint8_t>(flag) = 1;
    frame(world), frame(world);
    CHECK(calls.size() == 2 && calls[0].x == 100 && calls[0].cut && !calls[1].cut && calls[0].hud);
    CHECK(screen.size() == 1 && screen[0].at == kFull && last_layout() == "mono" && last_tag() == "");
    calls.clear();
    frame(menu);  // still refused: a menu doesn't bring the halves back
    CHECK(screen.size() == 1 && screen[0].at == kFull && last_layout() == "mono");
    at<uint8_t>(flag) = 0;
    calls.clear();
    frame(world);
    CHECK(calls.size() == 2 && halves(0, 1) && last_layout() == "hsbs" && last_tag() == "stereo-hsbs");
  }
  // A few updates without a camera we know keep the halves; it only takes them away when it lasts.
  {
    int before, after;
    last_layout(&before);
    Opt odd = world;
    memset(odd.b + 0x10, 0, 8);
    calls.clear();
    for (int i = 0; i < 10; i++) frame(odd);
    CHECK(calls.size() == 10 && halves(9, 9) && last_layout(&after) == "hsbs" && after == before);
    frame(odd);
    CHECK(screen.size() == 1 && screen[0].at == kFull && last_layout() == "mono");
    frame(world);
    CHECK(halves(11, 12) && last_layout() == "hsbs");
  }
  // Frame generation, DLSS (fixed, dynamic) or FSR: left on, and the game's own full picture from the first frame.
  for (auto [dlss, fsr] : {std::pair{2u, 0u}, {6u, 0u}, {0u, 1u}}) {
    frame(world);
    calls.clear();
    fg_frames = 0;
    set_fg(dlss, fsr);
    frame(world);
    CHECK(calls.size() == 1 && calls[0].x == 100 && calls[0].cut && screen.size() == 1 && screen[0].at == kFull);
    frame(world);
    CHECK(calls.size() == 2 && !calls[1].cut && screen.size() == 1 && screen[0].at == kFull && last_tag() == "" && last_layout() == "mono");
    CHECK(fg_frames == 4 && swapchain_kind == (dlss ? 1 : 2) && fg_dlss == dlss && fg_fsr == fsr);
    set_fg(0, 0);
    if (dlss) frame(world);  // Streamline's switch still says on when this one starts
    calls.resize(2);
    frame(world);
    CHECK(calls.size() == 4 && halves(2, 3) && last_tag() == "stereo-hsbs");
  }
  // Every stage: the HUD in both, painted once.
  calls.clear();
  frame(world), frame(world), frame(world);
  CHECK(calls.size() == 6 && calls[2].hud && calls[3].hud && calls[2].paints == 1 && calls[3].paints == 0);
  CHECK(!calls[4].cut && !calls[5].cut && halves(4, 5));
  CHECK(calls[2].effects == 3 && calls[3].effects == 0);
  // e: the update's effects in both; the particle command starts from the same count again.
  sbs('e');
  shared();
  for (size_t i = 0; i < 4; i++)
    CHECK(calls[i].effects == 3 && calls[i].passes == 1 && calls[i].particles == 1 && calls[i].particle_draws == 6);
  for (size_t i = 0; i < 4; i++) CHECK(calls[i].videos == (i % 2 ? 0 : 3));  // one step per update, for both eyes
  test_steps(world);
  sbs('e', "swap_eyes = 1\n");
  calls.clear();
  frame(world);
  CHECK(calls[0].x > 100 && calls[1].x < 100);
  // f: the histories outside the graph. Before it, each eye finds the other's.
  calls.clear();
  for (int i = 0; i < 4; i++) frame(world);
  for (size_t i = 2; i < 8; i++) CHECK(calls[i].volume == i && calls[i].light == i);
  sbs('f');
  calls.clear();
  for (int i = 0; i < 4; i++) frame(world);
  CHECK(calls[0].cut && calls[1].cut && !calls[0].volume_valid && !calls[1].volume_valid);
  for (size_t i = 2; i < 8; i++)
    CHECK(!calls[i].cut && calls[i].volume_valid && calls[i].volume == i - 1 && calls[i].light == i - 1 && calls[i].taa == i - 1);
  for (int i = 0; i < 3; i++) CHECK(*reinterpret_cast<uint64_t*>(taa_obj + 0x18 + 0x2d8 * i) == 0x77);
  // A second call that takes too long ends 3D until the mode is chosen again.
  calls.clear();
  slow_ms = 2200;
  frame(world);
  slow_ms = 0;
  CHECK(calls.size() == 2);
  frame(world);
  CHECK(calls.size() == 3 && screen.size() == 1 && screen[0].at == kFull && last_layout() == "mono");
  // The game stops drawing its picture: no halves, no pair, and the window tag goes.
  sbs('e', "swap_eyes = 0\n");
  write_ini("[stereo]\nmode = off\n"), Sleep(600), frame(world);
  sbs('e');
  frame(world), frame(world);
  CHECK(last_tag() == "stereo-hsbs");
  nothing_to_draw = true;
  for (int i = 0; i < 10; i++) frame(world);
  nothing_to_draw = false;
  calls.clear();
  frame(world);
  CHECK(calls.size() == 1 && screen.size() == 1 && screen[0].at == kFull && last_tag() == "");
  CHECK(ui_worst == 1);  // no update went by without a paint
}

#include "fake_hall.h"
#include "fake_depth.h"

static void test_culling() {
  const Opt world = make_options(true, true);
  cull_on = true;
  auto run = [&](const char* mode, const char* debug, int n = 6) {
    write_ini((std::string("[stereo]\nmode = ") + mode + "\nseparation = 50\nconvergence = 4\nmax_crossed = 0\n[debug]\n" + debug + "\n[trace]\nenabled = 1\n").c_str());
    Sleep(600);
    frame(world), frame(world);
    looked[0].clear(), looked[1].clear(), cull_left_block = cull_left_constants = 0;
    for (int i = 0; i < n; i++) frame(world);
  };
  auto worst = [&](int what, bool tested_only) {
    double d = 0;
    for (const Looked& l : looked[what])
      if (l.tested || !tested_only) d = std::max(d, l.off);
    return d;
  };
  auto tested = [&](size_t eye) {  // of six pairs
    int n = 0;
    for (size_t i = eye; i < looked[0].size(); i += 2) n += looked[0][i].tested;
    return n;
  };
  const double shift = .05 * .9 / 4, right = 1e-3;
  auto untouched = [&] { return cull_left_block < 1e-4 && cull_left_constants < 1e-4 && at<uint8_t>(0x6128e10) == 1; };
  run("sbs", "");  // as shipped, before the key is ever written: taking it out of the file again wouldn't bring the default back
  CHECK(looked[0].size() == 12 && tested(0) == 6 && worst(0, false) < right && untouched());
  run("off", "culling = 1");  // 2D: the game's own, and it is right
  const int blocks = cull_blocks;
  frame(world);
  CHECK(cull_blocks == blocks + 1 && worst(0, false) < right && untouched());
  run("sbs", "culling = 0");  // the fault: beside it by the shift, and only the first eye tests
  CHECK(looked[0].size() == 12 && tested(0) == 6 && tested(1) == 0);
  CHECK(fabs(worst(0, true) - shift) < right && fabs(worst(1, false) - shift) < right && untouched());
  run("sbs", "culling = 1");
  CHECK(looked[0].size() == 12 && tested(0) == 6 && worst(0, false) < right && untouched());
  double depth = 0;
  for (const Looked& l : looked[0]) depth = std::max(depth, l.depth);
  CHECK(depth < 1e-4);
  CHECK(fabs(worst(1, false) - shift) < right);
  run("sbs", "culling = 2");  // the particles too, and the constants they set are put right again
  CHECK(worst(0, false) < right && worst(1, false) < right && untouched());
  run("sbs", "culling = 3");  // neither eye tests, and the setting is back after each render
  CHECK(tested(0) == 0 && tested(1) == 0 && untouched());
  run("left", "culling = 0");  // one eye's camera only: the same fault, the same cure
  CHECK(fabs(worst(0, true) - shift) < right);
  run("left", "culling = 1");
  CHECK(looked[0].size() == 6 && looked[0].back().tested && worst(0, false) < right && untouched());
  run("off", "culling = 3");
  CHECK(looked[0].back().tested && untouched());
  cull_on = false;
}

#include "fake_nav.h"

int main(int argc, char** argv) {
  std::string how = argc > 1 ? argv[1] : "";
  size_t image = 0x65c3000;
  for (size_t at = 0x1000000; at < image; at += 0x10000)
    if (!VirtualAlloc(base + at, std::min<size_t>(0x10000, image - at), MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE)) {
      printf("FAIL can't map +%#zx\n", at);
      return 1;
    }
  auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
  DWORD old;
  VirtualProtect(nt, sizeof *nt, PAGE_READWRITE, &old);
  nt->FileHeader.TimeDateStamp = how == "other-build" ? 1 : 0x6b0f5932;
  nt->OptionalHeader.SizeOfImage = DWORD(image);
  nt->OptionalHeader.CheckSum = 0x619a6e2;
  if (how.rfind("nav", 0) == 0) return test_nav(how == "nav");
  ui_wanted = how == "markers";
  build_code();
  uint8_t before[16];
  memcpy(before, base + 0x3012a20, 16);
  auto patched = [&] { return memcmp(before, base + 0x3012a20, 16) != 0; };
  if (how == "other-bytes") base[0x3012a20] = 0x90, base[0x3012a21] = 0x90, memcpy(before, base + 0x3012a20, 16);

  if (how == "wide-fg") {  // full side-by-side with frame generation already on in the settings
    write_ini("[stereo]\nmode = sbs\noutput = sbs\nstage = b\n[trace]\nenabled = 0\n");
    fg_dlss = 4, fg_fsr = 1;
    CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
    Sleep(1500);
    set_fg(4, 1);  // the game applies its saved settings
    CHECK(swapchain_kind == 0);
    const Opt w = make_options(true, true);
    frame(w), frame(w);
    CHECK(calls.size() == 3 && screen.size() == 2 && screen[0].at == kFull && screen[1].at == (Box{W, 0, W, H}));
    CHECK(screen[0].call == 1 && screen[1].call == 2 && fg_frames == 0 && last_tag() == "stereo-sbs");
    CHECK(count_of(read_log(), "it is kept off") == 1);
    puts(fails ? "FAILED" : "PASSED");
    return fails != 0;
  }
  if (how == "wide") {  // full side-by-side is chosen at launch: every picture twice as far right, even with 3D off
    write_ini("[stereo]\nmode = sbs\noutput = sbs\nstage = b\n[trace]\nenabled = 0\n");
    CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
    Sleep(1500);
    CHECK(patched());
    const Opt w = make_options(true, true);
    const Box right{W, 0, W, H};
    auto both = [&](size_t a, size_t b) {
      return screen.size() == 2 && screen[0].at == kFull && screen[0].call == a && screen[1].at == right &&
             screen[1].clip == right && screen[1].call == b;
    };
    frame(w);
    CHECK(calls.size() == 1 && both(0, 0));  // 3D starts after a first world frame
    frame(w);
    CHECK(calls.size() == 3 && both(1, 2) && last_tag() == "stereo-sbs");
    // Frame generation switched on while running: it never starts, and 3D goes on. Said once.
    CHECK(read_log().find("frame generation") == std::string::npos);
    for (auto [dlss, fsr] : {std::pair{2u, 0u}, {6u, 0u}, {0u, 1u}}) {
      calls.clear();
      set_fg(dlss, fsr);
      CHECK(swapchain_kind == 0);
      frame(w), frame(w);
      CHECK(calls.size() == 4 && both(2, 3) && fg_frames == 0);
      // and when the renderer's settings are written without being applied
      fg_dlss = dlss, fg_fsr = fsr, at<uint32_t>(0x611a228) = dlss;
      frame(w);
      CHECK(calls.size() == 6 && both(4, 5) && fg_frames == 0);
    }
    CHECK(count_of(read_log(), "it is kept off") == 1);
    calls.resize(3);
    write_ini("[stereo]\nmode = off\noutput = hsbs\n[trace]\nenabled = 0\n");
    Sleep(600);
    frame(w);
    CHECK(calls.size() == 4 && calls[3].cut && both(3, 3));
    puts(fails ? "FAILED" : "PASSED");
    return fails != 0;
  }
  if (how == "fg") {  // the game's frame generation in 3D: one per eye
    auto ini = [](const char* more, const char* debug = "") {
      write_ini((std::string("[stereo]\nseparation = 50\n") + more + "[trace]\nenabled = 0\n[debug]\n" + debug).c_str());
      Sleep(600);
    };
    const std::vector<uint8_t> tag_code(base + 0x1d9d240, base + 0x1d9d250), options_code(base + 0x1d9d5f0, base + 0x1d9d600);
    auto untouched = [&] { return !memcmp(tag_code.data(), base + 0x1d9d240, 16) && !memcmp(options_code.data(), base + 0x1d9d5f0, 16); };
    ini("mode = sbs\n");
    CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
    Sleep(1500);
    const Opt w = make_options(true, true), menu = make_options(false, true);
    set_fg(2, 0);
    frame(w), frame(w);
    CHECK(untouched() && calls.size() == 2 && screen.size() == 1 && sl[1].mode == 1 && !sl.count(2));  // off: as before
    ini("mode = sbs\nframe_gen = 1\n");
    CHECK(!untouched() && read_log().find("frame generation for both eyes available") != std::string::npos);
    auto part = [](const SlView& v, uint32_t l, uint32_t t, uint32_t ww, uint32_t h) {
      return v.part[0] == t && v.part[1] == l && v.part[2] == ww && v.part[3] == h;
    };
    // At the present: both viewports on alike, each with its half and with pictures of its own render.
    auto eyes = [&](uint32_t mode, uint32_t n) {
      const SlView &a = sl[1], &b = sl[2];
      const void* token = at<const void*>(0x5cd49e0);
      bool ok = a.mode == mode && b.mode == mode && a.frames == n && b.frames == n && a.tagged == token && b.tagged == token &&
                part(a, 0, 0, W / 2, H) && part(b, W / 2, 0, W / 2, H) && halves(calls.size() - 2, calls.size() - 1);
      for (int i = 0; i < 5; i++) ok &= a.pictures[i]->call == calls.size() - 2 && b.pictures[i]->call == calls.size() - 1;
      // Without HUD: of the half's size, or Streamline ignores it, and all of it drawn.
      for (const SlView* v : {&a, &b}) ok &= v->pictures[1]->w == uint32_t(W / 2) && v->pictures[1]->drawn == Box{0, 0, W / 2, H};
      return ok;
    };
    calls.clear();
    frame(w);
    CHECK(calls.size() == 2 && eyes(1, 2));
    const int made = textures_made;
    for (int i = 0; i < 5; i++) {
      frame(w);
      CHECK(eyes(1, 2));
    }
    ini("mode = sbs\nframe_gen = 1\n", "without_hud = 0\n");  // for comparing: the game's own size, then the half's again
    frame(w);
    CHECK(!eyes(1, 2) && sl[1].pictures[1]->w == uint32_t(W) && sl[2].pictures[1]->w == uint32_t(W));
    ini("mode = sbs\nframe_gen = 1\n", "without_hud = 1\n");
    frame(w);
    CHECK(eyes(1, 2));
    CHECK(made == 8 && textures_made == made && hud_pictures == 7 && at<uint32_t>(0x5cd49d0) == 1);
    frame(menu);  // one picture for both: nothing is generated, the memory stays
    CHECK(halves(calls.size() - 1, calls.size() - 1) && sl[1].mode == 0 && sl[2].mode == 0 && sl[1].flags == 8 && sl[2].flags == 8);
    frame(w);
    CHECK(eyes(1, 2) && textures_made == made);
    at<uint8_t>(0x6119109) = 1;  // path tracing is refused: the game's own picture, with the game's own frame generation
    frame(w);
    CHECK(screen.size() == 1 && sl[1].mode == 1 && sl[2].mode == 0 && part(sl[1], 0, 0, 0, 0) && sl[1].pictures[1]->drawn == kFull);
    at<uint8_t>(0x6119109) = 0;
    set_fg(6, 0);  // dynamic
    frame(w);
    CHECK(eyes(3, 5));
    set_fg(3, 0);
    frame(w);
    CHECK(eyes(1, 3));
    // The factor changes while it runs: at every present both viewports ask for the same, and there is one count for the picture.
    for (uint32_t n : {1u, 2u, 3u, 4u, 5u, 3u, 1u, 4u}) {
      set_fg(n, 0);
      for (int i = 0; i < 3; i++) {
        frame(w);
        CHECK(eyes(1, n) && sl_now == n + 1);
      }
    }
    // Dynamic: the count follows the rate, present by present, and stays one for both. The game's own aim, then the monitor's.
    auto factors = [&](std::initializer_list<std::pair<float, uint32_t>> steps) {
      bool ok = true;
      for (auto [rate, factor] : steps) {
        sl_rate = rate;
        for (int i = 0; i < 2; i++) frame(w), ok &= eyes(3, 5) && sl_now == factor;
      }
      return ok;
    };
    set_fg(6, 0);
    at<float>(0x5cd4a20) = 160;
    CHECK(factors({{80, 2}, {55, 3}, {40, 4}, {30, 5}, {33, 5}, {80, 2}, {160, 1}, {53, 3}}) && sl_target == 160);
    at<float>(0x5cd4a20) = 0;
    CHECK(factors({{120, 2}, {80, 3}, {60, 4}, {61, 4}, {240, 1}, {60, 4}}) && sl_target == 240);
    frame(menu);  // in between, nothing is generated for a menu
    CHECK(sl_now == 1 && sl[1].mode == 0 && sl[2].mode == 0);
    CHECK(factors({{60, 4}, {120, 2}}));
    ini("mode = sbs\nframe_gen = 1\n", "fg_target = 100\n");  // the lab's own aim, for both alike
    CHECK(factors({{50, 2}, {33, 3}, {25, 4}}) && sl_target == 100 && sl[1].target == 100 && sl[2].target == 100);
    ini("mode = sbs\nframe_gen = 1\n", "fg_target = 100/200\n");  // both in turn, 30 pairs each: always one for both eyes
    int by[7]{}, turns = 0;
    bool alike = true;
    sl_rate = 50;
    for (int i = 0; i < 121; i++) {
      const uint32_t was = sl_now;
      frame(w);
      alike &= eyes(3, 5);
      by[std::min(sl_now, 6u)]++, turns += i && sl_now != was;
    }
    CHECK(alike && by[2] >= 60 && by[4] >= 60 && by[2] + by[4] == 121 && turns >= 4 && turns <= 5 && !sl_apart && !sl_alone);
    ini("mode = off\nframe_gen = 1\n", "fg_target = 100\n");  // not in 2D
    sl_rate = 80, frame(w), frame(w);
    CHECK(screen.size() == 1 && sl[1].mode == 3 && sl[1].target == 0 && sl[2].mode == 0 && sl_now == 3);
    ini("mode = sbs\nframe_gen = 1\n", "fg_target = 0\n");
    frame(w), frame(w);
    CHECK(factors({{60, 4}, {120, 2}}) && sl_target == 240);
    set_fg(2, 0), frame(w);
    CHECK(eyes(1, 2) && sl_now == 3);
    set_fg(3, 0), frame(w);
    CHECK(!sl_apart && !sl_alone);
    const int made3 = textures_made;
    CHECK(made3 == made);  // no factor needs new pictures
    for (uintptr_t p : kFgPictures) at<void*>(p) = nullptr;  // a new size: the game drops its set
    frame(w);
    CHECK(eyes(1, 3) && textures_ended == 5 && textures_freed == 5 && textures_made == made + 8);
    set_fg(0, 0);
    frame(w), frame(w);
    CHECK(halves(calls.size() - 2, calls.size() - 1));
    set_fg(0, 1);
    frame(w), frame(w);
    CHECK(screen.size() == 1 && read_log().find("not FSR's") != std::string::npos);
    set_fg(1, 0);
    frame(w), frame(w);
    CHECK(eyes(1, 1));
    ini("mode = sbs\nframe_gen = 1\n", "only_generated = 1\n");
    frame(w);
    CHECK(eyes(1, 1) && sl[1].flags == 9 && sl[2].flags == 9);
    ini("mode = off\nframe_gen = 1\n");  // 2D: the game's own again, and the second viewport lets go
    frame(w);
    CHECK(screen.size() == 1 && sl[1].mode == 1 && part(sl[1], 0, 0, 0, 0) && sl[2].mode == 0 && sl[2].flags == 0);
    const int sent = sl[2].options;
    frame(w), frame(w);
    CHECK(sl[2].options == sent && sl[1].mode == 1);
    ini("mode = sbs\nframe_gen = 1\n");
    frame(w), frame(w);
    CHECK(eyes(1, 1));
    set_fg(3, 0), frame(w);
    CHECK(eyes(1, 3));
    // Streamline takes one viewport only: neither eye generates at that present, then the refusal of before.
    for (int refused : {2, 1}) {
      sl_shown.clear(), sl_refuses = refused, set_fg(refused, 0);
      frame(w);
      sl_refuses = 0;
      CHECK(sl_now == 1 && sl[1].mode == 0 && sl[2].mode == 0);
      frame(w), frame(w);
      CHECK(screen.size() == 1 && sl[1].mode == 1 && sl[2].mode == 0);
      CHECK(read_log().find(refused == 2 ? "Streamline refused it for two eyes (0, 7)" : "Streamline refused it for two eyes (7, 0)") != std::string::npos);
      ini("mode = off\nframe_gen = 1\n"), frame(w);
      ini("mode = sbs\nframe_gen = 1\n"), frame(w), frame(w);
      CHECK(eyes(1, refused));
    }
    CHECK(!sl_apart);
    sl_refuses = 0;
    // The switch itself, live: off, the game's own frame generation in its own picture; on, both eyes at once.
    for (uint32_t n : {1u, 3u, 6u}) {
      const uint32_t mode = n == 6 ? 3 : 1, frames = n == 6 ? 5 : n;
      set_fg(n, 0), frame(w), frame(w);
      CHECK(eyes(mode, frames));
      ini("mode = sbs\nframe_gen = 0\n");
      frame(w), frame(w);
      CHECK(screen.size() == 1 && sl[1].mode == mode && part(sl[1], 0, 0, 0, 0) && sl[2].mode == 0 && sl[2].flags == 0);
      ini("mode = sbs\nframe_gen = 1\n");
      frame(w), frame(w);
      CHECK(eyes(mode, frames));
    }
    CHECK(read_log().find("for 3D, turn on \"Frame generation in 3D\"") != std::string::npos);
    // On from the launch: during the logos there is no upscaler yet. The game's own picture, one line that asks for nothing, then 3D.
    CHECK(read_log().find("still starting it") == std::string::npos);
    at<uint32_t>(0x6117cd4) = 0;
    frame(w), frame(w);
    CHECK(screen.size() == 1 && sl[1].mode == 3 && sl[2].mode == 0 && count_of(read_log(), "still starting it: 3D follows by itself") == 1);
    at<uint32_t>(0x6117cd4) = 2;
    frame(w), frame(w);
    CHECK(eyes(3, 5) && read_log().find("it needs DLSS") == std::string::npos);
    at<uint32_t>(0x6117cd4) = 1;  // another upscaler is said
    frame(w), frame(w);
    CHECK(screen.size() == 1 && read_log().find("it needs DLSS as the upscaler") != std::string::npos);
    at<uint32_t>(0x6117cd4) = 2;
    frame(w), frame(w);
    CHECK(eyes(3, 5));
    CHECK(!sl_apart && !sl_alone);
    if (getenv("SHOW")) puts(read_log().c_str());
    puts(fails ? "FAILED" : "PASSED");
    return fails != 0;
  }
  if (how == "probe") {
    at<int>(0x5ed7d10 + 5 * 0x10 + 8) = 4, at<int>(0x5cf98e0) = 100;
    at<uint32_t>(0x5fdf600 + 5 * 0x88) = 0x10000000, at<uint32_t>(0x5fdf600 + 5 * 0x88 + 4) = 10;
    memcpy(&at<char>(0x5fdf600 + 5 * 0x88 + 8), "g_fFadeOut", 10);
    const std::string ini = "[stereo]\nmode = sbs\nseparation = 50\n[debug]\nprobe = 1\n";
    write_ini(ini.c_str());
    CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
    Sleep(1500);
    const Opt w = make_options(true, true);
    for (int i = 0; i < 200; i++) frame(w);
    CHECK(calls.size() == 399 && constants_set == 399 && shaders_found == 399);
    CHECK(count_of(read_log(), "probe: window") == 0);
    at<uint8_t>(0x6172561) = 1, calls.push_back({});  // so that first eyes are even calls
    lacks = true;
    for (int i = 0; i < 70; i++) frame(w);
    std::string l = read_log();
    if (getenv("SHOW")) puts(l.c_str());
    CHECK(count_of(l, "probe: window 1 from pair") == 1 && count_of(l, "probe: window ends") == 1);
    CHECK(count_of(l, "constant g_fFadeOut: 1 and 0 times") == 3 && count_of(l, "shader fade to_black: 1 and 0 times") == 3);
    CHECK(count_of(l, "g_fFadeOut is now 1 ") == 1);
    // Each part on its own, live.
    lacks = false;
    calls.clear();
    write_ini((ini + "ui_paint = 1\nworld_videos = 1\nhud_videos = 1\nstores = 1\nown_viewport = 0\nown_kept = 0\n").c_str());
    Sleep(600);
    frame(w);
    CHECK(calls[0].paints == 1 && calls[1].paints == 1 && calls[0].videos == 3 && calls[1].videos == 3 && calls[0].stores == 2);
    CHECK(calls[0].viewport == calls[1].viewport);
    calls.clear();
    write_ini((ini + "hud = 2\n").c_str());  // the UI is still painted once, by whoever draws it
    Sleep(600);
    frame(w);
    CHECK(!calls[0].hud && calls[1].hud && calls[0].paints == 0 && calls[1].paints == 1);
    write_ini((ini + "hud = 1\n").c_str());
    Sleep(600);
    frame(w);
    CHECK(calls[2].hud && !calls[3].hud && calls[2].paints == 1);
    puts(fails ? "FAILED" : "PASSED");
    return fails != 0;
  }
  if (how == "culling") {  // what is hidden is looked up where it is
    write_ini("[stereo]\nmode = off\n[trace]\nenabled = 1\n");
    CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
    Sleep(1500);
    test_culling();
    CHECK(read_log().find("culling: not on this build") == std::string::npos);
    puts(fails ? "FAILED" : "PASSED");
    return fails != 0;
  }
  if (how == "hallway") {  // a picture that is fed back to itself: each eye its own
    test_hallway();
    puts(fails ? "FAILED" : "PASSED");
    return fails != 0;
  }
  if (how == "thread") {  // frame generation presents on a thread of its own: the depth is still read by the renderer
    test_thread();
    puts(fails ? "FAILED" : "PASSED");
    return fails != 0;
  }
  if (how == "live") {  // the game's settings changed for a measurement, with 3D off
    auto u32 = [](size_t at) -> uint32_t& { return *reinterpret_cast<uint32_t*>(self_obj + at); };
    u32(0x5fc) = 3, u32(0x604) = 2, u32(0x610) = 3, self_obj[0x634] = 1, u32(0x664) = 2560, u32(0x668) = 1440, u32(0x688) = 77;
    const std::string ini = "[stereo]\nmode = off\n[debug]\nrenderer = ";
    write_ini((ini + "\n").c_str());
    CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
    Sleep(1500);
    const Opt w = make_options(true, true);
    frame(w);
    CHECK(calls.size() == 1 && u32(0x610) == 3 && u32(0x688) == 77);
    applied = 0;
    write_ini((ini + "pt0,rr0,render1920x1080\n").c_str()), Sleep(600);
    CHECK(applied == 0);  // only between two updates
    frame(w), frame(w);
    CHECK(applied == 1 && u32(0x610) == 0 && !self_obj[0x634] && u32(0x5fc) == 2 && u32(0x664) == 1920 && u32(0x668) == 1080 && u32(0x604) == 2);
    write_ini((ini + "direct1\n").c_str()), Sleep(600), frame(w);  // from the launch's settings again, not from the last ones
    CHECK(applied == 2 && u32(0x610) == 3 && self_obj[0x634] && u32(0x5fc) == 3 && u32(0x664) == 2560 && u32(0x604) == 1 && u32(0x688) == 77);
    for (const char* bad : {"pt7", "pt", "speed1", "render1920", "pt0,,rr0"}) write_ini((ini + bad + "\n").c_str()), Sleep(600), frame(w);
    CHECK(applied == 2 && u32(0x610) == 3 && count_of(read_log(), "isn't known: nothing changed") == 5);
    // The lab's limit on pictures a second, there and gone.
    auto ten = [&] {
      frame(w);
      const ULONGLONG t0 = GetTickCount64();
      for (int i = 0; i < 10; i++) frame(w);
      return GetTickCount64() - t0;
    };
    write_ini((ini + "\nmax_fps = 20\n").c_str()), Sleep(600);
    const ULONGLONG limited = ten();
    write_ini((ini + "\nmax_fps = 0\n").c_str()), Sleep(600);
    CHECK(limited >= 450 && limited < 700 && ten() < 200);
    puts(fails ? "FAILED" : "PASSED");
    return fails != 0;
  }
  if (how == "half") {  // each eye at half the width: only while the picture is in halves, and nothing else changes shape
    auto u32 = [](size_t at) -> uint32_t& { return *reinterpret_cast<uint32_t*>(self_obj + at); };
    u32(0x654) = W, u32(0x658) = H, u32(0x65c) = W, u32(0x660) = H, u32(0x664) = 1280, u32(0x668) = 720, u32(0x688) = 77;
    at<uint32_t>(0x6172548) = 1280, at<uint32_t>(0x617254c) = 720;
    const std::string on = "[stereo]\nmode = sbs\nseparation = 50\nhalf_width = ", off = "[stereo]\nmode = off\nhalf_width = 1\n";
    const Opt w = make_options(true, true), menu = make_options(false, true);
    auto is = [&](size_t from, uint32_t ow, uint32_t iw) {  // every call since: sizes, the bars' width, the HUD current and 1:1
      bool ok = from < calls.size();
      for (size_t i = from; i < calls.size(); i++) {
        const Call& c = calls[i];
        ok &= c.out[0] == ow && c.out[1] == H && c.in[0] == iw && c.in[1] == 720 && c.shape == W;
        ok &= c.ui_width == ow && c.ui_from == W;
        // A dialog's panel across the middle shows what is behind it, on both sides.
        for (double x : {0.25, 0.49, 0.51, 0.75}) ok &= std::abs(panel_shows(c, x) - x) < 1e-6;
      }
      return ok;
    };
    // The effect graphs, run by the game's side before the picture: their sizes, and how often they were started again.
    uint32_t game_sizes[] = {1280, 720, 1280, 720, W, H};
    auto graphs = [&](int updates, uint32_t rw, uint32_t ow, int changes, uint8_t enabled = 1) {
      memcpy(base + 0x5cb6768, game_sizes, sizeof game_sizes);
      graph_changes = 0;
      for (int i = 0; i < updates; i++) game(0x1b252a0, nullptr, (void*)&enabled, nullptr, (void*)graph, nullptr, nullptr);
      const uint32_t want[] = {rw, game_sizes[1], rw, game_sizes[3], ow, game_sizes[5]};
      return !memcmp(graph, want, sizeof want) && graph_changes == changes && !memcmp(base + 0x5cb6768, game_sizes, sizeof game_sizes);
    };
    write_ini((on + "0\n").c_str());
    CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
    Sleep(1500);
    frame(w), frame(w);
    CHECK(graphs(3, 1280, W, 1));
    CHECK(calls.size() == 3 && is(0, W, 1280) && applied == 0 && base[0x353e3c0] == 0x48 && base[0x30174f0] == 0x48);  // off: untouched
    write_ini((on + "1\n").c_str()), Sleep(600);
    calls.clear(), frame(w);  // this update as before; the switch comes after its present
    CHECK(is(0, W, 1280) && applied == 1 && at<uint32_t>(0x6172538) == uint32_t(W) && u32(0x65c) == uint32_t(W));
    calls.clear(), frame(w), frame(w), frame(w);
    CHECK(calls.size() == 6 && is(0, W / 2, 640) && halves(4, 5) && applied == 1 && u32(0x688) == 77);
    CHECK(ui_registered == 2);  // the pages are told of a new backdrop at the switch only: 2D's, then ours
    CHECK(calls[1].cut && !calls[4].cut && !calls[5].cut);
    CHECK(graphs(3, 1280, W, 0, 0));  // not enabled: left alone
    CHECK(graphs(5, 640, W / 2, 1) && graphs(5, 640, W / 2, 0));  // half as wide, told of it once
    CHECK(calls[4].ui_painted == calls[5].ui_painted && ui_taken.size() == 3 && !ui_faults);  // squeezed once for both
    CHECK(ui_node(1)->texture()->w == uint32_t(W) && *reinterpret_cast<int*>(ui_inner + 0x848) == W);
    calls.clear(), frame(menu), frame(menu);  // a menu between two pairs keeps it
    CHECK(calls.size() == 2 && is(0, W / 2, 640) && applied == 1 && screen.size() == 2);
    alignas(16) uint8_t block[0xdc];  // the player picks another size
    memcpy(block, self_obj + 0x5b0, sizeof block);
    const uint32_t more[] = {1366, 768, 1366, 768, 911, 512};
    memcpy(block + 0xa4, more, sizeof more);
    game(0x30174f0, (void*)self_obj, (void*)block, 0);
    game_sizes[0] = game_sizes[2] = 911, game_sizes[1] = game_sizes[3] = 512, game_sizes[4] = 1366, game_sizes[5] = 768;
    CHECK(graphs(4, 456, 684, 1));
    calls.clear(), frame(w), frame(w);
    CHECK(calls[3].out[0] == 684 && calls[3].out[1] == 768 && calls[3].in[0] == 456 && calls[3].in[1] == 512 && calls[3].shape == 1368);
    CHECK(calls[3].ui_width == 684 && calls[3].ui_from == 1368 && ui_taken.size() == 3 && !ui_faults);
    CHECK(panel_shows(calls[3], 0.75) == 0.75);
    write_ini(off.c_str()), Sleep(600), applied = 0;
    frame(w), calls.clear(), frame(w);
    CHECK(graphs(4, 911, 1366, 1) && graphs(2, 911, 1366, 0));
    CHECK(applied == 1 && calls.size() == 1 && calls[0].out[0] == 1366 && calls[0].in[0] == 911 && calls[0].shape == 1366);
    CHECK(calls[0].ui_width == 1366 && ui_taken.empty() && !ui_faults);
    write_ini((on + "1\n[debug]\nrenderer = render1920x1080,output1920x1080\n").c_str()), Sleep(600);  // both change the settings
    frame(w), frame(w), calls.clear(), frame(w);
    CHECK(calls[1].out[0] == W / 2 && calls[1].in[0] == W / 2 && calls[1].shape == uint32_t(W));
    write_ini((on + "1\n[debug]\nrenderer = output1920x1080\n").c_str()), Sleep(600);
    frame(w), calls.clear(), frame(w);
    CHECK(calls[1].out[0] == W / 2 && calls[1].in[0] == 456 && calls[1].in[1] == 512 && !ui_faults);  // the launch's render size, halved once
    at<uint8_t>(0x61190f3) = 1;  // refused: the game's own picture, at full width
    frame(w), calls.clear(), frame(w);
    CHECK(calls.size() == 1 && calls[0].out[0] == uint32_t(W) && calls[0].in[0] == 911 && screen.size() == 1 && ui_taken.empty());
    if (getenv("SHOW")) puts(read_log().c_str());
    puts(fails ? "FAILED" : "PASSED");
    return fails != 0;
  }
  if (how == "markers") {  // what stands for a place sits there in both eyes, the rest of the page stays
    for (auto [at, v] : {std::pair{0x654, W}, {0x658, H}, {0x65c, W}, {0x660, H}, {0x664, 1280}, {0x668, 720}}) at_of<uint32_t>(self_obj, size_t(at)) = uint32_t(v);
    at<uint32_t>(0x6172548) = 1280, at<uint32_t>(0x617254c) = 720;
    ui_layer = new UiTexture{.w = 64, .h = 64, .format = 0x0f};
    at_of<void*>((void*)ui_layer->d3d, 0x58) = ui_resource();
    const std::string on = "[stereo]\nmode = sbs\nseparation = 50\nconvergence = 4\nmax_crossed = 0\n", off = "[stereo]\nmode = off\n";
    struct Place { float p[3]; double x, y, z; } a{{101, 3, -290}, 0, 0, 0}, b{{98, 2.5f, -270}, 0, 0, 0};
    Opt w = make_options(true, true);
    bool aiming = true;
    std::vector<UiElement> menu;  // a page of its own instead of the HUD, while the game goes on projecting its places
    // One update: the game projects its places, writes the page, which is painted in the frame.
    auto update = [&](bool rich) {
      for (Place* p : {&a, &b}) {
        float out[2];
        game(0x181eed0, (float*)out, (const float*)p->p, (const uint8_t*)(w.b + 0x10), uint8_t(0));
        p->x = out[0], p->y = out[1], p->z = p->p[2] + 300;
      }
      uint32_t flag = 8, *state = &flag;
      float offsets[0x18]{};
      offsets[12] = 0.5f, offsets[13] = 0.55f;
      void* components[6] = {offsets, nullptr, nullptr, nullptr, nullptr, (void*)1};
      if (aiming) game(0x1f59c00, (void*)components, nullptr, (void*)&state, nullptr, nullptr);
      ui_page = {{1, 0.5, 0.5, 1, 1, 0}, {2, 0.1, 0.9, 0.1, 0.05}, {4, a.x, a.y, 0.02, 0.03}};
      if (rich) {
        ui_page.push_back({5, a.x + 0.015, a.y + 0.02, 0.01, 0.01});       // a part of it, with its own transform
        ui_page.push_back({6, b.x, b.y, 0.05, 0.01});                      // another one
        ui_page.push_back({7, 0.5, 0.55, 0.007, 0.012});                   // the reticle, near one
        ui_page.push_back({8, b.x, b.y + 0.01, 0.03, 0.01, 0});            // with the plain transform the flat ones have
        ui_page.push_back({102, a.x, a.y - 0.03, 0.02, 0.02, -1, true});   // drawn into a texture first
        ui_page.push_back({10, a.x - 0.02, a.y + 0.03, 0.015, 0.02, -1, false, 1});             // cut with a rectangle that fits it
        ui_page.push_back({11, a.x - 0.02, a.y - 0.02, 0.01, 0.02, -1, false, 0, true});       // the icon beside it, with a shader of its own
        ui_page.push_back({12, a.x + 0.02, a.y - 0.02, 0.01, 0.02, -1, false, 2, true});       // both, and
        ui_page.push_back({13, 0.9, 0.2, 0.05, 0.05, -1, false, 2});                           // something that stays under the same one
        ui_page.push_back({14, 0.8, 0.2, 0.05, 0.05, -1, false, 3, true});                     // a gauge that isn't a marker
        ui_page.push_back({9, 0.7, 0.9, 0.1, 0.05, 0});                    // flat again
        // Outlines: a key's icon beside a prompt, cut to fit; one whose vertices we never saw; and one that is no marker's.
        ui_page.push_back({15, a.x + 0.01, a.y + 0.016, 0.018, 0.03, -1, false, 4, false, 1});
        ui_page.push_back({16, b.x - 0.01, b.y - 0.016, 0.018, 0.03, -1, false, 5, false, 2});
        ui_page.push_back({17, 0.9, 0.4, 0.07, 0.13, -1, false, 6, false, 1});
      }
      if (!menu.empty()) ui_page = menu;
      ui_page_step();
      frame(w);
    };
    // Where a name is in an eye's picture, less where the page put it.
    auto moved = [&](size_t call, int name) {
      const UiDrawn* d = nullptr;
      for (const UiDrawn& e : ui_pictures[calls[call].ui_shown]) if (e.name == name) d = &e;
      const UiElement* e = nullptr;
      for (const UiElement& i : ui_page) if (i.name == name) e = &i;
      return d && e ? d->x - e->x : 99;
    };
    auto shift = [](double z) { return 0.5 * 0.9 * 0.05 * (1 / z - 0.25); };  // the left eye's
    auto at_depth = [&](size_t l, int name, double z) { return std::abs(moved(l, name) - shift(z)) < 1e-5 && std::abs(moved(l + 1, name) + shift(z)) < 1e-5; };
    auto flat = [&](size_t l, int name) { return std::abs(moved(l, name)) < 1e-6 && std::abs(moved(l + 1, name)) < 1e-6; };
    write_ini(on.c_str());
    CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
    Sleep(1500);
    CHECK(read_log().find("markers and reticle at their depth available") != std::string::npos);
    update(false), update(false), update(false);
    CHECK(calls.size() == 5 && halves(3, 4) && calls[3].ui_shown != calls[4].ui_shown);
    CHECK(at_depth(3, 4, 10) && flat(3, 1) && flat(3, 2) && !ui_bad && !ui_faults);
    ui_whole = 0;
    update(true), update(true);
    CHECK(ui_whole == 2);  // the page is told to paint all of itself
    CHECK(at_depth(7, 4, 10) && at_depth(7, 5, 10) && at_depth(7, 6, 30) && at_depth(7, 102, 10));
    CHECK(at_depth(7, 10, 10) && at_depth(7, 11, 10) && at_depth(7, 12, 10) && flat(7, 13) && flat(7, 14));  // all of one marker at one depth
    CHECK(at_depth(7, 15, 10) && at_depth(7, 16, 30) && flat(7, 17));
    CHECK(at_depth(7, 8, 30) && flat(7, 1) && flat(7, 2) && flat(7, 9));  // the constants they share are cut in two
    CHECK(flat(7, 7));  // the reticle, with no depth picture to be had: on the screen
    for (size_t c : {7, 8}) {
      const auto& d = ui_pictures[calls[c].ui_shown];
      CHECK(d.size() == ui_page.size());  // each once
      for (const UiDrawn& e : d) if (e.name == 102) CHECK(e.inside == 2);
      CHECK(std::all_of(d.begin(), d.end(), [](const UiDrawn& e) { return e.alpha == 1; }));
      for (const UiDrawn& e : d) CHECK(e.lost * W < 1);  // nothing of a marker is cut off at its old place
    }
    // Each eye's panels show that eye's picture: the right one's is the pair's before.
    const auto &l = ui_pictures[calls[7].ui_shown], &q = ui_pictures[calls[8].ui_shown];
    CHECK(l[0].backdrop == (const void*)ui_scene.d3d && q[0].backdrop != l[0].backdrop && ui_of(q[0].backdrop) && ui_of(q[0].backdrop)->painted % 2 == 1);
    // A new place, farther away: its depth at once. The old one stays where it was.
    a.p[0] = 103, a.p[2] = -250;
    update(true);
    CHECK(at_depth(9, 4, 50) && at_depth(9, 6, 30));
    // It moves on, a little each time: nothing of it stays where it was, in either eye.
    for (int i = 0; i < 4; i++) {
      a.p[0] += 0.3f, calls.clear(), update(true);
      for (size_t c : {0, 1}) CHECK(ui_pictures[calls[c].ui_shown].size() == ui_page.size());
    }
    // A menu over the paused game: a title near a place, one right on it by chance, with a line beside it. Nothing there has a depth; after it, all has again.
    menu = {{1, 0.5, 0.5, 1, 1, 0}, {20, a.x + 0.01, a.y + 0.01, 0.08, 0.03}, {21, b.x, b.y, 0.05, 0.02}, {22, b.x + 0.02, b.y + 0.03, 0.05, 0.02},
            {23, a.x + 0.02, a.y + 0.05, 0.07, 0.02}, {24, a.x + 0.09, a.y + 0.05, 0.06, 0.02}, {25, a.x + 0.14, a.y + 0.05, 0.03, 0.02}};  // a line of text in three runs
    Sleep(120), calls.clear(), update(true);
    CHECK(flat(0, 20));  // a tenth of a second after the marker was there last
    aiming = false, Sleep(500), calls.clear();
    for (int i = 0; i < 4; i++) update(true);
    for (size_t c : {0, 2, 4, 6}) CHECK(flat(c, 20) && flat(c, 21) && flat(c, 22) && flat(c, 1) && flat(c, 23) && flat(c, 24) && flat(c, 25));
    // Not playing, and the page's marker is new: it has its depth once the camera moves (a conversation's).
    menu.clear(), Sleep(400), calls.clear(), update(true);
    CHECK(flat(0, 4) && flat(0, 5));
    a.p[0] += 0.4f, calls.clear(), update(true);
    CHECK(at_depth(0, 4, 50) && at_depth(0, 5, 50) && at_depth(0, 10, 50));
    // While playing, a menu's element near a place that the game shows nothing for.
    aiming = true, menu = {{1, 0.5, 0.5, 1, 1, 0}, {20, a.x + 0.01, a.y + 0.01, 0.08, 0.03}}, Sleep(500), calls.clear(), update(true), update(true);
    CHECK(flat(0, 20) && flat(2, 20));
    // The HUD again, a part drawn before its marker: both at their depth in the first picture.
    menu = {{1, 0.5, 0.5, 1, 1, 0}, {5, a.x + 0.015, a.y + 0.02, 0.01, 0.01}, {4, a.x, a.y, 0.02, 0.03}}, Sleep(500), calls.clear(), update(true);
    CHECK(at_depth(0, 4, 50) && at_depth(0, 5, 50));
    menu.clear(), calls.clear(), update(true);
    CHECK(at_depth(0, 4, 50) && at_depth(0, 6, 30) && flat(0, 2));
    // A health bar over an enemy that walks nearer, the page two pictures late: its frame is drawn before the bar, whose origin is the place; its level beside it.
    std::vector<std::pair<double, double>> late(3, {a.x, a.y});
    for (int i = 0; i < 24; i++) {
      a.p[0] += 0.15f, a.p[2] -= 0.3f;
      const auto [x, y] = late[late.size() - 2];
      menu = {{1, 0.5, 0.5, 1, 1, 0}, {31, x - 0.001, y - 0.021, 0.028, 0.011, -1}, {30, x, y, 0.0243, 0.007, -1, false, 0, false, 0, 0.0199}, {32, x + 0.02, y - 0.02, 0.008, 0.013, -1}, {2, 0.1, 0.9, 0.1, 0.05}};
      calls.clear(), update(true), late.push_back({a.x, a.y});
      if (i > 2) CHECK(at_depth(0, 30, a.z) && at_depth(0, 31, a.z) && at_depth(0, 32, a.z) && flat(0, 2));
    }
    // One far away, as measured in the game: the page has made it smaller around a point above its origin, which then isn't on its place. It runs; its level is
    // drawn after it. A thing of the HUD with a bar's shape, near where the enemy starts, stays on the screen: at the latest a few pictures after the enemy has left it.
    a.p[0] = 105, a.p[2] = -250, menu.clear(), Sleep(500), update(true), late.assign(3, {a.x, a.y});
    const double hud_x = a.x, hud_y = a.y;
    for (int i = 0; i < 30; i++) {
      a.p[0] += 0.5f;
      const auto [x, y] = late[late.size() - 2];
      menu = {{1, 0.5, 0.5, 1, 1, 0}, {33, x, y - 0.0092, 0.0556, 0.0169, -1, false, 0, false, 0, 0.0116}, {34, x - 0.03, y - 0.02, 0.008, 0.01, -1},
              {35, hud_x, hud_y - 0.004, 0.06, 0.02, -1, false, 0, false, 0, 0.013}, {2, 0.1, 0.9, 0.1, 0.05}};
      calls.clear(), update(true), late.push_back({a.x, a.y});
      if (i > 2) CHECK(at_depth(0, 33, a.z) && at_depth(0, 34, a.z) && flat(0, 2));
      if (i > 12) CHECK(flat(0, 35));
    }
    // The same bar with the player not playing: a line of text in a menu can look like that, so it stays.
    aiming = false, Sleep(500), calls.clear(), update(true), update(true);
    CHECK(flat(0, 33) && flat(2, 33));
    aiming = true;
    menu.clear(), a.p[0] = 105, a.p[2] = -250, Sleep(500), calls.clear(), update(true), update(true);
    // The switches, live.
    write_ini((on + "ui_markers = 0\n").c_str()), Sleep(600), calls.clear(), update(true), update(true);
    CHECK(flat(2, 4) && flat(2, 6) && flat(2, 8) && flat(2, 102));
    write_ini((on + "ui_markers = 0\nui_reticle = 0\n").c_str()), Sleep(600), calls.clear(), ui_executes = 0, update(true), update(true);
    CHECK(calls[2].ui_shown == calls[3].ui_shown && flat(2, 4) && ui_executes == 2 && ui_taken.empty());  // the game's own paint
    write_ini((on + "half_width = 1\nui_markers = 1\nui_reticle = 1\n").c_str()), Sleep(600), update(true), update(true), calls.clear(), update(true), update(true);
    CHECK(calls[2].out[0] == W / 2 && calls[2].ui_width == W / 2 && calls[2].ui_from == W && calls[2].ui_shown != calls[3].ui_shown);
    CHECK(at_depth(2, 4, 50) && at_depth(2, 6, 30) && flat(2, 2) && flat(2, 9) && !ui_bad && !ui_faults);
    // With frame generation per eye: each viewport's half has its own eye's HUD, and the pictures of its own render, whatever the factor.
    for (const char* half : {"half_width = 1\n", "half_width = 0\n"}) {
      set_fg(1, 0), write_ini((on + "frame_gen = 1\n" + half).c_str()), Sleep(600), update(true), update(true);
      for (uint32_t fg : {1u, 3u, 6u}) {
        set_fg(fg, 0), calls.clear(), update(true), update(true);
        CHECK(calls.size() == 4 && halves(2, 3) && calls[2].ui_shown != calls[3].ui_shown && at_depth(2, 4, 50) && at_depth(2, 6, 30) && flat(2, 2));
        bool own = true;
        for (uint32_t e : {1u, 2u}) {
          const SlView& v = sl[e];
          own &= v.mode == (fg == 6 ? 3u : 1u) && v.tagged == at<const void*>(0x5cd49e0) && v.part[1] == (e - 1) * W / 2 && v.part[2] == uint32_t(W) / 2;
          for (Texture* t : v.pictures) own &= t && t->call == 1 + e;
        }
        CHECK(own && !sl_apart && !sl_alone && !ui_bad && !ui_faults);
      }
    }
    set_fg(0, 0);
    write_ini(off.c_str()), Sleep(600), update(true), Sleep(1100), ui_whole = 0, ui_executes = 0, calls.clear(), update(true);
    CHECK(calls.size() == 1 && ui_whole == 0 && ui_executes == 1 && ui_taken.empty() && std::abs(moved(0, 4)) < 1e-6 && !ui_faults);  // 2D: nothing of ours
    CHECK(read_log().find("back to the screen") == std::string::npos);
    if (getenv("SHOW")) puts(read_log().c_str());
    puts(fails ? "FAILED" : "PASSED");
    return fails != 0;
  }
  if (how == "rays" || how == "rays-start") {  // the scene for the rays: once per update, and only when the option lets both eyes trace
    const std::string on = "[stereo]\nmode = sbs\nseparation = 50\n", off = "[stereo]\nmode = off\nray_tracing = 1\n";
    const std::string allowed = on + "ray_tracing = 1\n", not_allowed = on + "ray_tracing = 0\n", ways_out = "turn on \"Ray tracing in both eyes\" in the mod's options";
    uint8_t &rt = at<uint8_t>(0x61190f3), &pt = at<uint8_t>(0x6119109), &rr = at<uint8_t>(0x5cd49f7);
    auto begin_bytes = [] { return base[0x3040040] == 0x48 && base[0x30411a0] == 0x48 && base[0x3042820] == 0x48; };
    auto run = [&](int n) {
      calls.clear(), ray_begins = ray_updates = ray_faults = 0, ray_traced_old = false;
      for (auto& h : ray_history) h.clear();
      const uint64_t from = ray_scene.count();
      const Opt w = make_options(true, true);
      for (int i = 0; i < n; i++) frame(w);
      return ray_begins == n && ray_updates == n && ray_scene.count() == from + n && !ray_faults && !ray_traced_old;
    };
    if (how == "rays-start") {  // everything on in the game and in the mod before the first picture, as a player leaves it
      auto u32 = [](size_t at) -> uint32_t& { return *reinterpret_cast<uint32_t*>(self_obj + at); };
      u32(0x654) = W, u32(0x658) = H, u32(0x65c) = W, u32(0x660) = H, u32(0x664) = 1280, u32(0x668) = 720;
      rt = pt = rr = 1;
      const std::string all = allowed + "half_width = 1\n";
      write_ini(all.c_str());
      CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
      Sleep(1500);
      const Opt menu = make_options(false, true);
      for (int i = 0; i < 5; i++) frame(menu);
      CHECK(calls.size() == 5);
      frame(make_options(true, true)), frame(make_options(true, true));  // the first world picture; half width comes after a pair's present
      CHECK(run(10) && calls.size() == 20 && halves(18, 19) && calls[18].out[0] == uint32_t(W) / 2 && calls[19].out[0] == uint32_t(W) / 2);
      for (int i = 0; i < 4; i++) {  // the player changes the game's settings with 3D on
        pt = rr = i % 2;
        CHECK(run(4) && calls.size() == 8);
      }
      write_ini((allowed + "half_width = 0\n").c_str()), Sleep(600), frame(make_options(true, true));
      CHECK(run(6) && calls.size() == 12 && calls[11].out[0] == uint32_t(W));
      write_ini((not_allowed + "half_width = 1\n").c_str()), Sleep(600), frame(make_options(true, true));
      CHECK(run(6) && calls.size() == 6 && calls[5].out[0] == uint32_t(W) && screen.size() == 1);  // refused: flat and whole
      write_ini(all.c_str()), Sleep(600), frame(make_options(true, true)), frame(make_options(true, true));
      CHECK(run(6) && calls.size() == 12 && calls[11].out[0] == uint32_t(W) / 2 && !ui_faults);
      if (getenv("SHOW")) puts(read_log().c_str());
      puts(fails ? "FAILED" : "PASSED");
      return fails != 0;
    }
    rt = 1;
    write_ini(on.c_str());
    CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
    Sleep(1500);
    CHECK(run(8) && calls.size() == 8 && begin_bytes());  // refused, and none of it touched
    CHECK(count_of(read_log(), ("ray tracing is on in the game's display settings: for 3D, " + ways_out).c_str()) == 1);
    write_ini(allowed.c_str()), Sleep(600);
    CHECK(run(12) && calls.size() == 24 && !begin_bytes() && halves(22, 23));
    CHECK(fabs(calls[22].x - 99.95) < 1e-9 && fabs(calls[23].x - 100.05) < 1e-9);
    // Each eye finds what it drew itself. When the engine drops its histories, the other eye's go too.
    auto own = [&](size_t from) {
      bool ok = true;
      for (auto& h : ray_history)
        for (size_t i = 0; i < h.size(); i++) ok &= h[i] == (i < from ? 0 : i - 1);
      return ok;
    };
    auto drop = [&] {
      for (uintptr_t k : kRayKept) game(0x2ff9600, std::exchange(at<void*>(k), nullptr));
    };
    CHECK(pool_used == 18);
    drop();
    CHECK(run(4) && own(2) && pool_used == 18);
    at<uint8_t>(0x61190ff) = 1;  // NRD has one history for both
    CHECK(run(4) && calls.size() == 4);
    CHECK(count_of(read_log(), "Turn on Ray Reconstruction") == 1);
    at<uint8_t>(0x61190ff) = 0;
    pt = rr = 1;
    CHECK(run(8) && calls.size() == 16);
    write_ini(not_allowed.c_str()), Sleep(600);
    CHECK(run(8) && calls.size() == 8 && count_of(read_log(), "no 3D: path tracing with Ray Reconstruction is on") == 1);
    write_ini(allowed.c_str()), Sleep(600);
    CHECK(run(8) && calls.size() == 16);
    pt = rr = 0;
    for (int i = 0; i < 6; i++) {  // rays off and on in a running pair
      rt = i % 2;
      CHECK(run(3) == bool(i % 2) && calls.size() == 6);
    }
    write_ini(not_allowed.c_str()), Sleep(600);
    rt = 0, frame(make_options(true, true)), rt = 1;  // the option is off: gone are the second set's textures
    CHECK(pool_used == 9);
    write_ini(off.c_str()), Sleep(600);
    CHECK(run(8) && calls.size() == 8);
    puts(fails ? "FAILED" : "PASSED");
    return fails != 0;
  }
  if (how == "fg-pt") {  // all of it together: path tracing, Ray Reconstruction, half width and frame generation, per eye
    auto u32 = [](size_t at) -> uint32_t& { return *reinterpret_cast<uint32_t*>(self_obj + at); };
    u32(0x654) = W, u32(0x658) = H, u32(0x65c) = W, u32(0x660) = H, u32(0x664) = 1280, u32(0x668) = 720;
    at<uint32_t>(0x6172548) = 1280, at<uint32_t>(0x617254c) = 720;
    uint8_t &rt = at<uint8_t>(0x61190f3), &pt = at<uint8_t>(0x6119109), &rr = at<uint8_t>(0x5cd49f7);
    rt = pt = rr = 1;
    set_fg(1, 0);
    auto ini = [](const char* more, const char* debug) {
      write_ini((std::string("[stereo]\nseparation = 50\n") + more + "[trace]\nenabled = 0\n[debug]\n" + debug).c_str());
      Sleep(600);
    };
    constexpr uintptr_t kOurs[] = {0x1d9d240, 0x1d9d5f0, 0x3040040, 0x30411a0, 0x3042820, 0x353e3c0, 0x30174f0};  // tags, options, rays x3, half x2
    std::vector<uint8_t> code;
    for (uintptr_t a : kOurs) code.insert(code.end(), base + a, base + a + 16);
    auto touched = [&] {
      int n = 0;
      for (size_t i = 0; i < std::size(kOurs); i++) n += memcmp(&code[16 * i], base + kOurs[i], 16) != 0;
      return n;
    };
    const Opt w = make_options(true, true), menu = make_options(false, true);
    ini("mode = sbs\n", "");
    CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
    Sleep(1500);
    frame(w), frame(w);
    CHECK(touched() == 0 && calls.size() == 2 && screen.size() == 1 && sl[1].mode == 1 && !sl.count(2));  // by default: none of it
    const char* const all = "mode = sbs\nray_tracing = 1\nframe_gen = 1\nhalf_width = 1\n";
    const char* const none = "mode = sbs\nray_tracing = 0\nframe_gen = 1\nhalf_width = 1\n";
    // n updates: the scene for the rays once in each, traced by both eyes.
    auto run = [&](int n) {
      calls.clear(), ray_begins = ray_updates = ray_faults = 0, ray_traced_old = false;
      const uint64_t from = ray_scene.count();
      for (int i = 0; i < n; i++) frame(w);
      return ray_begins == n && ray_updates == n && ray_scene.count() == from + n && !ray_faults && !ray_traced_old;
    };
    // At the present: each viewport on, its half of the screen, pictures of its own render, and those as wide as that half
    // (`wide`: as the whole, but for the one without HUD, which Streamline ignores at another size than the half's).
    auto eyes = [&](uint32_t n, bool wide = false, uint32_t mode = 1) {
      const void* token = at<const void*>(0x5cd49e0);
      bool ok = calls.size() > 1 && halves(calls.size() - 2, calls.size() - 1);
      for (int e = 0; ok && e < 2; e++) {
        const SlView& v = sl[1 + e];
        const uint32_t in = calls.back().in[0];
        ok &= v.mode == mode && v.frames == n && v.tagged == token && v.part[1] == uint32_t(e * W / 2) && v.part[2] == uint32_t(W / 2) && v.part[3] == uint32_t(H);
        for (int i = 0; i < 5; i++)
          ok &= v.pictures[i]->call == calls.size() - 2 + e && v.pictures[i]->w == (i == 2 || i == 3 ? in : wide && i != 1 ? uint32_t(W) : v.part[2]);
        ok &= v.pictures[1]->drawn == Box{0, 0, W / 2, H};
      }
      return ok;
    };
    ini(none, "");  // rays aren't allowed: refused, at full width, with the game's own frame generation
    calls.clear(), frame(w), frame(w);
    CHECK(calls.size() == 2 && screen.size() == 1 && calls[1].out[0] == uint32_t(W) && sl[1].mode == 1 && sl[1].part[2] == 0 && sl[2].mode == 0);
    ini(all, "");
    CHECK(touched() == int(std::size(kOurs)));
    frame(w), frame(w);  // the first pair is at full width, the second has the new size
    CHECK(run(8) && calls.size() == 16 && eyes(1) && calls[15].out[0] == W / 2 && calls[15].in[0] == 640 && !ui_faults);
    CHECK(!calls[14].cut && !calls[15].cut && fabs(calls[14].x - 99.95) < 1e-9 && fabs(calls[15].x - 100.05) < 1e-9);
    int made = textures_made;
    CHECK(run(4) && textures_made == made);
    frame(menu);  // in halves, nothing generated, the size and the memory stay
    CHECK(halves(calls.size() - 1, calls.size() - 1) && sl[1].mode == 0 && sl[2].mode == 0 && calls.back().out[0] == W / 2 && textures_made == made);
    CHECK(run(3) && eyes(1) && textures_made == made);
    for (int i = 0; i < 3; i++) {  // half width off and on with everything else running
      ini("mode = sbs\nray_tracing = 1\nframe_gen = 1\nhalf_width = 0\n", "");
      CHECK(run(1) && eyes(1));  // this one still in the old size: the switch comes after its present
      CHECK(run(3) && eyes(1, true) && calls.back().out[0] == uint32_t(W));
      ini(all, "");
      CHECK(run(1) && eyes(1, true) && run(3) && eyes(1) && !ui_faults);
    }
    // 3x, 4x and dynamic with the rays: the scene once per pair whatever the factor, one count for both eyes.
    for (uint32_t n : {2u, 3u, 1u}) {
      set_fg(n, 0);
      CHECK(run(3) && eyes(n) && sl_now == n + 1);
    }
    set_fg(6, 0);
    for (auto [rate, factor] : {std::pair{60.f, 4u}, {80.f, 3u}, {120.f, 2u}, {55.f, 4u}}) {
      sl_rate = rate;
      CHECK(run(3) && eyes(5, false, 3) && sl_now == factor);
    }
    ini("mode = sbs\nray_tracing = 1\nframe_gen = 1\nhalf_width = 0\n", "");  // the width changes in dynamic mode
    CHECK(run(4) && eyes(5, true, 3));
    ini(all, "");
    CHECK(run(4) && eyes(5, false, 3) && !sl_apart && !sl_alone);
    set_fg(1, 0);
    CHECK(run(2) && eyes(1));
    ini("mode = off\nray_tracing = 1\nframe_gen = 1\nhalf_width = 1\n", "");
    frame(w), calls.clear(), frame(w);
    CHECK(calls.size() == 1 && screen.size() == 1 && calls[0].out[0] == uint32_t(W) && sl[1].mode == 1 && sl[1].part[2] == 0 && sl[2].mode == 0 && sl[2].flags == 0);
    CHECK(sl[1].pictures[0]->w == uint32_t(W));
    ini(all, "");
    frame(w), frame(w);
    CHECK(run(4) && eyes(1));
    // As lab/fg-pt switches it: the game's settings live, from the ones at launch, with half width on.
    ini(all, "renderer = fg0,render960x540\n");
    frame(w), frame(w), frame(w);
    CHECK(run(4) && calls.size() == 8 && halves(6, 7) && sl[1].tagged != at<const void*>(0x5cd49e0) && calls[7].out[0] == W / 2 && calls[7].in[0] == 480);
    ini(all, "renderer = fg1,render960x540\n");
    frame(w), frame(w), frame(w);
    CHECK(run(4) && eyes(1) && calls[7].in[0] == 480 && calls[7].in[1] == 540);
    sl_refuses = 2;  // Streamline takes one viewport only: the game's own picture at full width, rays and all
    frame(w), frame(w), calls.clear(), frame(w);
    CHECK(calls.size() == 1 && screen.size() == 1 && calls[0].out[0] == uint32_t(W) && read_log().find("Streamline refused it for two eyes") != std::string::npos);
    sl_refuses = 0;
    if (getenv("SHOW")) puts(read_log().c_str());
    puts(fails ? "FAILED" : "PASSED");
    return fails != 0;
  }
  if (how == "other-pair") base[0x353e040 + 5] ^= 1;  // one of the pair's functions isn't ours to hook
  write_ini(how == "other-pair" ? "[stereo]\nmode = sbs\n" : "[stereo]\nmode = off\n[trace]\nenabled = 0\n");
  CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
  Sleep(1500);
  if (how == "other-pair") {
    base[0x353e040 + 5] ^= 1;
    const Opt w = make_options(true, true);
    frame(w), frame(w);
    CHECK(calls.size() == 2 && screen.size() == 1 && screen[0].at == kFull);
    puts(fails ? "FAILED" : "PASSED");
    return fails != 0;
  }
  CHECK(!patched() && last_tag() == "never" && read_log().find("hyprland") == std::string::npos);  // off: nothing touched
  CHECK(last_layout() == "mono");
  if (how == "other-bytes") {
    write_ini("[stereo]\nmode = left\n[trace]\nenabled = 1\n");
    Sleep(1200);
    CHECK(!patched());
    return fails != 0;
  }
  const Opt world = make_options(true, true), copy = world;
  frame(world);
  CHECK(renders == 1 && ends == 1 && presents == 1 && seen_ptr == world.b);

  write_ini("[stereo]\nmode = left\n[trace]\nenabled = 1\ninterval_ms = 1000\n");
  Sleep(1200);
  if (how == "other-build") {
    CHECK(!patched());
    return fails != 0;
  }
  CHECK(patched());
  frame(world);
  CHECK(renders == 2 && ends == 2 && presents == 2);
  CHECK(seen_ptr != world.b && memcmp(&world, &copy, sizeof world) == 0);
  CHECK(fabs(field(seen, 0xb0) - (100 - 0.0325)) < 1e-12);                      // position x
  CHECK(fabs(field(seen, 0xc8 + 8 * 8) - (-0.0325 * 0.9 / 4)) < 1e-12);         // the off-axis term
  CHECK(seen.b[8] == 1 && seen.b[9] == 1);
  frames(world, 1500);

  write_ini("[stereo]\nmode = right\nseparation = 50\nconvergence = 0\n[trace]\nenabled = 1\ninterval_ms = 1000\n");
  Sleep(600);
  frame(world);
  CHECK(fabs(field(seen, 0xb0) - 100.05) < 1e-12 && field(seen, 0xc8 + 8 * 8) == 0);
  frame(make_options(false, true));  // no world: the game's own options
  CHECK(fabs(field(seen, 0xb0) - 100) < 1e-12);
  Opt bad = world;
  bad.b[0x10 + 0x68] ^= 0x55, bad.b[0x10 + 0x6f] = 0x7f;  // a broken pose
  frame(bad);
  CHECK(seen_ptr == bad.b);
  frames(world, 1500);

  test_pair(world);

  // Lens flares: 0 in both eyes, 1 only in the left eye's view, 2 only in the right one's; 3 hidden from the left eye, 4 from
  // the right one.
  write_ini("[stereo]\nmode = off\n"), Sleep(600), frame(world);
  sbs('e');
  frame(world);
  calls.clear();
  flares_in[0] = {0, 1, 3, 4}, flares_in[1] = {0, 2, 3, 4};
  hidden[0][3] = hidden[1][4] = true;
  polled_early = 0;
  for (int i = 0; i < 24; i++) frame(world);
  CHECK(calls.size() == 48 && light[0].size() == 48 && light[1].size() == 24 && light[2].size() == 24);
  bool same = true, steady = true;
  for (int k : {0, 3, 4})
    for (size_t i = 0; i < 48; i += 2) same &= light[k][i] == light[k][i + 1], steady &= i < 24 || light[k][i] == 1;
  CHECK(same && steady && light[1][23] == 1 && light[2][23] == 1);
  CHECK(polled_early == 0);
  for (int n : query_draws) CHECK(n == 24);
  CHECK(flares[0].index() == flares[1].index());  // one step per update, as in 2D
  hidden[1][3] = true;  // now from both
  light[3].clear();
  for (int i = 0; i < 12; i++) frame(world);
  CHECK(light[3][22] == 0 && light[3][23] == 0 && light[0].back() == 1);
  // Shapes the update queued are drawn by both eyes, one render's own by that render; the clean-up runs once for each.
  frame(world);
  calls.clear();
  shape_frees = shape_frees_run = 0;
  for (size_t at : {0x68, 0x88, 0x98, 0xa8}) shapes(at) = 2;
  shapes(0x78) = 2, shape_frees = 2;
  frame(world), frame(world);
  CHECK(calls[0].shapes == 3 && calls[1].shapes == 3 && calls[2].shapes == 1 && calls[3].shapes == 1);
  CHECK(shapes() == 0 && shapes(0x68) == 0 && shape_frees == 6 && shape_frees_run == 6);
  test_closeup();

  write_ini("[stereo]\nmode = off\n[trace]\nenabled = 0\n");
  Sleep(600);
  calls.clear();
  frame(world);
  CHECK(calls.size() == 1 && screen.size() == 1 && screen[0].at == kFull);
  frame(world);
  CHECK(!calls[1].cut);
  CHECK(seen_ptr == world.b);  // off again: a pass-through
  puts(fails ? "FAILED" : "PASSED");
  return fails != 0;
}
