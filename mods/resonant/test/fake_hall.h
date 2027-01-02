#pragma once
// The infinite hallway (src/feedback.cpp) on a real Direct3D 12 device: an effect graph with a lasting picture that every render draws
// into its opening and then replaces by what it drew. Included by fake_game.cpp; the case "hallway".
// The drawing itself is done here on numbers, one row of the picture; the textures, the mod's copies and its shifts are Direct3D's.
#include <d3d12.h>

// The mod's own window into a texture: its d3d object is a UiTexture's, with the resource at 0x58 and the state at 0x38.
struct Hall {
  ID3D12Device* dev = nullptr;
  ID3D12CommandQueue* queue = nullptr;
  ID3D12CommandAllocator* alloc = nullptr;
  ID3D12GraphicsCommandList* list = nullptr;
  ID3D12Fence* fence = nullptr;
  uint64_t done = 0;
  uint32_t levels = 1;
  // What a render showed: its row of the picture, and the row it found in the other kept picture (no hallway: a trail's).
  struct Seen {
    std::vector<float> picture, trail;
    double lamp;  // where the lamp of the room is, 0..1
  };
  std::vector<Seen> seen;
  int taken = 0, given = 0, faults = 0;
};
static Hall hall;
enum { kHallPrev = 1, kHallTrail, kHallWorld, kHallCount };
static uint8_t hall_table[0x200], hall_entries[kHallCount][0x1c0];
static uint32_t hall_handles[kHallCount];
constexpr uint32_t kHallRows = 8, kHallFormat = 0x77, kState = 0xc0;  // read by shaders

static ID3D12Resource* hall_resource(D3D12_HEAP_TYPE heap, const D3D12_RESOURCE_DESC& d, D3D12_RESOURCE_STATES st) {
  D3D12_HEAP_PROPERTIES hp{};
  hp.Type = heap;
  ID3D12Resource* r = nullptr;
  if (FAILED(hall.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, st, nullptr, __uuidof(ID3D12Resource), (void**)&r))) hall.faults++;
  return r;
}
static bool hall_device() {
  HMODULE m = LoadLibraryW(L"d3d12.dll");
  auto create = m ? (PFN_D3D12_CREATE_DEVICE)(void*)GetProcAddress(m, "D3D12CreateDevice") : nullptr;
  if (!create || FAILED(create(nullptr, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**)&hall.dev))) return false;
  D3D12_COMMAND_QUEUE_DESC qd{};
  return SUCCEEDED(hall.dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&hall.queue)) &&
         SUCCEEDED(hall.dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), (void**)&hall.alloc)) &&
         SUCCEEDED(hall.dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, hall.alloc, nullptr, __uuidof(ID3D12GraphicsCommandList),
                                               (void**)&hall.list)) &&
         SUCCEEDED(hall.dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&hall.fence));
}
static void hall_run() {  // what is on the list, now; the mod's work is before it on the same queue
  hall.list->Close();
  ID3D12CommandList* l = hall.list;
  hall.queue->ExecuteCommandLists(1, &l);
  hall.queue->Signal(hall.fence, ++hall.done);
  for (int i = 0; hall.fence->GetCompletedValue() < hall.done && i < 5000; i++) Sleep(1);
  hall.faults += hall.fence->GetCompletedValue() < hall.done;
  hall.alloc->Reset(), hall.list->Reset(hall.alloc, nullptr);
}
static void hall_barrier(ID3D12Resource* r, uint32_t from, uint32_t to) {
  D3D12_RESOURCE_BARRIER b{};
  b.Transition = {r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATES(from), D3D12_RESOURCE_STATES(to)};
  hall.list->ResourceBarrier(1, &b);
}

