#pragma once
// The Hiss' flames (src/flames.cpp) on a real Direct3D 12 device: the graph's commands in the engine's layout, with a small fluid behind them.
// Included by fake_game.cpp after fake_hall.h, whose device and copies it uses; the case "flames".
// The fluid is done here on numbers, a picture read back and written again at every step; that it never does the same twice is what makes two of them
// drift apart. The mod's own part, a move of textures on the engine's command list, is Direct3D's.

// Four bands of the picture, each with a flame that stands over something at this depth. In the last one a box, near, is in front of something far.
constexpr int kBands = 4, kBandRows = 8;  // rows of the depth; the colour has twice as many, and twice the columns
constexpr double kBandZ[kBands] = {100, 2, 1, 50}, kBoxZ = 1.2;
constexpr uint32_t kFlameColour = 0x50, kFlameDepth = 0x51;  // the engine's numbers for the formats, made up
enum { kC0 = 1, kC1, kZ0, kZ1, kSpeed, kPress, kElse, kPicture, kPictureDepth, kFlameEntries };
enum { kSeed = 3, kClear, kPressure, kSpeedStep, kSimulate, kDepthStep, kCompose, kResize, kReader, kLate };  // in `commands`

struct Flame {
  std::vector<float> rgba;  // 4 a pixel
  std::vector<uint32_t> z;
  uint32_t w = 0, h = 0;  // of the depth
  double at[kBands], box;  // where the eye's camera has those things, 0..1
  const float* pixel(uint32_t x, uint32_t y) const { return &rgba[4 * (size_t(y) * 2 * w + x)]; }
};
static struct {
  uint8_t table[0x200], entries[kFlameEntries][0x1c0];
  uint32_t handles[kFlameEntries];
  uint32_t w = 0;  // the picture's width they are for
  std::vector<Flame> shown;               // what each render laid over its picture
  std::map<int, int> ran;                 // how often a command ran in this update
  int taken = 0, given = 0, again = 0, faults = 0;
  uint32_t random = 1;
  const Flame* camera = nullptr;
  uint8_t list[0x1000];                   // the engine's command list
  void* list_at = list;
} flames;

static float to_float(uint16_t h) {
  const int e = h >> 10 & 31, m = h & 1023;
  const float v = e ? std::ldexp(float(m | 1024), e - 25) : std::ldexp(float(m), -24);
  return h >> 15 ? -v : v;
}
static uint16_t to_half(float v) {  // 0 to 1 here
  if (v < 1e-6f) return 0;
  int e;
  const float m = std::frexp(v, &e);  // m * 2^e, m in [1/2, 1)
  e += 14;
  if (e <= 0) return uint16_t(std::lround(std::ldexp(v, 24)));
  return uint16_t((e << 10) + std::lround((m * 2 - 1) * 1024));
}
static std::vector<uint8_t> flame_copy(UiTexture* t, const std::vector<uint8_t>* write) {  // all of it, rows without gaps
  ID3D12Resource* r = hall_d3d(t);
  flames.faults += at_of<uint32_t>((void*)t->d3d, 0x38) != kState;
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT f;
  ID3D12Resource* b = hiss_buffer(r->GetDesc(), &f, write != nullptr);
  const size_t row = size_t(f.Footprint.Width) * (t->format == kFlameColour ? 8 : 4);
  std::vector<uint8_t> out(row * f.Footprint.Height);
  uint8_t* map = nullptr;
  b->Map(0, nullptr, (void**)&map);
  if (write)
    for (UINT y = 0; y < f.Footprint.Height; y++) memcpy(map + y * f.Footprint.RowPitch, write->data() + y * row, row);
  hiss_copy(r, b, f, write != nullptr);
  if (!write)
    for (UINT y = 0; y < f.Footprint.Height; y++) memcpy(out.data() + y * row, map + y * f.Footprint.RowPitch, row);
  b->Unmap(0, nullptr), b->Release();
  return out;
}
static UiTexture* flame_texture(uint32_t w, uint32_t h, uint8_t format, bool rubbish) {
  UiTexture* t = hall_texture(w, h, 1, format, format == kFlameColour ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R32_UINT);
  const std::vector<uint8_t> what(size_t(w) * h * (format == kFlameColour ? 8 : 4), rubbish ? 0x3a : 0);
  flame_copy(t, &what);
  return t;
}
static UiTexture* flames_take(const uint32_t* desc) {
  if (desc[4] != kFlameColour && desc[4] != kFlameDepth) return nullptr;
  flames.taken++;
  return flame_texture(desc[0], desc[1], uint8_t(desc[4]), true);  // a pool's texture has something else in it
}
static bool flames_give(UiTexture* t) {
  if (!flames_on || (t->format != kFlameColour && t->format != kFlameDepth)) return false;
  return flames.given++, hall_free(t), true;
}
static UiTexture*& flame_at(int i) { return at_of<UiTexture*>(flames.entries[i], 0x58); }

