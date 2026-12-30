// Occlusion culling as the engine does it (feasibility.md section 19), for src/culling.cpp. Part of fake_game.cpp. The shaders'
// arithmetic on numbers: where a point is looked up in the depth picture comes from the view's constant block, by
// (x * m00 / z, y * m11 / z); where it really is, from the camera the render was given.
static bool cull_on;
static uint8_t cull_view[0x900];      // rend::View: f32 matrices at +0x494 and +0x514, "block made" at +0x848
static float cull_block[2][4][4];     // its constant block: world to view, view to clip
static float cull_constants[2][4][4]; // and the same constants one by one, for whoever takes them that way
static int cull_blocks;               // how often the block was made
static uint64_t cull_last;            // the update of the last cull of meshes
struct Looked {
  bool tested;    // the second render of an update never tests
  double off;     // furthest that a point was looked up beside its place, in the picture's half widths
  double depth;   // and in distance, as a share
};
static std::vector<Looked> looked[2];  // meshes, particles
static const uint8_t* cull_options;

static void cull_make_block(uint8_t* v) {
  if (v[0x848]) return;
  memcpy(cull_block[0], v + 0x494, 64), memcpy(cull_block[1], v + 0x514, 64), v[0x848] = 1, cull_blocks++;
}
static void t_view_constants(uint8_t* v) { memcpy(cull_constants[0], v + 0x494, 64), memcpy(cull_constants[1], v + 0x514, 64); }
static double cull_view_differs(const float (&m)[2][4][4]) {  // from the render's own camera
  double d = 0;
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++) {
      double w = j == 3 ? i == 3 : *reinterpret_cast<const double*>(cull_options + 0x10 + 0x08 + 8 * (3 * i + j));
      d = std::max({d, fabs(m[0][i][j] - w), fabs(m[1][i][j] - *reinterpret_cast<const double*>(cull_options + 0x10 + 0xc8 + 8 * (4 * i + j)))});
    }
  return d;
}
static Looked look_up() {
  Looked l{true, 0, 0};
  const auto* c = reinterpret_cast<const double*>(cull_options + 0x10 + 0x1c8);
  for (double at : {1.5, 2.0, 8.0, 60.0})
    for (double side : {-0.4, 0.0, 0.3}) {
      const double p[4] = {100 + side * at, 2 + 0.2 * at, -300 + at, 1};
      double v[3]{}, q[4]{};
      for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++) q[j] += p[i] * c[4 * i + j], v[std::min(j, 2)] += j < 3 ? p[i] * cull_block[0][i][j] : 0;
      l.off = std::max({l.off, fabs(v[0] * cull_block[1][0][0] / v[2] - q[0] / q[3]), fabs(v[1] * cull_block[1][1][1] / v[2] - q[1] / q[3])});
      l.depth = std::max(l.depth, fabs(v[2] / q[3] - 1));
    }
  return l;
}
static void t_cull_meshes(void*, uint8_t* view) {
  if (!cull_on) return;
  cull_make_block(view);
  Looked l = look_up();
  const uint64_t now = at<uint64_t>(0x6172590);
  l.tested = reinterpret_cast<bool (*)()>(base + 0x31259e7)() && cull_last + 1 == now;
  cull_last = now;
  looked[0].push_back(l);
}
static void t_cull_particles(void*, uint8_t, uint8_t* view) {
  if (!cull_on) return;
  t_view_constants(view);
  cull_make_block(view);
  looked[1].push_back(look_up());
}
static double cull_left_block, cull_left_constants;  // what the passes after them find, against the render's camera