static ID3D12Resource* hall_d3d(const UiTexture* t) { return at_of<ID3D12Resource*>((void*)t->d3d, 0x58); }
static UiTexture* hall_texture(uint32_t w, uint32_t h, uint32_t levels, uint8_t format = kHallFormat, DXGI_FORMAT f = DXGI_FORMAT_R32_FLOAT) {
  auto* t = new UiTexture{.w = w, .h = h, .format = format};
  D3D12_RESOURCE_DESC d{};
  d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
  d.Width = w, d.Height = h, d.DepthOrArraySize = 1, d.MipLevels = UINT16(levels), d.Format = f, d.SampleDesc.Count = 1;
  memset((uint8_t*)t->d3d + 8, 0, sizeof t->size - 8);
  at_of<ID3D12Resource*>((void*)t->d3d, 0x58) = hall_resource(D3D12_HEAP_TYPE_DEFAULT, d, D3D12_RESOURCE_STATES(kState));
  at_of<uint32_t>((void*)t->d3d, 0x38) = kState;
  return t;
}
static void hall_free(UiTexture* t) {  // when the card is done with it, as the engine does
  hall_run();
  hall_d3d(t)->Release();
  delete t;
}

static UiTexture*& hall_at(int i) { return at_of<UiTexture*>(hall_entries[i], 0x58); }
// One row in, one row out, for each level: the rows of a texture are alike, or it is a fault.
using HallRows = std::vector<std::vector<float>>;
static HallRows hall_copy(const UiTexture* t, const HallRows* write) {
  ID3D12Resource* r = hall_d3d(t);
  const D3D12_RESOURCE_DESC d = r->GetDesc();
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT f[8];
  UINT64 bytes = 0;
  hall.dev->GetCopyableFootprints(&d, 0, d.MipLevels, 0, f, nullptr, nullptr, &bytes);
  D3D12_RESOURCE_DESC bd{};
  bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  bd.Width = bytes, bd.Height = bd.DepthOrArraySize = bd.MipLevels = 1, bd.SampleDesc.Count = 1, bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  ID3D12Resource* b = hall_resource(write ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_READBACK, bd,
                                    write ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST);
  uint8_t* map = nullptr;
  b->Map(0, nullptr, (void**)&map);
  if (write)
    for (UINT i = 0; i < d.MipLevels; i++)
      for (UINT y = 0; y < f[i].Footprint.Height; y++)
        memcpy(map + f[i].Offset + y * f[i].Footprint.RowPitch, (*write)[i].data(), (*write)[i].size() * 4);
  const uint32_t state = write ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_COPY_SOURCE;
  hall_barrier(r, kState, state);
  for (UINT i = 0; i < d.MipLevels; i++) {
    D3D12_TEXTURE_COPY_LOCATION tex{}, buf{};
    tex.pResource = r, tex.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, tex.SubresourceIndex = i;
    buf.pResource = b, buf.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, buf.PlacedFootprint = f[i];
    hall.list->CopyTextureRegion(write ? &tex : &buf, 0, 0, 0, write ? &buf : &tex, nullptr);
  }
  hall_barrier(r, state, kState);
  hall_run();
  HallRows rows;
  if (!write)
    for (UINT i = 0; i < d.MipLevels; i++) {
      auto* p = reinterpret_cast<const float*>(map + f[i].Offset);
      rows.emplace_back(p, p + f[i].Footprint.Width);
      for (UINT y = 1; y < f[i].Footprint.Height; y++)
        hall.faults += memcmp(map + f[i].Offset, map + f[i].Offset + y * f[i].Footprint.RowPitch, f[i].Footprint.Width * 4) != 0;
    }
  b->Unmap(0, nullptr), b->Release();
  return rows;
}
static HallRows hall_levels(std::vector<float> row, uint32_t levels) {
  HallRows r{std::move(row)};
  while (r.size() < levels) {
    std::vector<float> half(r.back().size() / 2);
    for (size_t x = 0; x < half.size(); x++) half[x] = (r.back()[2 * x] + r.back()[2 * x + 1]) / 2;
    r.push_back(std::move(half));
  }
  return r;
}
static float hall_sample(const std::vector<float>& row, double u) {
  const double x = u * double(row.size()) - .5;
  const long i = long(std::floor(x)), n = long(row.size());
  auto texel = [&](long k) { return row[size_t(std::clamp(k, 0l, n - 1))]; };
  return float(texel(i) + (texel(i + 1) - texel(i)) * (x - double(i)));
}