static void flames_make(uint32_t w) {  // the graph starts, at this width of the picture
  static uint16_t generation = 40;
  flames.w = w;
  for (int i = 1; i < kFlameEntries; i++) {
    uint8_t* e = flames.entries[i];
    const bool texture = i <= kElse;
    if (texture && flame_at(i)) hall_free(flame_at(i));
    memset(e, 0, sizeof flames.entries[i]);
    e[0x1a0] = texture ? 3 : i == kPicture ? 6 : 7, at_of<uint32_t>(e, 0x18) = 1, at_of<uint16_t>(e, 0x1b0) = ++generation;
    flames.handles[i] = uint32_t(generation) << 16 | uint32_t(i);
    const bool colour = i <= kC1;
    if (texture) flame_at(i) = flame_texture(w / (colour ? 4 : 8), kBands * kBandRows * (colour ? 2 : 1), i == kZ0 || i == kZ1 ? kFlameDepth : kFlameColour, false);
  }
  at_of<void*>(flames.table, 0x88) = flames.entries, at_of<uint32_t>(flames.table, 0x90) = kFlameEntries;
  at_of<uint32_t>(flames.table, 0x130) = 0x10008, at_of<uint32_t>(flames.table, 0x134) = 0x10009;
  at<void*>(0x61727f8) = flames.table;
}

// The graph's script: the same commands each time, with the two pictures and the two depths taking turns.
static void flames_commands() {
  struct Param {
    uint32_t name;
    uint8_t type;
    const void* value;
  };
  static Param params[16][6];
  static uint8_t draws[16][0x40];
  static uint32_t h[kFlameEntries];
  static const float number = 1;
  static int turn = 0;
  turn ^= 1;
  for (int i = 0; i < kFlameEntries; i++) h[i] = flames.handles[i];
  const uint32_t *now = &h[kC0 + turn], *before = &h[kC0 + !turn], *z = &h[kZ0 + turn], *z_before = &h[kZ0 + !turn];
  for (auto [name, kind] : {std::pair{kHallReads, 2u}, {kHallWrites, 5u}, {kHissInput, 2u}, {kHissDepth, 2u}, {kHissFade, 1u}, {kHissClip, 1u}}) at<uint32_t>(0x5cd4ab0 + 4 * name) = kind;
  auto command = [&](int i, uintptr_t vtable, std::initializer_list<uint32_t> declared) {
    memset(&commands[i], 0, sizeof commands[i]);
    at_of<void*>(commands[i].b, 0) = base + vtable;
    uint32_t n = 0;
    for (uint32_t x : declared) at_of<uint32_t>(commands[i].b, 8 + 4 * n++) = x;
    at_of<uint32_t>(commands[i].b, 0x88) = n;
    return commands[i].b;
  };
  auto dispatch = [&](int i, std::initializer_list<Param> ps) {
    uint8_t* b = command(i, 0x52065a8, {});
    uint64_t n = 0;
    for (const Param& p : ps) {
      params[i][n++] = p;
      if (p.type >= 0x0d) at_of<uint32_t>(b, 8 + 4 * at_of<uint32_t>(b, 0x88)++) = *static_cast<const uint32_t*>(p.value);
    }
    at_of<const void*>(b, 0x98) = params[i], at_of<uint64_t>(b, 0xa0) = n;
  };
  auto draw = [&](int i, uintptr_t what, uint32_t target, std::initializer_list<Param> ps) {  // declares its target only
    uint8_t* b = command(i, 0x5206438, {target});
    uint64_t n = 0;
    for (const Param& p : ps) params[i][n++] = p;
    memset(draws[i], 0, sizeof draws[i]);
    at_of<void*>(draws[i], 0) = base + what, at_of<const void*>(draws[i], 8) = params[i], at_of<uint64_t>(draws[i], 0x10) = n;
    at_of<uint32_t>(draws[i], 0x38) = 0x10009;
    at_of<void*>(b, 0x90) = draws[i], at_of<uint32_t>(b, 0x290) = target, at_of<uint32_t>(b, 0x2a0) = 1;
  };
  command(1, 0, {}), command(2, 0, {});  // what is in the other lists
  command(kResize, 0x52064d8, {*now});
  command(kClear, 0x5206458, {h[kPress]});
  dispatch(kPressure, {{kHallReads, 0x0e, &h[kSpeed]}, {kHallWrites, 0x0e, &h[kPress]}});
  draw(kSpeedStep, 0x5206698, h[kSpeed], {{kHallReads, 0x0e, &h[kPress]}, {kHissInput, 0x0e, before}});
  draw(kSimulate, 0x5206698, *now, {{kHissInput, 0x0e, before}, {kHallReads, 0x0e, &h[kSpeed]}, {kHissFade, 0x05, &number}});
  draw(kSeed, 0x5206848, *now, {{kHallReads, 0x0f, &h[kPicture]}});  // onto it: things of the world with the Hiss on them
  dispatch(kDepthStep, {{kHissDepth, 0x0e, z_before}, {kHallReads, 0x11, &h[kPictureDepth]}, {kHallReads, 0x0e, &h[kSpeed]}, {kHallWrites, 0x0e, z}});
  dispatch(kCompose, {{kHissInput, 0x0e, now}, {kHissDepth, 0x0e, z}, {kHallReads, 0x11, &h[kPictureDepth]}, {kHissClip, 0x05, &number}, {kHallWrites, 0x0f, &h[kPicture]}});
  // Only in some updates: another graph's, which needs the fluid's speed; and one that clears the picture after it was shown.
  dispatch(kReader, {{kHallReads, 0x0e, &h[kSpeed]}, {kHallWrites, 0x0e, &h[kElse]}, {kHallReads, 0x0f, &h[kPicture]}});
  command(kLate, 0x5206458, {*now});
}

