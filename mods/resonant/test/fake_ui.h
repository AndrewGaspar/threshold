#pragma once
// The UI library and the game's backend for it, as far as the markers need them (src/markers.cpp). Included by fake_game.cpp.
// A page is a list of elements. Its paint writes vertices, indices and constants the way the library does, and the backend's
// commands put what comes out of the vertex shader's arithmetic into the texture they are bound to.
#include <d3d12.h>

struct UiElement {
  int name;
  double x, y, w, h;  // of the picture, 0..1: where its transform puts its middle
  int row = -1;       // of its transform in the constants; -1: one of its own
  bool layer = false;  // drawn into a texture of its own, which is then drawn into the page
  int cut = 0;         // cut with a rectangle that fits it tightly; neighbours with the same number share one
  bool effect = false; // drawn with a shader of the page's own, its transform in the command
  int outline = 0;     // a vector picture: 1 its vertices are written with the page's, 2 they were there before we could see them
  double up = 0;       // its middle lies that far above where its transform puts its origin
};
struct UiDrawn {
  int name;
  double x, y, w, alpha;
  const void* backdrop;
  int inside;  // a layer's content, the name in it: 0 none
  double lost;  // of its width, to the rectangle
};
static std::vector<UiElement> ui_page;
static std::map<const void*, std::vector<UiDrawn>> ui_pictures;  // by d3d texture
static std::map<int, std::array<double, 4>> ui_was;  // where the page had each name last: x0, y0, x1, y1
static bool ui_all_changed, ui_clear_all;            // the view's whole area is in what has changed; in the picture painted now
static int ui_bad;  // something the real backend would choke on
static int ui_executes, ui_whole;

struct UiResource {  // ID3D12Resource: GetDesc is all that's asked
  void** vt;
};
static D3D12_RESOURCE_DESC* t_get_desc(UiResource*, D3D12_RESOURCE_DESC* d) { return *d = {}, d->SampleDesc.Count = 1, d; }
static UiResource* ui_resource() {
  static void* vt[16];
  vt[10] = (void*)t_get_desc;
  return new UiResource{vt};
}

static constexpr uint32_t kUiVertices = 0x4000, kUiIndices = 0x1000;
struct UiBuffer {
  uint64_t address, element, bytes;
};
// Ids: 7 vertices, 8 indices, 9 outlines, 10 their instances, 11 outlines nobody maps
static UiBuffer ui_buffers[5]{{0, 0, kUiVertices}, {0, 2, kUiIndices}, {0, 0, kUiVertices}, {0, 0, kUiIndices}, {0, 0, kUiVertices}};
struct UiEntry {
  UiBuffer* buffer;
  uint64_t stride;
};
static UiEntry ui_entries[5]{{&ui_buffers[0], 0x20}, {&ui_buffers[1], 0}, {&ui_buffers[2], 0x10}, {&ui_buffers[3], 4}, {&ui_buffers[4], 0x10}};
static uint8_t ui_gpu[5][kUiVertices];
static bool ui_vertex_id(int id) { return id == 7 || (id >= 9 && id <= 11); }
static uint8_t ui_backend[0x900];
static std::map<int, std::vector<uint8_t>> ui_constants;
static const void *ui_bound, *ui_read;

static UiEntry* t_find_vertices(uint8_t* map, const int* id) { return ui_bad += map != ui_backend + 0x178 || !ui_vertex_id(*id), &ui_entries[*id - 7]; }
static UiEntry* t_find_indices(uint8_t* map, const int* id) { return ui_bad += map != ui_backend + 0x1a0 || *id != 8, &ui_entries[1]; }
static void* t_map_vertices(void*, int id) { return ui_bad += !ui_vertex_id(id), ui_gpu[id - 7]; }
static void* t_map_indices(void*, int id) { return ui_bad += id != 8, ui_gpu[1]; }
static void t_unmap(void*, int) {}
// Ids: 1 the page's texture, 2 the layer
static void t_find_target(void*, int colour, int, const void** out, const void** depth, uint8_t* view) {
  *view = colour == 1;
  if (colour != -1) *out = colour == 1 ? ui_node(1)->texture()->d3d : ui_layer->d3d;
  (void)depth;
}
static const void* t_find_texture(void*, int id) { return id == 2 ? ui_layer->d3d : ui_node(1)->texture()->d3d; }