// The Hiss' pattern: the game's texture (512 x 512, BC4, 8 levels of grey between two of a block), three stripes of 8 texels, each over a third of
// the height or so: at 0.3, across the left edge, at 0.7. What a render's simulation finds in it: where the stripes are.
constexpr uint32_t kHissSize = 512, kHissRows[3] = {50, 250, 450};
constexpr int kHissStripe[3] = {152, 0, 360};  // left edges, in texels: whole blocks
struct HissLook {
  const void *simulation, *seed;  // the d3d textures that the two draws were given
  std::vector<float> rows[3];
};
static std::vector<HissLook> hiss_seen;
static UiTexture* hiss_texture;
static uint8_t hiss_resource[0x190];
static const void* hiss_slot = hiss_resource;
static struct { uint32_t name; uint8_t type; const void* value; } hiss_draw[2], hiss_seed[1];
static ID3D12Resource* hiss_buffer(const D3D12_RESOURCE_DESC& d, D3D12_PLACED_SUBRESOURCE_FOOTPRINT* f, bool up) {
  D3D12_RESOURCE_DESC b{};
  hall.dev->GetCopyableFootprints(&d, 0, 1, 0, f, nullptr, nullptr, &b.Width);
  b.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER, b.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  b.Height = b.DepthOrArraySize = b.MipLevels = 1, b.SampleDesc.Count = 1;
  return hall_resource(up ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_READBACK, b, up ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST);
}
static void hiss_copy(ID3D12Resource* r, ID3D12Resource* b, const D3D12_PLACED_SUBRESOURCE_FOOTPRINT& f, bool up) {
  D3D12_TEXTURE_COPY_LOCATION tex{}, buf{};
  tex.pResource = r, tex.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  buf.pResource = b, buf.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, buf.PlacedFootprint = f;
  const uint32_t state = up ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_COPY_SOURCE;
  hall_barrier(r, kState, state);
  hall.list->CopyTextureRegion(up ? &tex : &buf, 0, 0, 0, up ? &buf : &tex, nullptr);
  hall_barrier(r, state, kState);
  hall_run();
}
static void hiss_make() {
  hiss_texture = hall_texture(kHissSize, kHissSize, 1, 33, DXGI_FORMAT_BC4_UNORM);
  at_of<uint32_t>((void*)hiss_texture->d3d, 0x2c) = 0x10;  // from a file: its state isn't kept
  at_of<uint32_t>((void*)hiss_texture->d3d, 0x38) = 0;
  at_of<const void*>(hiss_resource, 0x188) = hiss_texture->d3d;
  D3D12_PLACED_SUBRESOURCE_FOOTPRINT f;
  ID3D12Resource *r = hall_d3d(hiss_texture), *b = hiss_buffer(r->GetDesc(), &f, true);
  uint8_t* map = nullptr;
  b->Map(0, nullptr, (void**)&map);
  for (uint32_t y = 0; y < kHissSize / 4; y++)
    for (uint32_t x = 0; x < kHissSize / 4; x++) {
      const int stripe = kHissStripe[y * 4 * 3 / kHissSize];
      const bool lit = int(x * 4) >= stripe && int(x * 4) < stripe + 8;
      const uint8_t block[8] = {200, 0, uint8_t(lit ? 0 : 0x49), uint8_t(lit ? 0 : 0x92), uint8_t(lit ? 0 : 0x24), uint8_t(lit ? 0 : 0x49), uint8_t(lit ? 0 : 0x92), uint8_t(lit ? 0 : 0x24)};
      memcpy(map + y * f.Footprint.RowPitch + x * 8, block, 8);
    }
  b->Unmap(0, nullptr);
  hiss_copy(r, b, f, true);
  b->Release();
}
static void hiss_look() {
  // As the engine takes a texture given by pointer: the parameter's value, what it points to, the d3d texture in that.
  auto given = [](const auto& p) { return at_of<const void*>(const_cast<void*>(*static_cast<void* const*>(p.value)), 0x188); };
  HissLook l{given(hiss_draw[0]), given(hiss_seed[0]), {}};
  if (l.simulation != hiss_texture->d3d) {
    ID3D12Resource* r = at_of<ID3D12Resource*>(const_cast<void*>(l.simulation), 0x58);
    hall.faults += at_of<uint32_t>(const_cast<void*>(l.simulation), 0x38) != kState;  // or the shader couldn't read it
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT f;
    ID3D12Resource* b = hiss_buffer(r->GetDesc(), &f, false);
    hiss_copy(r, b, f, false);
    uint8_t* map = nullptr;
    b->Map(0, nullptr, (void**)&map);
    for (int i : {0, 1, 2}) {
      const uint8_t* row = map + kHissRows[i] * f.Footprint.RowPitch;
      l.rows[i].assign(row, row + f.Footprint.Width);
    }
    b->Unmap(0, nullptr), b->Release();
  }
  hiss_seen.push_back(std::move(l));
}
// The middle of a row's stripe, on the circle: 0..1.
static double hiss_place(const std::vector<float>& row) {
  constexpr double kTurn = 6.283185307179586;
  double c = 0, s = 0;
  for (size_t x = 0; x < row.size(); x++) {
    const double a = kTurn * (double(x) + .5) / double(row.size());
    c += row[x] * std::cos(a), s += row[x] * std::sin(a);
  }
  const double u = std::atan2(s, c) / kTurn;
  return u < 0 ? u + 1 : u;
}