static Flame flame_read(int colour, int depth) {
  Flame f;
  f.w = flame_at(depth)->w, f.h = flame_at(depth)->h;
  const auto c = flame_copy(flame_at(colour), nullptr), z = flame_copy(flame_at(depth), nullptr);
  f.rgba.resize(c.size() / 2), f.z.resize(z.size() / 4);
  for (size_t i = 0; i < f.rgba.size(); i++) f.rgba[i] = to_float(at_of<uint16_t>((void*)c.data(), 2 * i));
  memcpy(f.z.data(), z.data(), z.size());
  return f;
}
static uint32_t flame_number(double z) { return uint32_t(.05 / z * 4294967296.); }  // make_options: near is 0.05
constexpr double kFlameU[kBands] = {.3, .5, .65, .5};

// One step: what was there moves by up to half a hundredth of the width, by chance, and a little of the flame's source is added.
static void flame_step(int to, int from, const Flame& eye) {
  UiTexture* t = flame_at(to);
  const uint32_t w = t->w, h = t->h;
  const auto old = flame_copy(flame_at(from), nullptr);
  std::vector<uint8_t> out(old.size());
  for (int band = 0; band < kBands; band++) {
    flames.random = flames.random * 1664525 + 1013904223;
    const int by = int(flames.random >> 16) % 3 - 1;
    for (uint32_t y = h / kBands * uint32_t(band); y < h / kBands * uint32_t(band + 1); y++)
      for (uint32_t x = 0; x < w; x++) {
        const double u = (x + .5) / w, d = (u - eye.at[band]) * 40;
        for (int k = 0; k < 4; k++) {
          const int s = std::clamp(int(x) - by, 0, int(w) - 1);
          float v = .97f * to_float(at_of<uint16_t>((void*)old.data(), 2 * (4 * (size_t(y) * w + size_t(s)) + size_t(k)))) + .03f * float(std::exp(-d * d)) * (k == 2 ? 0 : 1);
          if (band == kBands - 1) {  // still: red is the box, green what is behind, brighter to the right
            const bool box = std::abs(u - eye.box) < .1;
            v = k == 3 ? 1 : k == 0 ? box : k == 1 && !box ? float(.2 + .6 * (u - eye.at[band])) : 0;
            if (k == 1 && !box) v = std::max(v, .01f);
          }
          if (v < 2e-4f) v = 0;
          at_of<uint16_t>(out.data(), 2 * (4 * (size_t(y) * w + x) + size_t(k))) = to_half(v);
        }
      }
  }
  flame_copy(t, &out);
}
static void flame_depth(int to, int colour, const Flame& eye) {  // where there is colour, the depth of its band; else none
  UiTexture* t = flame_at(to);
  const auto c = flame_copy(flame_at(colour), nullptr);
  std::vector<uint8_t> out(size_t(t->w) * t->h * 4);
  for (uint32_t y = 0; y < t->h; y++)
    for (uint32_t x = 0; x < t->w; x++) {
      const uint32_t band = y / kBandRows;
      const bool lit = at_of<uint16_t>((void*)c.data(), 2 * (4 * (size_t(2 * y) * 2 * t->w + 2 * x) + 3)) > 0;
      const bool box = band == kBands - 1 && std::abs((x + .5) / t->w - eye.box) < .1;
      at_of<uint32_t>(out.data(), 4 * (size_t(y) * t->w + x)) = lit ? flame_number(box ? kBoxZ : kBandZ[band]) : 0;
    }
  flame_copy(t, &out);
}

