#pragma once
// The game's world as far as moving the player needs it (src/nav.cpp): one player and some jump points in chunks, the jump system
// with its wait for streaming, and fast travel. The bytes are the game's first ones, continued by ours. Included by fake_game.cpp.
struct NavPlace {
  float q[4], p[4];
};
struct NavPoint {
  uint8_t b[0x28];
};
static NavPlace nav_player{{0, 0, 0, 1}, {1, 2, 3, 1}};
static NavPlace nav_nobody{};
static NavPoint nav_points[2][2];
static NavPlace nav_point_at[2][2];
static const char nav_long[] = "/city/a_place_with_a_long_name/jp_far_away";
static uint8_t nav_pending[0xa0], nav_fixed[0x40];
static std::string nav_name;
static int nav_jumps, nav_waits, nav_stop_seen, nav_ignored;
static volatile bool nav_streaming;
static uint8_t nav_request[0x20];
static uint64_t nav_entries[3][3] = {{0x1111, 7, 0}, {0xabcdef0123456789, 8, 0}, {0x3333, 9, 0}};  // the last one has no data
static uint8_t nav_database[0x60], nav_meta[2][0x28];
static uint64_t nav_travelled;

static void nav_text(uint8_t* s, const char* text) {  // inline up to 20 characters here, else a pointer
  const uint32_t n = uint32_t(strlen(text)), head = n <= 20 ? 3u << 24 | 3 : 3u << 24 | 100;
  memcpy(s, &head, 4), memcpy(s + 4, &n, 4);
  if (n <= 20) memcpy(s + 8, text, n);
  else memcpy(s + 8, &text, 8);
}

struct NavOut {  // of the first-chunk functions
  void* world;
  uint64_t iter[7];
  void* chunk;
  uint64_t count, index;
  uint64_t valid;
  void* column[8];
};
struct NavNext {
  uint64_t iter[7];
  void* chunk;
  uint64_t count;
  void* column[8];
};
static int nav_world;
// The player is in the second chunk, the first is empty. iter[0] counts chunks here, iter[6] says whether there are more.
static void t_players(NavOut* o) {
  *o = {};
  o->world = &nav_world, o->iter[0] = 0, o->iter[6] = 1, o->chunk = &nav_world, o->valid = 1;
}
static void t_players_next(NavNext* o, void* world, uint64_t* iter) {
  *o = {};
  if (world != &nav_world || iter[0]) return;
  o->iter[0] = 1, o->chunk = &nav_world, o->count = 1;
  o->column[0] = nav_ignored ? &nav_ignored : nullptr;
  o->column[4] = &nav_player;
  for (int i : {1, 2, 3, 5, 6, 7}) o->column[i] = &nav_nobody;
}
static void t_points(NavOut* o) {
  *o = {};
  o->world = &nav_world, o->iter[6] = 1, o->chunk = &nav_world, o->count = 2, o->valid = 1;
  o->column[0] = nav_points[0], o->column[1] = nav_point_at[0];
}
static void t_points_next(NavNext* o, void*, uint64_t* iter) {
  *o = {};
  if (iter[0]) return;
  o->iter[0] = 1, o->chunk = &nav_world, o->count = 2;
  o->column[0] = nav_points[1], o->column[1] = nav_point_at[1];
}
struct NavText {
  const char* at;
  size_t size;
};
static void t_jump_name(NavText* name, uint8_t* pending, uint8_t* fixed, uint8_t) {
  nav_name.assign(name->at, name->size);
  pending[0x50] = 0, pending[0x70] = 1;
  if (!pending[0x89]) fixed[0x18] |= 1, pending[0x89] = 1, pending[0x84] = 2;
}
static void t_jump_place(const NavPlace* at, uint8_t* pending) {
  memcpy(pending, at, 32), pending[0x50] = 1, pending[0x70] = 1;
}
static void t_apply_jump(uint8_t* pending, void*, uint8_t*, uint8_t* fixed) {
  if (pending[0x89]) {
    if (pending[0x84]) pending[0x84]--;
    else if (!nav_streaming) fixed[0x18] &= ~1, pending[0x89] = 0;
    nav_waits++;
  }
  if (!pending[0x70] || nav_ignored) return;
  if (pending[0x50] == 1) memcpy(&nav_player, pending, 32);
  else {
    bool found = false;
    for (int c = 0; c < 2; c++)
      for (int i = 0; i < 2; i++) {
        const char* text = c == 1 && i == 1 ? nav_long : c == 1 ? "Gap_Entry" : i ? "Hall" : "Hall_Box";
        if (nav_name == text) nav_player = nav_point_at[c][i], found = true;
      }
    if (!found) return;  // the game tries again every update
  }
  pending[0x70] = 0, nav_jumps++, nav_stop_seen += fixed[0x18] & 1;
}
static void t_travel(uint8_t* request, uint8_t*, void*) { memcpy(&nav_travelled, request, 8); }
static void* t_travel_entry(uint64_t id, uint8_t* database) {
  if (database != nav_database) return nullptr;
  for (auto& e : nav_entries)
    if (e[0] == id) return e;
  return nullptr;
}
static int nav_zones;
static void* t_travel_data(uint64_t id, uint64_t zone, void* zones) {
  for (int i = 0; i < 2; i++)
    if (nav_entries[i][0] == id && nav_entries[i][1] == zone && zones == &nav_zones) return nav_meta[i];
  return nullptr;
}