// The graph's part of a render: the room with a lamp 100 m away, seen by the camera it was given; the opening shows the kept picture at half its
// size around the middle; then the picture is kept. The trail's is only looked at and replaced.
static double hall_lamp(const uint8_t* options) {
  double m[16];
  memcpy(m, options + 0x10 + 0x1c8, sizeof m);
  const double p[4] = {100 - .7 * 100 / .9, 2, -200, 1};
  double x = 0, w = 0;
  for (int i = 0; i < 4; i++) x += p[i] * m[4 * i], w += p[i] * m[4 * i + 3];
  return .5 + x / w / 2;
}
static void hall_render(const uint8_t* options) {
  const HallRows kept = hall_copy(hall_at(kHallPrev), nullptr);
  const size_t n = kept[0].size();
  Hall::Seen s{std::vector<float>(n), hall_copy(hall_at(kHallTrail), nullptr)[0], hall_lamp(options)};
  for (size_t x = 0; x < n; x++) {
    const double u = (double(x) + .5) / double(n), from = 2 * (u - .5) + .5, d = (u - s.lamp) * double(W) / 12;
    s.picture[x] = float(std::exp(-d * d));
    if (from >= 0 && from <= 1) s.picture[x] = hall_sample(kept[kept.size() > 1 ? 1 : 0], from);  // half the size: the second level, if there is one
  }
  const HallRows now = hall_levels(s.picture, hall.levels);
  hall_copy(hall_at(kHallPrev), &now), hall_copy(hall_at(kHallTrail), &now);
  hall.seen.push_back(std::move(s));
  hiss_look();
}

// The middle of what is bright within `reach` of a place, in 0..1; -1 if nothing is.
static double hall_place(const std::vector<float>& row, double middle, double reach) {
  double sum = 0, moment = 0;
  for (size_t x = 0; x < row.size(); x++) {
    const double u = (double(x) + .5) / double(row.size());
    if (std::abs(u - middle) < reach) sum += row[x], moment += row[x] * u;
  }
  return sum > .01 ? moment / sum : -1;
}