static double flame_place(const uint8_t* options, double u, double z) {  // of what the game's own camera has at u
  double m[16];
  memcpy(m, options + 0x10 + 0x1c8, sizeof m);
  const double p[4] = {100 + (u - .5) * 2 * z / .9, 2, -300 + z, 1};
  double x = 0, w = 0;
  for (int i = 0; i < 4; i++) x += p[i] * m[4 * i], w += p[i] * m[4 * i + 3];
  return .5 + x / w / 2;
}
static int flame_entry(const uint8_t* command, uint32_t name) {
  const auto* p = at_of<const uint8_t*>((void*)command, 0x98);
  for (uint64_t i = 0; i < at_of<uint64_t>((void*)command, 0xa0); i++, p += 16)
    if (at_of<uint32_t>((void*)p, 0) == name) return int(*at_of<const uint32_t*>((void*)p, 8) & 0xffff);
  return 0;
}
static void t_dispatch(void* shader, void* command, void*) {  // the command's turn: what the engine does then
  hall_run();                                                 // all that is on the list so far, the mod's part too
  flames.faults += shader != static_cast<uint8_t*>(command) + 0x90;
  const int i = int(static_cast<Command*>(command) - commands);
  flames.ran[i]++;
  if (i == kCompose) {
    Flame f = flame_read(flame_entry(static_cast<uint8_t*>(command), kHissInput), flame_entry(static_cast<uint8_t*>(command), kHissDepth));
    memcpy(f.at, flames.camera->at, sizeof f.at), f.box = flames.camera->box;
    flames.shown.push_back(std::move(f));
  } else if (i == kDepthStep) {
    const int to = flame_entry(static_cast<uint8_t*>(command), kHallWrites);
    flame_depth(to, to - kZ0 + kC0, *flames.camera);
  }
}
static void** t_list_now() { return &flames.list_at; }
static void t_list_again() { flames.again++; }

static void flames_render(const uint8_t* options, const std::vector<int>& steps) {
  Flame eye;
  for (int b = 0; b < kBands; b++) eye.at[b] = flame_place(options, kFlameU[b], kBandZ[b]);
  eye.box = flame_place(options, .5, kBoxZ);
  flames.camera = &eye;
  at_of<void*>(flames.list, 8) = hall.list;
  for (int i : steps) {
    uint8_t* c = commands[i].b;
    if (at_of<void*>(c, 0) == base + 0x52065a8) {
      reinterpret_cast<void (*)(void*, void*)>(base + 0x31a7620)(c, nullptr);
      continue;
    }
    flames.ran[i]++;
    if (i == kSimulate) {
      const int to = int(at_of<uint32_t>(c, 0x290) & 0xffff);
      flame_step(to, kC0 + kC1 - to, eye);
    }
  }
  flames.camera = nullptr;
}