struct UiCommands {
  const uint32_t (*list)[2];
  const uint8_t* data;
  uint32_t count, pad;
};
struct UiWrite {
  int32_t id, pad;
  const void* data;
  int32_t bytes, pad2;
};
static void t_execute(uint8_t* self, const UiCommands* buffers, uint32_t n, const UiWrite* writes, uint32_t m) {
  ui_executes++;
  for (uint32_t i = 0; i < m; i++) ui_constants[writes[i].id].assign((const uint8_t*)writes[i].data, (const uint8_t*)writes[i].data + writes[i].bytes);
  // A write goes to new memory: what is bound keeps what was in it then. Bindings outlive a call.
  static std::vector<uint8_t> vs, ps;
  static double cut[2] = {-1e9, 1e9};  // left and right of the rectangle, 0..1
  static int slots[2] = {-1, -1};       // the vertex buffers
  for (uint32_t b = 0; b < n; b++)
    for (uint32_t i = 0; i < buffers[b].count; i++) {
      const auto* p = reinterpret_cast<const uint32_t*>(buffers[b].data + buffers[b].list[i][1]);
      switch (buffers[b].list[i][0]) {
        case 1: vs = ui_constants[int(p[2])]; break;
        case 2: ps = ui_constants[int(p[2])]; break;
        case 4: slots[0] = int(p[0]); break;
        case 0x13:
          for (uint32_t k = 0; k < p[1]; k++) slots[p[0] + k] = int(p[2 + k]);
          break;
        case 8: {
          const void* depth = nullptr;
          uint8_t view;
          reinterpret_cast<void (*)(void*, int, int, const void**, const void**, uint8_t*)>(base + 0x3532350)(self, int(p[0]), -1, &ui_bound, &depth, &view);
          cut[0] = -1e9, cut[1] = 1e9;
          break;
        }
        case 9:  // the page's own texture: what has changed. Something of an element that reaches past its place stays behind.
          std::erase_if(ui_pictures[ui_bound], [&](const UiDrawn& d) {
            const auto w = ui_was.find(d.name);
            return ui_clear_all || p[0] != 1 || w == ui_was.end() || (d.x - d.w / 2 > w->second[0] - 1e-6 && d.x + d.w / 2 < w->second[2] + 1e-6);
          });
          break;
        case 10: {
          float f[5];
          memcpy(f, p, sizeof f);
          const double width = at_of<uint32_t>((void*)ui_bound, 0);
          cut[0] = p[0] & 1 ? int(f[1]) / width : -1e9, cut[1] = p[0] & 1 ? int(f[1] + f[3]) / width : 1e9;
          break;
        }
        case 0xe: ui_read = reinterpret_cast<const void* (*)(void*, int)>(base + 0x35342e0)(self, int(p[2])); break;
        case 0x12:  // outlines: a transform and a look for each instance
          if (slots[0] < 9 || slots[1] != 10) { ui_bad++; break; }
          for (uint32_t n_ = p[4]; n_ < p[4] + p[3]; n_++) {
            const uint8_t* who = ui_gpu[3] + 4 * n_;
            const uint32_t row = (who[1] & 15u) << 8 | who[0], look = uint32_t(who[2]) << 4 | who[1] >> 4;
            if (vs.size() < (row + 4) * 16 || ps.size() < (look + 2) * 16) { ui_bad++; continue; }
            float r[4][4], l[4], v[4]{};
            memcpy(r, &vs[row * 16], 64), memcpy(l, &ps[(look + 1) * 16], 16);
            double lo = 1e9, hi = -1e9, y = 0;
            for (uint32_t k = p[1]; k < p[1] + p[0]; k++) {
              uint16_t index;
              memcpy(&index, ui_gpu[1] + 2 * k, 2), memcpy(v, ui_gpu[slots[0] - 7] + 0x10 * (p[2] + index), 16);
              const double x = v[0] * r[0][0] + v[1] * r[0][1] + r[0][3];
              lo = std::min(lo, x), hi = std::max(hi, x), y += (v[0] * r[1][0] + v[1] * r[1][1] + r[1][3]) / p[0];
            }
            ui_pictures[ui_bound].push_back({int(v[2]), (lo + hi) / 2, y, hi - lo, l[3], at_of<void*>(self, 0x858), 0, std::max(0.0, cut[0] - lo) + std::max(0.0, hi - cut[1])});
          }
          break;
        case 6: case 7:
          if (slots[0] != 7) { ui_bad++; break; }
          if (buffers[b].list[i][0] == 7 && strcmp(at_of<const char*>((void*)p, 0xd0), "a ring")) ui_bad++;
          for (uint32_t k = p[1]; k < p[1] + p[0]; k += 6) {
            double lo = 1e9, hi = -1e9, y = 0;
            float name = 0, alpha = 0;
            for (uint32_t j = 0; j < 6; j++) {
              uint16_t index;
              memcpy(&index, ui_gpu[1] + 2 * (k + j), 2);
              const uint8_t* v = ui_gpu[0] + 0x20 * (p[2] + index);
              float pos[3], uv[4];
              memcpy(pos, v, 12), memcpy(uv, v + 16, 16);
              const uint32_t row = (v[13] & 15u) << 8 | v[12], look = uint32_t(v[14]) << 4 | v[13] >> 4;
              float r[4][4], l[4];
              if (buffers[b].list[i][0] == 7) memcpy(r, p + 0x20, 64), l[3] = 1;
              else if (vs.size() < (row + 4) * 16 || ps.size() < (look + 2) * 16) { ui_bad++; continue; }
              else memcpy(r, &vs[row * 16], 64), memcpy(l, &ps[(look + 1) * 16], 16);
              auto at_row = [&](int q) { return pos[0] * r[q][0] + pos[1] * r[q][1] + r[q][3]; };
              const double x = at_row(0) / at_row(3);
              lo = std::min(lo, x), hi = std::max(hi, x), y += at_row(1) / at_row(3) / 6;
              name = uv[0], alpha = l[3];
            }
            const auto& read = ui_pictures[ui_read];
            ui_pictures[ui_bound].push_back({int(name), (lo + hi) / 2, y, hi - lo, alpha, at_of<void*>(self, 0x858), name >= 100 && !read.empty() ? read[0].name : 0,
                                             std::max(0.0, cut[0] - lo) + std::max(0.0, hi - cut[1])});
          }
          break;
        default: break;
      }
    }
}