// The engine's side: names, the description of an entry's texture, and the pool for textures of this format.
constexpr uint32_t kHallDistance = 20, kHallReads = 21, kHallWrites = 22, kHissMask = 23, kHissFade = 24, kHissClip = 25, kHissInput = 26, kHissDepth = 27;
static void* t_name_id(uint32_t* out, const void* name) {
  struct { const char* p; uint64_t n; } s;
  memcpy(&s, name, sizeof s);
  const std::string n(s.p, s.n);
  static const std::map<std::string, uint32_t> known{
      {"g_fFeedbackDistance", kHallDistance}, {"g_tHissMask", kHissMask}, {"g_fHissCameraFadeScale", kHissFade},
      {"g_fHissNearClipStart", kHissClip},    {"g_tInputTexture", kHissInput}, {"g_tDepthTexture", kHissDepth}};
  *out = known.count(n) ? known.at(n) : 0;
  return out;
}
static void* t_pool_desc(uint32_t* out, const void* e) {
  const UiTexture* t = at_of<UiTexture*>((void*)e, 0x58);
  const uint32_t d[11] = {t->w, t->h, 1, hall.levels, t->format, 1, 0, 0, 0, 0, ~0u};
  return memcpy(out, d, sizeof d);
}
static int hiss_taken = 0;
static UiTexture* flames_take(const uint32_t* desc);  // fake_flames.h
static bool flames_give(UiTexture* t);
static UiTexture* hall_take(const uint32_t* desc) {
  if (UiTexture* t = flames_take(desc)) return t;
  if (desc[4] == 4) return hiss_taken++, hall_texture(desc[0], desc[1], desc[3], 4, DXGI_FORMAT_R8_UNORM);
  hall.taken++;
  UiTexture* t = hall_texture(desc[0], desc[1], desc[3]);
  const HallRows rubbish = hall_levels(std::vector<float>(desc[0], 9.f), desc[3]);  // a pool's texture has something else in it
  hall_copy(t, &rubbish);
  return t;
}
static bool hall_give(UiTexture* t) {
  if (flames_give(t)) return true;
  if (!hall.dev || (t->format != kHallFormat && t->format != 4)) return false;
  if (t->format == 4) return hiss_taken--, hall_free(t), true;
  return hall.given++, hall_free(t), true;
}