static int test_flames() {
  if (!hall_device()) return puts("SKIPPED: no Direct3D 12 device"), 0;
  static struct { void* unknown[2]; ID3D12CommandQueue* q; } holder{};
  holder.q = hall.queue;
  at<void*>(0x5ed76a8) = &holder;
  auto u32 = [](size_t at) -> uint32_t& { return *reinterpret_cast<uint32_t*>(self_obj + at); };
  u32(0x654) = W, u32(0x658) = H, u32(0x65c) = W, u32(0x660) = H, u32(0x664) = 1280, u32(0x668) = 720;
  at<uint32_t>(0x6172548) = 1280, at<uint32_t>(0x617254c) = 720;
  flames_make(W);
  const std::vector<int> graph{kResize, kClear, kPressure, kSpeedStep, kSimulate, kSeed, kDepthStep, kCompose};
  queued_commands = graph;
  auto ini = [&](bool once, const char* more = "", int feedback = 2, const char* mode = "sbs") {
    char b[400];
    snprintf(b, sizeof b, "[stereo]\nmode = %s\nseparation = 50\nconvergence = 2\nmax_crossed = 0\nstage = e\nfeedback = %d\nhiss_once = %d\n%s[trace]\nenabled = 0\n",
             mode, feedback, once, more);
    write_ini(b), Sleep(600);
  };
  const Opt w = make_options(true, true);
  auto updates = [&](int n) {
    for (int i = 0; i < n; i++) {
      if (const uint32_t now = at<uint32_t>(0x6172540); now != flames.w) flames_make(now);
      flames_commands();
      flames.shown.clear(), flames.ran.clear(), frame(w);
    }
  };
  auto ran = [](int i) { return flames.ran.count(i) ? flames.ran[i] : 0; };
  auto steps = [&](int each) {  // how often the fluid's commands ran; the last one and the sizes always twice
    for (int i : {kClear, kPressure, kSpeedStep, kSimulate, kSeed, kDepthStep})
      if (ran(i) != each) return false;
    return ran(kCompose) == 2 && ran(kResize) == 2;
  };
  // The middle of a band's flame, in pixels of the picture, in one eye.
  auto middle = [](const Flame& f, int band) {
    const uint32_t y = uint32_t(band * kBandRows * 2 + kBandRows);
    double sum = 0, moment = 0;
    for (uint32_t x = 0; x < 2 * f.w; x++) sum += f.pixel(x, y)[1], moment += f.pixel(x, y)[1] * (x + .5);
    return sum > .1 ? moment / sum / (2 * f.w) : -9;
  };
  // How far the second eye's flames are from where the first one's belong for it: at most, in pixels of the picture.
  auto apart = [&](const char* name) {
    if (flames.shown.size() != 2) return 1e9;
    const Flame &a = flames.shown[0], &b = flames.shown[1];
    double most = 0;
    printf("     %-26s", name);
    for (int i = 0; i < kBands - 1; i++) {
      const double off = (middle(b, i) - middle(a, i) - (b.at[i] - a.at[i])) * W;
      printf(" %+8.2f", off);
      most = std::max(most, std::abs(off));
    }
    puts("  pixels of the picture beside the place");
    return most;
  };
  // Pixel by pixel, in brightness: what the second eye has against the first one's picture, moved. The picture's edges aside, where one eye sees more.
  auto unlike = [&] {
    const Flame &a = flames.shown[0], &b = flames.shown[1];
    double most = 0;
    for (int band = 0; band < kBands - 1; band++)
      for (uint32_t x = a.w / 20; x < 2 * a.w - a.w / 20; x++) {
        const double at = x - (b.at[band] - a.at[band]) * 2 * a.w, k = at - std::floor(at);
        const uint32_t y = uint32_t(band * kBandRows * 2 + 5), i = uint32_t(std::clamp(at, 0., 2. * a.w - 2));
        for (int c = 0; c < 4; c++) most = std::max(most, std::abs(b.pixel(x, y)[c] - (a.pixel(i, y)[c] * (1 - k) + a.pixel(i + 1, y)[c] * k)));
      }
    return most;
  };
  // The depth goes along: the band's own number wherever there is a flame, none elsewhere.
  auto depths = [&] {
    const Flame& f = flames.shown[1];
    int wrong = 0;
    for (uint32_t y = 0; y < f.h - kBandRows; y++)
      for (uint32_t x = f.w / 20; x < f.w - f.w / 20; x++) {
        const uint32_t z = f.z[size_t(y) * f.w + x];
        const bool lit = f.pixel(2 * x, 2 * y)[3] > .001 && f.pixel(2 * x + 1, 2 * y)[3] > .001;
        wrong += z ? z != flame_number(kBandZ[y / kBandRows]) : lit;
      }
    return wrong;
  };
  // The box: at its place to a texel of the depth, nothing of it elsewhere, no gap beside it, and there the colour and depth of what is behind.
  auto box = [&] {
    const Flame& f = flames.shown[1];
    int wrong = 0;
    const uint32_t y = uint32_t((kBands - 1) * kBandRows * 2 + 7);
    for (uint32_t x = f.w / 10; x < 2 * f.w - f.w / 10; x++) {
      const double from_edge = (std::abs((x + .5) / (2 * f.w) - f.box) - .1) * f.w;  // in texels of the depth
      const float* c = f.pixel(x, y);
      const uint32_t z = f.z[size_t(y / 2) * f.w + x / 2];
      wrong += c[3] < .99f || !z;
      if (std::abs(from_edge) < 1.5) continue;
      wrong += from_edge < 0 ? c[0] < .99f || z != flame_number(kBoxZ) : c[0] > .01f || z != flame_number(kBandZ[kBands - 1]);
    }
    if (wrong) printf("     %d wrong at the box\n", wrong);
    return wrong;
  };
  auto good = [&](const char* name, double most = .6) {
    const bool place = apart(name) < most;
    const double u = unlike();
    const int d = depths(), b = box();
    if (u > .03 || d) printf("     unlike %.3f, depths wrong %d\n", u, d);
    return place && u <= .03 && !d && !b;
  };
  auto textures = [&] { return flames.taken - flames.given; };

  ini(false);
  CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
  Sleep(1500);
  flames_on = true;
  updates(100);
  CHECK(steps(2) && apart("a fluid for each eye") > 8);  // the fault: they drift apart
  // Switched while the game runs, with the same flames on.
  ini(true), updates(1);
  CHECK(steps(1) && good("one for both, at once"));
  updates(100);
  CHECK(steps(1) && good("after 100 updates") && flames.again == 101);
  const int own = textures();
  CHECK(own >= 4);
  ini(false), updates(1);
  CHECK(steps(2));
  updates(2);
  CHECK(steps(2) && apart("each its own, 3 later") < 30);  // it went on from the first one's
  updates(100);
  CHECK(steps(2) && apart("and after 100") > 8);
  ini(true), updates(3);
  CHECK(steps(1) && good("one again"));
  // What another graph needs goes on for both eyes; the picture is still the first one's.
  queued_commands = graph, queued_commands.push_back(kReader), updates(3);
  CHECK(ran(kSpeedStep) == 2 && ran(kPressure) == 2 && ran(kReader) == 2 && ran(kDepthStep) == 1 && good("its speed needed elsewhere"));
  // Written after it was shown: nothing we know.
  queued_commands = graph, queued_commands.push_back(kLate), updates(3);
  CHECK(steps(2) && ran(kLate) == 2);
  queued_commands = graph, updates(3);
  CHECK(steps(1) && good("back"));
  // No flames for a while; then a new graph, as after a load.
  queued_commands = {}, updates(3);
  CHECK(flames.shown.empty());
  queued_commands = graph, updates(1);
  CHECK(steps(1) && good("they come back"));
  flames_make(W), updates(3);
  CHECK(steps(1) && good("another graph"));
  // A cut of the camera.
  at<uint8_t>(0x6172561) = 1, updates(1);
  CHECK(steps(1) && good("at a cut"));
  ini(true, "swap_eyes = 1\n"), updates(3);
  CHECK(steps(1) && flames.shown[0].at[0] > flames.shown[1].at[0] && good("eyes swapped"));
  ini(true, "swap_eyes = 0\nseparation = 0\n"), updates(3);
  CHECK(steps(1) && good("no separation") && flames.shown[0].rgba == flames.shown[1].rgba && flames.shown[0].z == flames.shown[1].z);
  // Half width: half as many columns; everything keeps its share of the picture.
  ini(true, "half_width = 1\n"), updates(8);
  CHECK(flames.w == W / 2 && steps(1) && good("half width", 1.2));
  ini(true, "half_width = 0\n"), updates(8);
  CHECK(flames.w == W && steps(1) && good("full width again"));
  // Without textures of its own the second eye can't be given anything.
  ini(true, "", 0), updates(3);
  CHECK(steps(2) && textures() == 0);
  ini(true, "", 1), updates(3);
  CHECK(steps(1) && good("feedback 1"));
  // 2D: the game's own, and everything given back.
  ini(true, "", 2, "off"), updates(3);
  CHECK(flames.shown.size() == 1 && textures() == 0);
  ini(true), updates(3);
  CHECK(steps(1) && good("3D again"));
  const std::string l = read_log();
  if (getenv("SHOW")) puts(l.c_str());
  CHECK(l.find("flames: not on this build") == std::string::npos && l.find("flames: one fluid for both eyes") != std::string::npos);
  CHECK(!hall.faults && !flames.faults && !ui_faults);
  return 0;
}