static void nav_code() {
  uint8_t* scratch = base + 0x2080000;  // past the one of build_code
  *scratch = 0xc3;
  int n = 1;
  uint8_t* p = nullptr;
  auto put = [&](const char* h) {
    auto v = hex(h);
    memcpy(p, v.data(), v.size());
    p += v.size();
  };
  auto call = [&](void* body) {
    *p++ = 0xe8, rel32(p, thunk(scratch + 0x20 * n++, body)), p += 4;
  };
  auto skip = [&](uint8_t* at) { rel32(at, scratch); };  // a call of the game's own that does nothing here

  p = base + 0x1ae99f0;
  put("48 8b c4 48 89 58 10 4c 89 40 18 48 89 48 08 55 56 57 41 54 41 55 41 56 41 57 48 8d a8 68 fd ff ff 48 81 ec 60 03 00 00 "
      "c5 f8 29 70 b8 4c 8b c0");  // mov r8, rax: where the caller's stack was
  call((void*)t_apply_jump);
  put("48 8b 9c 24 a8 03 00 00 c5 f8 28 b4 24 50 03 00 00 48 81 c4 60 03 00 00 41 5f 41 5e 41 5d 41 5c 5f 5e 5d c3");

  p = base + 0x1ae9580;
  put("4c 8b dc 49 89 5b 10 49 89 6b 18 49 89 73 20 57 48 81 ec a0 00 00 00 41 0f b6 d9 49 8b e8 48 8b f2 8b fb d1 ef 40 80 e7 01");
  call((void*)t_jump_name);
  put("4c 8d 9c 24 a0 00 00 00 49 8b 5b 18 49 8b 6b 20 49 8b 73 28 49 8b e3 5f c3");

  p = base + 0x1ae9520;
  put("48 81 ec 98 00 00 00 48 8b c2 c5 fc 10 01 c5 fc 11 44 24 20 c6 44 24 70 01 c6 84 24 80 00 00 00 01 c5 f8 77");
  call((void*)t_jump_place);
  put("48 81 c4 98 00 00 00 c3");

  p = base + 0x1aee810;
  put("48 89 5c 24 10 57 48 81 ec 80 00 00 00 48 8b 19 4c 8d 44 24 20 c5 f8 10 41 08 c5 fb 10 49 18 48 8b fa 48 8d 4c 24 40 "
      "48 83 c3 08 48 8b d3 48 8b cf");
  call((void*)t_players);
  put("48 8b 9c 24 98 00 00 00 48 81 c4 80 00 00 00 5f c3");

  p = base + 0x1aeeca0;
  put("40 53 56 57 48 81 ec a0 00 00 00 48 8b d9 49 8b f8 49 8d 48 08 48 8b f2 e8 00 00 00 00 48 8b cf e8 00 00 00 00 "
      "48 83 7f 30 00 75 45");
  skip(base + 0x1aeeca0 + 25), skip(base + 0x1aeeca0 + 33);
  uint8_t* more = p + 0x45;
  for (int i = 0; i < 2; i++, p = more) {
    put("48 8b cb 48 8b d6 4c 8b c7");
    call((void*)t_players_next);
    put("48 8b c3 48 81 c4 a0 00 00 00 5f 5e 5b c3");
  }

  p = base + 0x1aeea80;
  put("48 89 5c 24 08 57 48 81 ec 80 00 00 00 48 8b 39 4c 8d 44 24 20 c5 f8 10 41 08 c5 fb 10 49 18 48 8b da 48 8d 4c 24 40 "
      "48 83 c7 08 48 8b d7 48 8b cb");
  call((void*)t_points);
  put("48 8b c3 48 8b 9c 24 90 00 00 00 48 81 c4 80 00 00 00 5f c3");

  p = base + 0x1aef010;
  put("48 89 5c 24 18 48 89 6c 24 20 57 48 83 ec 40 48 8b d9 49 8b f8 49 8d 48 08 48 8b ea e8 00 00 00 00 48 8b cf e8 00 00 00 00 "
      "48 83 7f 30 00 48 8b cb 48 8b d5 4c 8b c7");
  skip(base + 0x1aef010 + 29), skip(base + 0x1aef010 + 37);
  call((void*)t_points_next);
  put("48 8b c3 48 8b 5c 24 60 48 8b 6c 24 68 48 83 c4 40 5f c3");

  p = base + 0x267b9d0;
  put("48 89 5c 24 10 48 89 74 24 18 55 57 41 56 48 8d 6c 24 f0 48 81 ec 10 01 00 00 4d 8b f1 49 8b f8 48 8b f1 c6 41 18 00 "
      "80 79 08 00 0f 84 00 00 00 00");
  uint8_t* none = p - 4;
  put("c6 46 08 00 48 8b ce 4c 8b c7");
  call((void*)t_travel);
  rel32(none, p);
  put("4c 8d 9c 24 10 01 00 00 49 8b 5b 28 49 8b 73 30 49 8b e3 41 5e 5f 5d c3");

  p = base + 0x275e780;
  put("48 89 5c 24 10 48 89 4c 24 08 57 48 83 ec 30 49 ba b3 01 00 00 00 01 00 00 44 0f b6 c9 48 8b fa 48 b8 25 23 22 84 e4 9c f2 cb "
      "4c 33 c8");
  call((void*)t_travel_entry);
  put("48 8b 5c 24 48 48 83 c4 30 5f c3");

  p = base + 0x1e187f0;
  put("48 89 5c 24 08 48 89 74 24 18 48 89 54 24 10 57 48 83 ec 30 48 8b d9 44 0f b6 ca 49 8b f0 48 b8 25 23 22 84 e4 9c f2 cb 4c 33 c8 "
      "49 b8 b3 01 00 00 00 01 00 00 4c 8b c6");
  call((void*)t_travel_data);
  put("48 8b 5c 24 40 48 8b 74 24 50 48 83 c4 30 5f c3");
}