static void hall_commands();
// The graph's textures at this size; again when the size changes, as a restart of the graph does it.
static void hall_make(uint32_t w) {
  static uint16_t generation = 7;
  for (int i : {kHallPrev, kHallTrail, kHallWorld}) {
    if (hall_at(i)) hall_free(hall_at(i));
    generation++;
    memset(hall_entries[i], 0, sizeof hall_entries[i]);
    hall_entries[i][0x1a0] = 3, at_of<uint32_t>(hall_entries[i], 0x18) = 1, at_of<uint16_t>(hall_entries[i], 0x1b0) = generation;
    hall_at(i) = hall_texture(w, kHallRows, hall.levels);
    const HallRows black = hall_levels(std::vector<float>(w), hall.levels);
    hall_copy(hall_at(i), &black);
    hall_handles[i] = uint32_t(generation) << 16 | uint32_t(i);
  }
  hall_commands();
}
static void hall_commands() {
  struct Param {
    uint32_t name;
    uint8_t type;
    const void* value;
  };
  static const float number = 30;
  static const uint32_t view = 0x10009;
  static Param draw[2], keep[2], world[1], trail[1];
  static uint8_t sub[0x40];
  at_of<void*>(hall_table, 0x88) = hall_entries, at_of<uint32_t>(hall_table, 0x90) = kHallCount;
  at_of<uint32_t>(hall_table, 0x130) = 0x10008, at_of<uint32_t>(hall_table, 0x134) = view;
  at<void*>(0x61727f8) = hall_table;
  at<uint32_t>(0x5cd4ab0 + 4 * kHallReads) = 2, at<uint32_t>(0x5cd4ab0 + 4 * kHallWrites) = 5, at<uint32_t>(0x5cd4ab0 + 4 * kHallDistance) = 1;
  auto command = [&](int i, uintptr_t vtable, size_t where, const Param* p, uint64_t n) {
    memset(&commands[i], 0, sizeof commands[i]);
    at_of<void*>(commands[i].b, 0) = base + vtable;
    if (p) at_of<const void*>(commands[i].b, where) = p, at_of<uint64_t>(commands[i].b, where + 8) = n;
    return commands[i].b;
  };
  command(2, 0, 0, nullptr, 0);  // the particle command, in the other list
  // The surface in the opening; the copy of the engine's picture into the kept one.
  draw[0] = {kHallReads, 0x0e, &hall_handles[kHallPrev]}, draw[1] = {kHallDistance, 0x05, &number};
  command(3, 0x5206948, 0x110, draw, 2);
  static const uint32_t engine = 0x20005;
  keep[0] = {kHallReads, 0x0f, &engine}, keep[1] = {kHallWrites, 0x0e, &hall_handles[kHallPrev]};
  command(4, 0x52065a8, 0x98, keep, 2);
  // Something of the world, from numbers: one for both eyes stays right.
  world[0] = {kHallWrites, 0x0e, &hall_handles[kHallWorld]};
  command(5, 0x52065a8, 0x98, world, 1);
  // A trail: things drawn into a kept picture with the eye's camera.
  uint8_t* b = command(6, 0x5206438, 0, nullptr, 0);
  trail[0] = {kHallReads, 0x05, &number};
  at_of<const void*>(sub, 8) = trail, at_of<uint64_t>(sub, 0x10) = 1, at_of<uint32_t>(sub, 0x38) = view;
  at_of<void*>(b, 0x90) = sub, at_of<uint32_t>(b, 0x290) = hall_handles[kHallTrail], at_of<uint32_t>(b, 0x2a0) = 1;
  // The Hiss' simulation and, in the same command, a draw that seeds it: both have the pattern, by pointer.
  static uint8_t draws[2][0x40];
  b = command(7, 0x5206438, 0, nullptr, 0);
  hiss_draw[0] = {kHissMask, 0x0c, &hiss_slot}, hiss_draw[1] = {kHissFade, 0x05, &number}, hiss_seed[0] = {kHissMask, 0x0c, &hiss_slot};
  at_of<const void*>(draws[0], 8) = hiss_draw, at_of<uint64_t>(draws[0], 0x10) = 2;
  at_of<const void*>(draws[1], 8) = hiss_seed, at_of<uint64_t>(draws[1], 0x10) = 1;
  at_of<void*>(b, 0x90) = draws[0], at_of<void*>(b, 0x98) = draws[1], at_of<uint32_t>(b, 0x2a0) = 2;
}