// One paint of the page's view, in the order the library does it. `shared` constants: row 0 is the plain transform.
static void ui_paint_page() {
  auto map = [](uintptr_t f, int id) { return reinterpret_cast<uint8_t* (*)(void*, int)>(base + f)(ui_backend, id); };
  uint8_t *v = map(0x352f2d0, 7), *x = map(0x352f540, 8), *outlines = map(0x352f2d0, 9), *instances = map(0x352f2d0, 10);
  std::vector<float> transforms, looks;
  std::vector<std::vector<uint32_t>> data;
  std::vector<std::pair<uint32_t, std::vector<uint32_t>>> list;
  auto transform = [&](double ox, double oy, double sx, double sy) {
    for (float f : {float(sx), 0.f, 0.f, float(ox), 0.f, float(sy), 0.f, float(oy), 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f}) transforms.push_back(f);
    return uint32_t(transforms.size() / 4 - 4);
  };
  transform(0, 0, 1, 1);
  uint32_t vertices = 0, indices = 0, points = 0, pictures = 0;
  auto quad = [&](int name, double x0, double y0, double x1, double y1, uint32_t row, bool effect = false) {
    const uint32_t look = uint32_t(looks.size() / 4);
    uint32_t type = name >= 100 ? 3 : 0;
    float first[4]{};
    memcpy(first, &type, 4), looks.insert(looks.end(), first, first + 4), looks.insert(looks.end(), {1, 1, 1, 1});
    for (int k = 0; k < 4; k++) {
      const float pos[3] = {float(k & 1 ? x1 : x0), float(k & 2 ? y1 : y0), 0}, uv[4] = {float(name), 0, 0, 0};
      const uint8_t inst[4] = {uint8_t(row), uint8_t(row >> 8 | (look & 15) << 4), uint8_t(look >> 4), uint8_t(type)};
      memcpy(v + vertices * 0x20, pos, 12), memcpy(v + vertices * 0x20 + 12, inst, 4), memcpy(v + vertices * 0x20 + 16, uv, 16);
      vertices++;
    }
    for (uint16_t k : {0, 1, 2, 2, 1, 3}) memcpy(x + 2 * indices++, &k, 2);
    if (!effect) return void(list.push_back({6, {6, indices - 6, vertices - 4}}));
    std::vector<uint32_t> a(0x3a);
    static const char* const ring = "a ring";
    a[0] = 6, a[1] = indices - 6, a[2] = vertices - 4;
    memcpy(&a[0x20], &transforms[row * 4], 64), memcpy(&a[0x34], &ring, 8);
    list.push_back({7, a});
  };
  auto outline = [&](const UiElement& e, uint32_t row) {
    const uint32_t look = uint32_t(looks.size() / 4);
    looks.insert(looks.end(), {float(look), 0, 0, 0}), looks.insert(looks.end(), {1, 1, 1, 1});
    for (int k = 0; k < 4; k++) {
      const float p[4] = {float((k & 1 ? .5 : -.5) * e.w * W), float((k & 2 ? .5 : -.5) * e.h * H), float(e.name), 1};
      memcpy((e.outline == 2 ? ui_gpu[4] : outlines) + 0x10 * (points + uint32_t(k)), p, 16);
    }
    const uint8_t who[4] = {uint8_t(row), uint8_t(row >> 8 | (look & 15) << 4), uint8_t(look >> 4), 0};
    memcpy(instances + 4 * pictures, who, 4);
    for (uint16_t k : {0, 1, 2, 2, 1, 3}) memcpy(x + 2 * indices++, &k, 2);
    list.push_back({0x13, {0, 2, e.outline == 2 ? 11u : 9u, 10}});
    list.push_back({0x12, {6, indices - 6, points, 1, pictures++}}), points += 4;
    list.push_back({4, {7}});
  };
  const std::pair<uint32_t, std::vector<uint32_t>> page_target{8, {1, ~0u}}, layer_target{8, {2, ~0u}};
  for (const UiElement& e : ui_page)
    if (e.layer) list.push_back(layer_target), list.push_back({9, {2}}), quad(e.name - 100, 0, 0, 1, 1, 0);
  list.push_back(page_target), list.push_back({9, {1}}), list.push_back({0xe, {0, 1, 2}});
  auto cut = [&](bool on, double x0, double y0, double x1, double y1) {
    const float f[4] = {float(x0 * W), float(y0 * H), float((x1 - x0) * W), float((y1 - y0) * H)};
    std::vector<uint32_t> a(5);
    a[0] = 0xcccccc00 | on, memcpy(&a[1], f, sizeof f), list.push_back({10, a});
  };
  int cutting = 0;
  for (size_t i = 0; i < ui_page.size(); i++) {
    const UiElement& e = ui_page[i];
    if (e.cut != cutting && !e.cut) cut(false, 0, 0, 0, 0);
    if (e.cut != cutting && e.cut) {
      double b[4] = {1e9, 1e9, -1e9, -1e9};
      for (const UiElement& o : ui_page)
        if (o.cut == e.cut) b[0] = std::min(b[0], o.x - o.w / 2), b[1] = std::min(b[1], o.y - o.h / 2), b[2] = std::max(b[2], o.x + o.w / 2), b[3] = std::max(b[3], o.y + o.h / 2);
      cut(true, b[0], b[1], b[2], b[3]);
    }
    cutting = e.cut;
    if (e.outline) outline(e, transform(e.x, e.y, 1.0 / W, 1.0 / H));
    else if (e.row == 0) quad(e.name, e.x - e.w / 2, e.y - e.h / 2, e.x + e.w / 2, e.y + e.h / 2, 0);
    else quad(e.name, -e.w / 2 * W, (-e.h / 2 - e.up) * H, e.w / 2 * W, (e.h / 2 - e.up) * H, transform(e.x, e.y, 1.0 / W, 1.0 / H), e.effect);
  }
  reinterpret_cast<void (*)(void*, int)>(base + 0x352f300)(ui_backend, 7), reinterpret_cast<void (*)(void*, int)>(base + 0x352f300)(ui_backend, 9);
  reinterpret_cast<void (*)(void*, int)>(base + 0x352f300)(ui_backend, 10), reinterpret_cast<void (*)(void*, int)>(base + 0x352f570)(ui_backend, 8);
  list.insert(list.begin(), {{1, {0, 1, 21}}, {2, {0, 1, 22}}, {4, {7}}, {5, {8}}});
  // In two buffers, as the library cuts them where it likes.
  std::vector<uint32_t> bytes;
  std::vector<std::array<uint32_t, 2>> commands;
  for (auto& [kind, args] : list) commands.push_back({kind, uint32_t(bytes.size() * 4)}), bytes.insert(bytes.end(), args.begin(), args.end());
  const uint32_t half = uint32_t(commands.size() / 2);
  auto rows = reinterpret_cast<const uint32_t(*)[2]>(commands.data());
  const UiCommands buffers[2] = {{rows, (const uint8_t*)bytes.data(), half, 0}, {rows + half, (const uint8_t*)bytes.data(), uint32_t(commands.size()) - half, 0}};
  const UiWrite writes[2] = {{21, 0, transforms.data(), int32_t(transforms.size() * 4), 0}, {22, 0, looks.data(), int32_t(looks.size() * 4), 0}};
  reinterpret_cast<void (*)(void*, const UiCommands*, uint32_t, const UiWrite*, uint32_t)>(base + 0x3530b70)(ui_backend, buffers, 2, writes, 2);
  for (const UiElement& e : ui_page) ui_was[e.name] = {e.x - e.w / 2, e.y - e.h / 2, e.x + e.w / 2, e.y + e.h / 2};
}
static void t_paint_view(void*, uint8_t* view, int, int, char) {
  if (view == ui_nodes[1] + 0x28) ui_paint_page();
}
// The packet of the page's next picture: byte 0x97 = all of it.
static uint8_t ui_packet[0x100];
static int ui_view;
static void t_packet(void*, uint8_t** out) { memset(ui_packet, 0, sizeof ui_packet), *out = ui_packet, ui_clear_all = std::exchange(ui_all_changed, false); }
static void t_changed_all(void* view) { ui_bad += view != &ui_view, ui_all_changed = true; }
static void ui_page_step() {
  if (!ui_library) return;
  uint8_t* packet = nullptr;
  reinterpret_cast<void (*)(void*, uint8_t**)>(reinterpret_cast<uint8_t*>(GetModuleHandleW(L"cohtml.WindowsDesktop.dll")) + 0x858c)(&ui_view, &packet);
  ui_whole += packet[0x97];
}
// World to screen, as the game's: 0..1 from the top left.
static void t_project(float* out, const float* p, const uint8_t* view) {
  double m[16];
  memcpy(m, view + 0x1c8, sizeof m);
  auto c = [&](int k) { return p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k]; };
  out[0] = float(0.5 + 0.5 * c(0) / c(3)), out[1] = float(0.5 - 0.5 * c(1) / c(3));
}
static void t_aim(void*, void*, void*) {}