static HANDLE nav_stop;
static DWORD WINAPI nav_game(void*) {  // the updates, on a thread of the game's
  uint32_t kind = 5;
  struct {
    uint32_t kind;
    uint8_t on;
    uint64_t second, count;
  } streaming{5, 0, 0, 1};
  void* state = &streaming;
  uint64_t query[4]{};
  while (WaitForSingleObject(nav_stop, 5) == WAIT_TIMEOUT) {
    streaming.on = nav_streaming;
    game(0x1ae99f0, nav_pending, (void*)nullptr, (void*)nullptr, nav_fixed, &kind, &state, (void*)nullptr, query, query, query, query);
    game(0x267b9d0, nav_request, nav_database, (void*)&nav_zones, (void*)nullptr, query, query, query, query, query, query);
  }
  return 0;
}

static std::wstring nav_dir;
static std::string nav_ask(const char* verb, std::vector<std::string> args) {
  static int id = 0;
  std::string body = "{\"id\":\"" + std::to_string(++id) + "\",\"verb\":\"" + verb + "\",\"args\":[";
  for (size_t i = 0; i < args.size(); i++) body += (i ? ",\"" : "\"") + args[i] + "\"";
  body += "]}";
  const std::wstring name = std::to_wstring(id) + L".json", in = nav_dir + L"\\req\\" + name, out = nav_dir + L"\\rsp\\" + name;
  HANDLE h = CreateFileW((in + L".tmp").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  DWORD n;
  WriteFile(h, body.data(), DWORD(body.size()), &n, nullptr);
  CloseHandle(h);
  MoveFileW((in + L".tmp").c_str(), in.c_str());
  for (int i = 0; i < 400; i++) {
    Sleep(25);
    h = CreateFileW(out.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) continue;
    std::string s(65536, 0);
    ReadFile(h, s.data(), DWORD(s.size()), &n, nullptr);
    CloseHandle(h);
    s.resize(n);
    printf("     %s: %s\n", verb, s.c_str());
    return s;
  }
  return "no answer";
}

static int test_nav(bool lab) {
  build_code(), nav_code();
  nav_text(nav_points[0][0].b + 0xc, "Hall_Box"), nav_text(nav_points[0][1].b + 0xc, "Hall");
  nav_text(nav_points[1][0].b + 0xc, "Gap_Entry"), nav_text(nav_points[1][1].b + 0xc, nav_long);
  nav_points[0][1].b[8] = 1;
  for (int i = 0; i < 4; i++) nav_point_at[i / 2][i % 2] = {{0, 1, 0, 0}, {100.f * float(i + 1), 0, 5, 1}};  // turned by 180 degrees
  void* entries = nav_entries;
  memcpy(nav_database + 0x10, &entries, 8), nav_database[0x18] = 3;
  nav_text(nav_meta[0] + 8, "jp_office"), nav_text(nav_meta[1] + 8, nav_long);
  uint8_t before[16];
  memcpy(before, base + 0x1ae99f0, 16);
  auto patched = [&] { return memcmp(before, base + 0x1ae99f0, 16) != 0; };
  write_ini("[stereo]\nmode = off\n[trace]\nenabled = 0\n");
  if (lab) {
    wchar_t cwd[MAX_PATH];
    GetCurrentDirectoryW(MAX_PATH, cwd);
    nav_dir = std::wstring(cwd) + L"\\lab-nav";
    CreateDirectoryW(nav_dir.c_str(), nullptr);
    SetEnvironmentVariableW(L"QUIVER_LAB", nav_dir.c_str());
  } else {
    SetEnvironmentVariableW(L"QUIVER_LAB", nullptr);
  }
  CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
  Sleep(1500);
  CHECK(patched() == lab);
  if (!lab) {  // a player's game: not a byte changed, not a word in the log
    CHECK(read_log().find("nav") == std::string::npos);
    puts(fails ? "FAILED" : "PASSED");
    return fails != 0;
  }
  auto has = [](const std::string& s, const char* part) { return s.find(part) != std::string::npos; };
  CHECK(has(nav_ask("where", {}), "no player"));
  nav_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  HANDLE t = CreateThread(nullptr, 0, nav_game, nullptr, 0, nullptr);
  Sleep(200);
  std::string s = nav_ask("where", {});
  CHECK(has(s, "\"x\":1.000,\"y\":2.000,\"z\":3.000,\"facing\":0.000") && has(s, "\"camera\":null") && has(s, "\"jumping\":false"));
  write_ini("[stereo]\nmode = off\n[trace]\nenabled = 1\n");  // the camera comes with the frames
  Sleep(600);
  Opt view = make_options(true, true);
  frame(view);
  CHECK(has(nav_ask("where", {}), "\"camera\":{\"x\":100.000,\"y\":2.000,\"z\":-300.000,\"yaw\":0.000,\"pitch\":0.000}"));
  const double turned[9] = {0, 0, -1, -0.5, 0.8660254037844386, 0, 0.8660254037844386, 0.5, 0};  // to +X, 30 degrees up
  memcpy(view.b + 0x10 + 0x68, turned, sizeof turned);
  frame(view);
  CHECK(has(nav_ask("where", {}), "\"yaw\":90.000,\"pitch\":30.000}"));
  CHECK(has(nav_ask("teleport", {"10", "20", "-30.5", "90"}), "\"ok\":true"));
  CHECK(nav_player.p[0] == 10 && nav_player.p[1] == 20 && nav_player.p[2] == -30.5f && nav_player.p[3] == 1);
  CHECK(nav_jumps == 1 && nav_stop_seen == 1 && nav_waits >= 3 && !(nav_fixed[0x18] & 1));  // one jump, with updates stopped
  CHECK(has(nav_ask("where", {}), "\"facing\":90.000"));
  CHECK(has(nav_ask("teleport", {"back"}), "\"ok\":true") && nav_player.p[0] == 1 && nav_player.q[3] == 1);
  CHECK(has(nav_ask("teleport", {"5", "x", "7"}), "\"ok\":false") && has(nav_ask("teleport", {"5"}), "\"ok\":false") && nav_jumps == 2);
  CHECK(has(nav_ask("teleport", {"4", "5", "6"}), "\"facing\":0.000") && nav_player.q[3] == 1);  // no yaw: as it was
  s = nav_ask("jump", {"list"});
  CHECK(has(s, "\"Hall_Box\"") && has(s, "\"Gap_Entry\"") && has(s, nav_long) && has(s, "\"default\":true") && has(s, "\"x\":400.000"));
  s = nav_ask("jump", {"list", "gap"});
  CHECK(has(s, "Gap_Entry") && !has(s, "Hall"));
  CHECK(has(nav_ask("jump", {"hall"}), "\"ok\":true") && nav_player.p[0] == 200);  // the whole name, not the first with it
  CHECK(has(nav_ask("jump", {"a"}), "4 of the 4") && has(nav_ask("jump", {"nowhere"}), "0 of the 4"));
  CHECK(has(nav_ask("jump", {"far_away"}), "\"ok\":true") && nav_player.p[0] == 400);
  CHECK(has(nav_ask("teleport", {"301", "0", "5", "via=gap_entry"}), "\"ok\":true") && nav_player.p[0] == 301);
  nav_streaming = true;  // the answer waits for it
  HANDLE off = CreateThread(nullptr, 0, [](void*) -> DWORD { return Sleep(1500), nav_streaming = false, 0; }, nullptr, 0, nullptr);
  const ULONGLONG from = GetTickCount64();
  CHECK(has(nav_ask("teleport", {"1", "1", "1"}), "\"ok\":true") && GetTickCount64() - from > 1300 && !(nav_fixed[0x18] & 1));
  WaitForSingleObject(off, INFINITE);
  nav_ignored = 1;
  Sleep(50);
  CHECK(has(nav_ask("teleport", {"2", "2", "2"}), "ignore jumps") && !nav_pending[0x70]);
  nav_ignored = 0;
  nav_streaming = true, nav_pending[0x89] = 1;  // the game's own jump
  Sleep(50);
  CHECK(has(nav_ask("teleport", {"2", "2", "2"}), "going on") && has(nav_ask("where", {}), "\"jumping\":true"));
  nav_streaming = false;
  Sleep(50);
  s = nav_ask("travel", {"list"});
  CHECK(has(s, "\"0000000000001111\",\"jump_point\":\"jp_office\"") && has(s, "abcdef0123456789") && has(s, nav_long) && !nav_travelled);
  CHECK(has(nav_ask("travel", {"abcdef0123456789"}), "\"ok\":true") && nav_travelled == 0xabcdef0123456789 && !nav_request[8]);
  CHECK(has(nav_ask("travel", {"0000000000003333"}), "nowhere") && has(nav_ask("travel", {"12"}), "no travel point"));
  SetEvent(nav_stop);
  WaitForSingleObject(t, INFINITE);
  puts(fails ? "FAILED" : "PASSED");
  return fails != 0;
}