static int test_hallway() {
  if (!hall_device()) return puts("SKIPPED: no Direct3D 12 device"), 0;
  static struct { void* unknown[2]; ID3D12CommandQueue* q; } holder{};
  holder.q = hall.queue;
  at<void*>(0x5ed76a8) = &holder;
  auto u32 = [](size_t at) -> uint32_t& { return *reinterpret_cast<uint32_t*>(self_obj + at); };
  u32(0x654) = W, u32(0x658) = H, u32(0x65c) = W, u32(0x660) = H, u32(0x664) = 1280, u32(0x668) = 720;
  at<uint32_t>(0x6172548) = 1280, at<uint32_t>(0x617254c) = 720;
  hall_make(W);
  hiss_make();
  queued_commands = {3, 4, 5, 6, 7};
  // Where infinitely far things are, right of the game's place in the right eye's picture, in widths: separation 50 is 50 mm to each side.
  const double away = .9 * .05 / 2 / 2;
  auto ini = [&](int feedback, const char* more = "", const char* mode = "sbs") {
    char b[400];
    snprintf(b, sizeof b, "[stereo]\nmode = %s\nseparation = 50\nconvergence = 2\nmax_crossed = 0\nstage = e\nfeedback = %d\n%s[trace]\nenabled = 0\n", mode, feedback, more);
    write_ini(b), Sleep(600);
  };
  const Opt w = make_options(true, true);
  uint32_t width = W;
  auto updates = [&](int n) {
    for (int i = 0; i < n; i++) {
      if (const uint32_t now = at<uint32_t>(0x6172540); now != width) hall_make(width = now);  // the graph starts again at another size
      hall.seen.clear(), hiss_seen.clear(), frame(w);
    }
  };
  // The lamp in the room and in four copies, in both eyes, against the rule, to `most` pixels of W. A copy shows what the eye itself (or in
  // `other` the other one) had, at half the size around its own infinitely far point (or around the middle).
  auto places = [&](const char* name, bool other, double pull, double sign = 1, double most = 1.1) {
    if (hall.seen.size() != 2) return false;
    double want[2] = {hall.seen[0].lamp, hall.seen[1].lamp};
    bool ok = std::abs((want[0] - want[1]) + sign * 2 * away * (1 - 2 / 100.)) * W < .01;  // the room itself: behind the screen
    printf("     %-22s", name);
    for (int copy = 0; copy < 5; copy++) {
      double next[2], found[2];
      for (int i : {0, 1}) next[i] = .5 + (want[other ? !i : i] - .5 + (i ? 1 : -1) * sign * pull) / 2;
      for (int i : {0, 1}) {
        found[i] = hall_place(hall.seen[i].picture, want[i], std::abs(next[i] - want[i]) * .45);
        ok &= std::abs(found[i] - want[i]) * W < most;
      }
      printf(" %+7.2f (%+.2f)", (found[0] - found[1]) * W, (want[0] - want[1]) * W);
      want[0] = next[0], want[1] = next[1];
    }
    puts("  left less right (expected)");
    return ok;
  };
  // Whether the trail's picture was the same eye's: +1 yes, -1 the other's.
  auto trail = [&] {
    int own = 0;
    for (int i : {0, 1}) {
      const double x = hall_place(hall.seen[i].trail, .15, .08);
      own += std::abs(x - hall.seen[i].lamp) < .3 / W ? 1 : std::abs(x - hall.seen[!i].lamp) < .3 / W ? -1 : 0;
    }
    return own / 2;
  };
  auto alike = [&] {  // but for the middle, where the oldest copies are
    float most = 0;
    const auto &a = hall.seen[0].picture, &b = hall.seen[1].picture;
    for (size_t x = 0; x < a.size(); x++)
      if (std::abs(double(x) / double(a.size()) - .5) > .02) most = std::max(most, std::abs(a[x] - b[x]));
    return most < 1e-4f;
  };
  auto textures = [&] { return hall.taken - hall.given; };

  ini(0);
  CHECK(LoadLibraryW(L"dxgi.dll") != nullptr);
  Sleep(1500);
  hall_on = true;
  updates(12);
  CHECK(places("0", true, 0) && trail() == -1 && textures() == 0);  // the fault: each eye finds the other's
  // Toggled live, each way.
  ini(1), updates(1);
  CHECK(textures() == 2);  // made after the present; not the world's one
  updates(1);
  CHECK(trail() == 0);  // both start from the second eye's: right for one
  updates(1);
  CHECK(trail() == 1);
  updates(10);
  CHECK(places("1", false, 0) && trail() == 1 && textures() == 2);
  ini(2), updates(12);
  CHECK(places("2", false, away) && trail() == 1 && textures() == 2);  // the trail isn't moved
  ini(1), updates(12);
  CHECK(places("1 again", false, 0));
  ini(0), updates(1);
  CHECK(textures() == 0);
  updates(11);
  CHECK(places("0 again", true, 0) && trail() == -1);
  ini(2), updates(12);
  CHECK(places("2, straight from 0", false, away));
  ini(2, "swap_eyes = 1\n"), updates(12);
  CHECK(places("2, eyes swapped", false, away, -1) && trail() == 1);
  ini(1, "swap_eyes = 1\n"), updates(12);
  CHECK(places("1, eyes swapped", false, 0, -1));
  ini(2, "swap_eyes = 0\nseparation = 0\n"), updates(12);
  CHECK(places("2, no separation", false, 0, 0) && alike());
  // Half width: the graph's textures are made anew, half as wide, and offsets are the same share of the picture. Texels are 2 of W wide.
  for (int mode : {0, 1, 2}) {
    ini(mode, "half_width = 1\n"), updates(14);
    CHECK(width == W / 2 && hall.seen[0].picture.size() == W / 2 && textures() == (mode ? 2 : 0));
    CHECK(places(mode == 0 ? "0, half width" : mode == 1 ? "1, half width" : "2, half width", !mode, mode == 2 ? away : 0, 1, 2.1));
  }
  ini(2, "half_width = 0\n"), updates(14);
  CHECK(width == W && places("2, full width again", false, away) && textures() == 2);
  // A kept picture with smaller copies of itself: they move too.
  hall.levels = 3, hall_make(W), updates(12);
  CHECK(places("2, with levels", false, away) && textures() == 2);
  // The hallway goes out of sight: nothing is moved, the textures stay for the graph.
  queued_commands = {5}, updates(3);
  queued_commands = {3, 4, 5, 6, 7}, updates(12);
  CHECK(places("2, back in sight", false, away));
  // The Hiss' pattern. Off: the game's own for both. Else each eye's is moved by what has that distance, and only the simulation's.
  auto untouched = [&] {
    for (const HissLook& l : hiss_seen)
      if (l.simulation != hiss_texture->d3d || l.seed != hiss_texture->d3d) return false;
    return !hiss_seen.empty() && hiss_draw[0].value == &hiss_slot && hiss_seed[0].value == &hiss_slot;
  };
  auto moved = [&](const char* name, double by) {
    bool ok = hiss_seen.size() == 2 && hiss_draw[0].value == &hiss_slot && hiss_taken == 2;  // after the update, the game's own again
    printf("     hiss: %-16s", name);
    for (size_t e = 0; ok && e < 2; e++) {
      ok = hiss_seen[e].seed == hiss_texture->d3d && hiss_seen[e].simulation != hiss_texture->d3d;
      for (int i = 0; ok && i < 3; i++) {
        double off = hiss_place(hiss_seen[e].rows[i]) - (kHissStripe[i] + 4.) / kHissSize - (e ? by : -by);
        off -= std::round(off);
        printf(" %+.3f", off * 1024);
        if (std::abs(off) * 1024 > .3) ok = false;
      }
    }
    puts("  texels of 1024 beside the expected place");
    return ok;
  };
  CHECK(untouched() && hiss_taken == 0);
  ini(2, "[debug]\nhiss_mask = 1000000\n"), updates(12);
  CHECK(moved("far away", away) && places("2, with the Hiss", false, away));
  ini(2, "[debug]\nhiss_mask = 4\n"), updates(12);
  CHECK(moved("4 m", away / 2));
  ini(1, "[debug]\nhiss_mask = 2\n"), updates(12);
  CHECK(moved("on the screen", 0));
  ini(1, "swap_eyes = 1\n[debug]\nhiss_mask = 4\n"), updates(12);
  CHECK(moved("eyes swapped", -away / 2));
  ini(0, "swap_eyes = 0\n[debug]\nhiss_mask = 4\n"), updates(12);
  CHECK(untouched() && hiss_taken == 0);  // needs an own simulation per eye
  ini(2, "[debug]\nhiss_mask = 4\n"), updates(12);
  CHECK(moved("4 m again", away / 2));
  ini(2, "[debug]\nhiss_mask = 0\n"), updates(12);
  CHECK(untouched() && hiss_taken == 0);
  // 2D: the game's own, and everything given back.
  ini(2, "", "off"), updates(3);
  CHECK(hall.seen.size() == 1 && textures() == 0);
  const std::string l = read_log();
  if (getenv("SHOW")) puts(l.c_str());
  CHECK(l.find("feedback: not on this build") == std::string::npos && count_of(l, "is one per eye now") == hall.taken);
  CHECK(!hall.faults && !ui_faults);
  return 0;
}