// The game's first bytes, what takes them back, and a jump to our body with its arguments as they came.
template <typename Put>
static void ui_code(Put put, uint8_t* ret, uint8_t* thunks) {
  auto jump = [&](uint8_t* p, std::initializer_list<const char*> parts, void* body) {
    size_t i = 0;
    for (const char* s : parts) {
      if (i++) rel32(p, ret), p += 4;  // after a call's first byte
      put(p, s);
    }
    put(p, "e9");
    rel32(p, thunk(thunks, body)), thunks += 0x20;
  };
  jump(base + 0x181eed0, {"48 8b c4 55 53 56 57 41 54 41 56 41 57 48 8d 68 b8 48 81 ec 10 01 00 00 c5 f8 29 70 b8 c5 f8 29 78 a8 "
                          "48 81 c4 10 01 00 00 41 5f 41 5e 41 5c 5f 5e 5b 5d"}, (void*)t_project);
  jump(base + 0x1f59c00, {"4c 8b dc 55 57 49 8d 6b a9 48 81 ec b8 00 00 00 49 8b 00 48 8b fa 44 8b 00 41 c1 e8 03 41 f6 c0 01 "
                          "48 81 c4 b8 00 00 00 5f 5d"}, (void*)t_aim);
  jump(base + 0x353d580, {"48 89 5c 24 10 44 89 4c 24 20 44 89 44 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8d 6c 24 e1 48 81 ec b0 00 00 00 "
                          "48 81 c4 b0 00 00 00 41 5f 41 5e 41 5d 41 5c 5f 5e 5d"}, (void*)t_paint_view);
  jump(base + 0x3530b70, {"48 8b c4 48 89 58 20 44 89 40 18 48 89 50 10 48 89 48 08 55 56 57 41 54 41 55 41 56 41 57 48 8d a8 c8 fe ff ff "
                          "41 5f 41 5e 41 5d 41 5c 5f 5e 5d"}, (void*)t_execute);
  jump(base + 0x3532350, {"44 89 44 24 18 89 54 24 10 55 53 56 57 41 55 41 56 41 57 48 8b ec 48 83 ec 30 4c 8b 7d 68 "
                          "48 83 c4 30 41 5f 41 5e 41 5d 5f 5e 5b 5d"}, (void*)t_find_target);
  jump(base + 0x35342e0, {"48 89 5c 24 18 89 54 24 10 57 48 83 ec 30 48 8b f9 4c 8d 44 24 48 48 81 c1 c8 00 00 00 "
                          "48 81 e9 c8 00 00 00 48 83 c4 30 5f"}, (void*)t_find_texture);
  // These four stand 48 bytes apart: no room to put rcx back.
  const char *map = "89 54 24 10 48 83 ec 28 48 81 c1 78 01 00 00 48 8d 54 24 38 e8", *map_i = "89 54 24 10 48 83 ec 28 48 81 c1 a0 01 00 00 48 8d 54 24 38 e8";
  jump(base + 0x352f2d0, {map, "ba 01 00 00 00 8b 54 24 38 48 83 c4 28"}, (void*)t_map_vertices);
  jump(base + 0x352f300, {map, "41 b0 01 33 d2 8b 54 24 38 48 83 c4 28"}, (void*)t_unmap);
  jump(base + 0x352f540, {map_i, "ba 01 00 00 00 8b 54 24 38 48 83 c4 28"}, (void*)t_map_indices);
  jump(base + 0x352f570, {map_i, "41 b0 01 33 d2 8b 54 24 38 48 83 c4 28"}, (void*)t_unmap);
  // rcx is gone after "mov rbx, rcx": the body gets it from there before rbx is put back.
  jump(base + 0x35399c0, {"48 89 5c 24 10 48 89 74 24 18 57 48 83 ec 50 48 8b fa 4c 8b c2 48 8d 54 24 20 48 8b d9 e8",
                          "48 8b d7 48 8b cb 48 8b 5c 24 68 48 83 c4 50 5f"}, (void*)t_find_vertices);
  jump(base + 0x3539920, {"48 89 5c 24 10 48 89 74 24 20 57 48 83 ec 30 48 8b fa 4c 8b c2 48 8d 54 24 20 48 8b d9 e8",
                          "48 8b d7 48 8b cb 48 8b 5c 24 48 48 83 c4 30 5f"}, (void*)t_find_indices);
  if (auto* library = reinterpret_cast<uint8_t*>(LoadLibraryW(L"cohtml.WindowsDesktop.dll"))) {
    uint8_t* p = library + 0x858c;
    DWORD old;
    VirtualProtect(p, 0x100, PAGE_EXECUTE_READWRITE, &old);
    put(p, "48 89 5c 24 18 55 56 57 41 54 41 55 41 56 41 57 48 8b ec 48 83 ec 70 45 33 f6 4c 8d b9 38 1e 00 00 4c 89 32 "
           "48 83 c4 70 41 5f 41 5e 41 5d 41 5c 5f 5e 5d ff 25 00 00 00 00");
    void* body = (void*)t_packet;
    memcpy(p, &body, 8);
    p = library + 0x32dc;
    VirtualProtect(p, 0x80, PAGE_EXECUTE_READWRITE, &old);
    put(p, "48 83 ec 48 8b 81 d8 01 00 00 48 8d 54 24 20 0f 57 c0 48 c7 44 24 20 00 00 00 00 0f 57 c9 c7 44 24 28 00 00 00 00 "
           "48 83 c4 48 ff 25 00 00 00 00");
    body = (void*)t_changed_all;
    memcpy(p, &body, 8);
    ui_library = true;
  }
}