static void cull_render(const uint8_t* o) {
  cull_options = o;
  const auto* d = reinterpret_cast<const double*>(o + 0x10);
  auto* w = reinterpret_cast<float*>(cull_view + 0x494);
  auto* c = reinterpret_cast<float*>(cull_view + 0x514);
  for (int i = 0; i < 4; i++)
    for (int j = 0; j < 4; j++) w[4 * i + j] = j == 3 ? i == 3 : float(d[1 + 3 * i + j]), c[4 * i + j] = float(d[25 + 4 * i + j]);
  cull_view[0x848] = 0;
  t_view_constants(cull_view);
  cull_make_block(cull_view);  // earlier passes use it
  game(0x3127750, (void*)self_obj, (void*)cull_view, (void*)nullptr, (void*)nullptr, uint64_t(1));
  game(0x309eb00, (void*)self_obj, uint8_t(0), (void*)cull_view, (void*)nullptr, (void*)nullptr);
  cull_make_block(cull_view);
  cull_left_block = std::max(cull_left_block, cull_view_differs(cull_block));
  cull_left_constants = std::max(cull_left_constants, cull_view_differs(cull_constants));
}

static void cull_code(uint8_t* scratch, uint8_t* ret) {
  auto put = [](uint8_t*& p, const char* h) {
    auto v = hex(h);
    memcpy(p, v.data(), v.size());
    p += v.size();
  };
  auto call = [&](uint8_t*& p, uint8_t* to) { put(p, "e8"), rel32(p, to), p += 4; };
  uint8_t* p = base + 0x3127750;
  put(p, "4c 89 4c 24 20 4c 89 44 24 18 48 89 54 24 10 48 89 4c 24 08 53 55 56 57 41 54 41 55 41 56 41 57 48 83 ec 68 4d 8b e8 4c 8b e2 "
         "4c 8b b4 24 d0 00 00 00");
  call(p, thunk(scratch, (void*)t_cull_meshes));
  put(p, "48 83 c4 68 41 5f 41 5e 41 5d 41 5c 5f 5e 5d 5b c3");
  p = base + 0x309eb00;
  put(p, "4c 89 4c 24 20 4c 89 44 24 18 48 89 4c 24 08 55 53 56 57 41 54 41 55 41 56 41 57 48 8d ac 24 88 ee ff ff b8 78 12 00 00");
  call(p, ret);  // the stack probe
  put(p, "48 2b e0");
  call(p, thunk(scratch + 0x20, (void*)t_cull_particles));
  put(p, "48 81 c4 78 12 00 00 41 5f 41 5e 41 5d 41 5c 5f 5e 5b 5d c3");
  p = base + 0x2f28f00;
  put(p, "48 89 5c 24 10 48 89 74 24 18 48 89 7c 24 20 41 56 48 83 ec 60 c5 f8 29 74 24 50 c5 78 29 44 24 40 48 8b f9");
  call(p, thunk(scratch + 0x40, (void*)t_view_constants));
  put(p, "c5 f8 28 74 24 50 c5 78 28 44 24 40 48 83 c4 60 41 5e 48 8b 5c 24 10 48 8b 74 24 18 48 8b 7c 24 20 c3");
  p = base + 0x31259e7, put(p, "80 3d 22 34 00 03 00 74 04 b0 01 eb 02 32 c0 c3");
  p = base + 0x2f2a17c, put(p, "48 8b f9 4c 8b 81 40 08 00 00 45 33 f6 4c 8d 3d 30 e8 11 02 4d 85 c0 74 12 44 38 b1 48 08 00 00");
  p = base + 0x2f2a333, put(p, "48 8d 97 94 04 00 00");
  p = base + 0x2f2a4d6, put(p, "48 8d 97 14 05 00 00");
  at<uint8_t>(0x6128e10) = 1;
}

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
  run("off", "culling = 1");  // 2D: the game's own, and it is right
  const int blocks = cull_blocks;
  frame(world);
  CHECK(cull_blocks == blocks + 1 && worst(0, false) < right && untouched());
  run("sbs", "culling = 0");  // the fault: beside it by the shift, and only the first eye tests
  CHECK(looked[0].size() == 12 && tested(0) == 6 && tested(1) == 0);
  CHECK(fabs(worst(0, true) - shift) < right && fabs(worst(1, false) - shift) < right && untouched());
  run("sbs", "");  // as shipped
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
  run("left", "");
  CHECK(looked[0].size() == 6 && looked[0].back().tested && worst(0, false) < right && untouched());
  run("off", "culling = 3");
  CHECK(looked[0].back().tested && untouched());
  cull_on = false;
}
