#include "flames.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <set>
#include <utility>

#include "core/config.h"
#include "core/log.h"
#include "effects.h"
#include "feedback.h"
#include "flames_shaders.h"
#include "graph.h"
#include "pair.h"

namespace aberrant {
namespace {

using namespace th;
using namespace graph;

std::atomic<bool> g_on{false};
std::atomic<uint32_t> g_pairs{0}, g_steps{0}, g_needed{0}, g_forgotten{0};
std::atomic<const char*> g_why{""};
bool g_ok = false, g_dead = false, g_said = false;  // said: that there is one for both

// A dispatch of an effect, when its turn comes: (command, the render graph's context). It sets all it needs by itself, after us.
constexpr Target kDispatch{"effect dispatch", 0x31a7620, "48 8b c1 4c 8b c2 48 8b d0 48 81 c1 90 00 00 00 e9"};
// Where this thread's command list is: a pointer to the pointer. In the engine's object: the D3D12 list, and a count of the calls on it.
constexpr Target kListNow{"this thread's command list", 0x1d9f9c0,
                          "40 53 48 83 ec 20 65 48 8b 04 25 58 00 00 00 8b 0d ?? ?? ?? ?? 48 8b 1c c8 b8 e0 e3 03 00"};
constexpr size_t kListD3d = 0x08, kListCalls = 0xc38;
// (the engine's object): its pipeline, root signatures, heaps and targets again. The engine calls this after DLSS, which records into the
// same list, as we do here.
constexpr Target kListAgain{"the command list as it was", 0x1d71ac0,
                            "48 89 5c 24 08 48 89 6c 24 10 48 89 74 24 18 57 48 81 ec 90 01 00 00 48 8b f9 48 8b 49 08 48 8b 01 ff 50 40"};
void (*o_dispatch)(void*, void*) = nullptr;

bool no(const char* text) {  // why each eye has its own, said once per change
  if (strcmp(g_why, text)) TH_LOG("flames: a fluid for each eye: %s", text);
  g_why = text, g_said = false;
  return false;
}

// --- which commands are the fluid's steps -------------------------------------------------------------------
constexpr uintptr_t kCmdResizeTexture = 0x52064d8, kCmdResizeDepth = 0x52064f8;
constexpr uintptr_t kFirstDraw = 0x5206668, kLastDraw = 0x52068d8;  // vtables of the draws in a drawing command
constexpr size_t kPassDrawsCount = 0x290;  // a command of the second list, which draws in one of the picture's passes; its draws are at kDrawsList
constexpr uint8_t kParamBuffer = 0x0d, kParamFirstNumber = 0x12;  // from the second on a shader finds it by number, to read or to write
constexpr uint32_t kShaderWrites = 5;

uintptr_t kind(const void* object) { return get<uintptr_t>(object, 0) - game_image().base; }
bool graphs_own(uint32_t handle) {
  const uint8_t* e = entry(handle);
  const uint8_t type = e ? get<uint8_t>(e, kGfxType) : 0;
  return type == kGfxBuffer || type == kGfxTexture || type == kGfxDepth;
}

// What a command needs and changes, by handle. `step`: it changes nothing but what is in `written`, all of it the graph's own.
struct Command {
  std::set<uint32_t> read, written;
  bool step = false;
};
// False: it may change something that we can't name.
bool add(const Params& ps, Command& c) {
  bool known = ps.n <= 256;
  for (const Param& p : ps) {
    const bool writes = global<uint32_t>(kParamKinds + 4 * uintptr_t(p.name)) == kShaderWrites;
    if (p.type < kParamFirstHandle || p.type > kParamLastHandle) {
      known &= !writes;
      continue;
    }
    const uint32_t h = handle_of(p);
    if (!(h & 0xffff)) continue;
    c.read.insert(h);
    if (writes || p.type == kParamBuffer) c.written.insert(h);
    known &= p.type < kParamFirstNumber;
  }
  return known;
}
bool add_draws(const uint8_t* command, size_t count_at, Command& c) {
  const uint32_t n = get<uint32_t>(command, count_at);
  if (n > kDrawsLimit) return false;
  bool known = true;
  for (uint32_t i = 0; i < n; i++) {
    const auto* d = get<const uint8_t*>(command, kDrawsList + 8 * size_t(i));
    if (!d || kind(d) < kFirstDraw || kind(d) > kLastDraw) return false;
    Command draw;  // its textures are only read, whatever it says
    known &= add(get<Params>(d, kDrawParams), draw);
    c.read.merge(draw.read);
  }
  return known;
}
Command understand(const uint8_t* command) {
  Command c;
  std::set<uint32_t> declared;
  const uint32_t n = get<uint32_t>(command, kCmdHandleCount);
  for (uint32_t i = 0; i < std::min(n, kCmdHandleLimit); i++)
    if (const uint32_t h = get<uint32_t>(command, kCmdHandles + 4 * size_t(i)); h & 0xffff) declared.insert(h);
  bool known = n < kCmdHandleLimit;
  switch (kind(command)) {
    case kCmdResizeTexture:  // a size set again changes nothing for the others
    case kCmdResizeDepth: return c;
    case kCmdDraws:
      // Its targets: {the graph's texture, the engine's, the graph's depth buffer, the engine's}.
      for (size_t at : {kDrawsTexture, kDrawsTexture + 8})
        if (const uint32_t h = get<uint32_t>(command, at); h & 0xffff) c.written.insert(h), declared.erase(h);
      for (size_t at : {kDrawsTexture + 4, kDrawsTexture + 12}) known &= !(get<uint32_t>(command, at) & 0xffff);
      known &= add_draws(command, kDrawsCount, c);
      break;
    case kCmdDispatch:
    case kCmdIndirect: known &= add(get<Params>(command, 0x98), c); break;
    case kCmdDispatches: {
      const uint32_t shaders = get<uint32_t>(command, 0x290);
      known &= shaders <= 64;
      for (uint32_t i = 0; known && i < shaders; i++) known &= add(get<Params>(get<const uint8_t*>(command, 0x90 + 8 * size_t(i)), 8), c);
      break;
    }
    case kCmdClearTexture:
    case kCmdClearDepth: c.written.swap(declared); break;
    case kCmdSwapTexture:
    case kCmdSwapDepth: c.written = declared; break;
    default: known = false;
  }
  c.read.merge(declared);
  c.step = known && !c.written.empty() && std::all_of(c.written.begin(), c.written.end(), graphs_own);
  return c;
}

// The game's only shader with this parameter lays the fluid over the picture. Of the graph's textures it reads two: the fluid's picture and the depth
// that the fluid carries along.
struct Graph {
  const uint8_t* compose = nullptr;
  uint32_t colour = 0, depth = 0;
  std::vector<uint8_t*> steps;     // what the game does only for the sake of those two
  std::set<uint32_t> written;      // by the steps
  uint32_t needed = 0;             // commands that write those but are needed by others: both eyes go on doing them
};
bool meet(const std::set<uint32_t>& a, const std::set<uint32_t>& b) {
  return std::any_of(a.begin(), a.end(), [&](uint32_t h) { return b.count(h); });
}
// False: there are no flames in this update, or (g_why) they aren't as we know them.
bool find(void* renderer, Graph& g) {
  auto* engine = get<uint8_t*>(renderer, kSelfEffects);
  if (!engine) return false;
  const EngineList l = get<EngineList>(engine, kEffectLists[0]), passes = get<EngineList>(engine, kEffectLists[1]);
  auto** c = static_cast<uint8_t**>(l.list);
  static const uint32_t only = name_id("g_fHissNearClipStart"), colour = name_id("g_tInputTexture"), depth = name_id("g_tDepthTexture");
  if (!only || !colour || !depth) return false;
  uint32_t at = 0;
  for (uint32_t i = 0; i < l.count; i++) {
    if (kind(c[i]) != kCmdDispatch) continue;
    const Params ps = get<Params>(c[i], 0x98);
    if (std::none_of(ps.begin(), ps.end(), [&](const Param& p) { return p.name == only; })) continue;
    if (g.compose) return no("more than one in this update");
    g.compose = c[i], at = i;
    for (const Param& p : ps) {
      if (p.type != kParamTexture) continue;
      if (p.name == colour) g.colour = handle_of(p);
      if (p.name == depth) g.depth = handle_of(p);
    }
  }
  if (!g.compose) return false;
  if (!lasting_texture(entry(g.colour)) || !lasting_texture(entry(g.depth))) return no("its textures aren't kept between renders");

  std::vector<Command> all(l.count);
  for (uint32_t i = 0; i < l.count; i++) all[i] = understand(c[i]);
  const std::set<uint32_t> result{g.colour, g.depth};
  for (uint32_t i = at + 1; i < l.count; i++)
    if (meet(all[i].written, result)) return no("its textures change after they were shown");
  // From the result back to everything that is made for it ...
  std::vector<uint8_t> out(l.count);
  std::set<uint32_t> made = result;
  for (bool more = true; more;) {
    more = false;
    for (uint32_t i = 0; i < l.count; i++)
      if (!out[i] && i != at && all[i].step && meet(all[i].written, made)) made.insert(all[i].read.begin(), all[i].read.end()), out[i] = more = true;
  }
  // ... but for what anything else needs too, and what that needs in turn.
  std::set<uint32_t> needed;
  for (uint32_t i = 0; i < l.count; i++) {
    if (out[i]) continue;
    for (uint32_t h : all[i].read)
      if (i != at || !result.count(h)) needed.insert(h);
  }
  auto** p = static_cast<uint8_t**>(passes.list);
  Command in_passes;
  bool known = true;
  for (uint32_t i = 0; i < passes.count; i++) known &= add_draws(p[i], kPassDrawsCount, in_passes);
  needed.merge(in_passes.read);
  for (bool more = true; more;) {
    more = false;
    for (uint32_t i = 0; i < l.count; i++)
      if (out[i] && (!known || meet(all[i].written, needed))) needed.insert(all[i].read.begin(), all[i].read.end()), out[i] = false, more = true, g.needed++;
  }
  for (uint32_t i = 0; i < l.count; i++)
    if (out[i]) g.steps.push_back(c[i]), g.written.insert(all[i].written.begin(), all[i].written.end());
  return true;
}

// --- the move ------------------------------------------------------------------------------------------------
enum View { kColourIn, kDepthIn, kNearest, kDepthOut, kFrom, kColourOut, kViews };
constexpr int kOwn = kNearest;  // from here on textures of ours
constexpr DXGI_FORMAT kFormats[kViews] = {DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R32_UINT, DXGI_FORMAT_R32_UINT,
                                          DXGI_FORMAT_R32_UINT, DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT};
struct Constants {  // flames.hlsl's
  float at_zero, per_depth;
  uint32_t depth_size[2], colour_size[2];
};
struct Size {
  uint32_t w, h;
  bool operator==(const Size&) const = default;
};
constexpr int kSlots = 6;
ID3D12Device* g_dev = nullptr;
ID3D12Fence* g_fence = nullptr;
ID3D12RootSignature* g_root = nullptr;
ID3D12PipelineState* g_shaders[std::size(kFlamesShaders)] = {};
ID3D12DescriptorHeap* g_heap = nullptr;
UINT g_step = 0;
ID3D12Resource* g_own[kViews] = {};
Size g_colour_size{}, g_depth_size{};  // of our textures
uint64_t g_last = 0, g_slots[kSlots] = {};
int g_slot = 0;

// What this update does, if `compose` is set.
struct Now {
  const void* compose = nullptr;
  uint32_t colour = 0, depth = 0;
  std::vector<uint8_t*> steps;
  Constants k{};
  bool done = false;
} g_now;
std::set<uint32_t> g_stale;  // the second eye's textures that its own steps would have written
std::set<uint32_t> g_moved;  // what we write: the game has two of each, in turn, so the last one is right as well
int g_missed = 0;

bool init() {
  if (g_dev) return true;
  ID3D12CommandQueue* queue = engine_queue();
  ID3D12Device* dev = nullptr;
  if (!queue || FAILED(queue->GetDevice(__uuidof(ID3D12Device), (void**)&dev))) return no("no Direct3D device");
  g_dead = true;  // unless all goes well
  D3D12_DESCRIPTOR_RANGE ranges[2]{};
  ranges[0] = {D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kOwn, 0, 0, 0};
  ranges[1] = {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, kViews - kOwn, 0, 0, kOwn};
  D3D12_ROOT_PARAMETER params[2]{};
  params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS, params[0].Constants.Num32BitValues = sizeof(Constants) / 4;
  params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE, params[1].DescriptorTable = {2, ranges};
  D3D12_STATIC_SAMPLER_DESC sampler{};
  sampler.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT, sampler.MaxLOD = D3D12_FLOAT32_MAX;
  sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
  sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
  const D3D12_ROOT_SIGNATURE_DESC rs{2, params, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE};
  HMODULE d3d12 = GetModuleHandleW(L"d3d12.dll");
  auto serialize = d3d12 ? (decltype(&D3D12SerializeRootSignature))(void*)GetProcAddress(d3d12, "D3D12SerializeRootSignature") : nullptr;
  ID3DBlob *blob = nullptr, *error = nullptr;
  if (!serialize || FAILED(serialize(&rs, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &error)) ||
      FAILED(dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), __uuidof(ID3D12RootSignature), (void**)&g_root)))
    return no("no root signature");
  blob->Release();
  for (size_t i = 0; i < std::size(kFlamesShaders); i++) {
    D3D12_COMPUTE_PIPELINE_STATE_DESC d{};
    d.pRootSignature = g_root, d.CS = {kFlamesShaders[i].code, kFlamesShaders[i].bytes};
    if (FAILED(dev->CreateComputePipelineState(&d, __uuidof(ID3D12PipelineState), (void**)&g_shaders[i]))) return no("a shader wasn't taken");
  }
  D3D12_DESCRIPTOR_HEAP_DESC h{};
  h.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, h.NumDescriptors = kSlots * kViews, h.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  if (FAILED(dev->CreateDescriptorHeap(&h, __uuidof(ID3D12DescriptorHeap), (void**)&g_heap)) ||
      FAILED(dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), (void**)&g_fence)))
    return no("no Direct3D objects");
  g_step = dev->GetDescriptorHandleIncrementSize(h.Type);
  g_dead = false, g_dev = dev;
  return true;
}

// Our textures, at these sizes.
bool room(Size colour, Size depth) {
  if (g_own[kOwn] && colour == g_colour_size && depth == g_depth_size) return true;
  if (g_fence->GetCompletedValue() < g_last) return no("its size changes");  // the old ones are still in use
  for (int i = kOwn; i < kViews; i++)
    if (g_own[i]) g_own[i]->Release(), g_own[i] = nullptr;
  D3D12_HEAP_PROPERTIES hp{};
  hp.Type = D3D12_HEAP_TYPE_DEFAULT;
  for (int i = kOwn; i < kViews; i++) {
    const Size s = i == kColourOut ? colour : depth;
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D, d.Format = kFormats[i], d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    d.Width = s.w, d.Height = s.h, d.DepthOrArraySize = d.MipLevels = 1, d.SampleDesc.Count = 1;
    if (FAILED(g_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                                              __uuidof(ID3D12Resource), (void**)&g_own[i]))) {
      g_dead = true;
      return no("no memory for its textures");
    }
  }
  g_colour_size = colour, g_depth_size = depth;
  return true;
}

// One of the two, in both eyes: of the kind we know, and alike.
bool both(uint32_t handle, DXGI_FORMAT format, Size& size) {
  const Res a = resource(texture_of(entry(handle))), b = resource(feedback_second(handle));
  if (!b.r) return no("the second eye has no textures of its own (feedback 1 or 2, from the second update on)");
  if (!a.r || !a.tracked || !b.tracked || a.r == b.r) return no("its textures aren't tracked");
  const D3D12_RESOURCE_DESC x = a.r->GetDesc(), y = b.r->GetDesc();
  for (const D3D12_RESOURCE_DESC& d : {x, y})
    if (d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || d.Format != format || d.MipLevels != 1 || d.DepthOrArraySize != 1 || d.SampleDesc.Count != 1)
      return no("another kind of texture");
  size = {uint32_t(x.Width), x.Height};
  return (x.Width == y.Width && x.Height == y.Height) || no("its size changes");
}

// How far right of the first eye's place the second one sees something, in widths, from the number that the fluid keeps for its depth.
// Something z metres away is moved by shift * (1 - convergence / z) for each eye (feedback.h). The projection gives depth = a + b / z; the fluid's number is
// that, or 1 - that if near is 0 there: always larger for what is nearer.
bool numbers(const uint8_t* view, const double shift[2], double convergence, Constants& k) {
  double m[16];
  memcpy(m, view + kView.view_to_clip, sizeof m);
  double a = m[10] / m[11], b = m[14];
  if (b < 0) a = 1 - a, b = -b;
  if (!std::isfinite(a) || !(b > 0) || !(convergence > 0)) return no("the camera's projection is another kind");
  const double apart = shift[1] - shift[0];
  k.at_zero = float(apart * (1 + convergence * a / b)), k.per_depth = float(-apart * convergence / b);
  return true;
}

void move(ID3D12GraphicsCommandList* list, uint64_t* calls) {
  const Texture *first[2] = {feedback_second(g_now.colour), feedback_second(g_now.depth)},  // they have changed places: feedback.h
      *second[2] = {texture_of(entry(g_now.colour)), texture_of(entry(g_now.depth))};
  Res in[2], out[2];
  for (int i : {0, 1}) {
    in[i] = resource(first[i]), out[i] = resource(second[i]);
    if (!in[i].r || !out[i].r || in[i].r == out[i].r) return;
  }
  const UINT base = UINT(g_slot * kViews) * g_step;
  D3D12_CPU_DESCRIPTOR_HANDLE cpu = g_heap->GetCPUDescriptorHandleForHeapStart();
  D3D12_GPU_DESCRIPTOR_HANDLE gpu = g_heap->GetGPUDescriptorHandleForHeapStart();
  cpu.ptr += base, gpu.ptr += base;
  for (int i = 0; i < kViews; i++, cpu.ptr += g_step) {
    if (i < kOwn) {
      D3D12_SHADER_RESOURCE_VIEW_DESC d{};
      d.Format = kFormats[i], d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D, d.Texture2D.MipLevels = 1;
      d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      g_dev->CreateShaderResourceView(in[i].r, &d, cpu);
    } else {
      D3D12_UNORDERED_ACCESS_VIEW_DESC d{};
      d.Format = kFormats[i], d.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
      g_dev->CreateUnorderedAccessView(g_own[i], nullptr, &d, cpu);
    }
  }
  constexpr uint32_t kRead = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, kUav = D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                     kFromHere = D3D12_RESOURCE_STATE_COPY_SOURCE, kTo = D3D12_RESOURCE_STATE_COPY_DEST;
  for (const Res& x : in) barrier(list, x.r, x.state, x.state & kRead ? x.state : kRead);
  list->SetDescriptorHeaps(1, &g_heap);
  list->SetComputeRootSignature(g_root);
  list->SetComputeRoot32BitConstants(0, sizeof(Constants) / 4, &g_now.k, 0);
  list->SetComputeRootDescriptorTable(1, gpu);
  for (size_t i = 0; i < std::size(kFlamesShaders); i++) {
    const Size s = i + 1 == std::size(kFlamesShaders) ? g_colour_size : g_depth_size;
    if (i) {
      D3D12_RESOURCE_BARRIER b{};
      b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;  // all of them
      list->ResourceBarrier(1, &b);
    }
    list->SetPipelineState(g_shaders[i]);
    list->Dispatch((s.w + 7) / 8, (s.h + 7) / 8, 1);
  }
  for (const Res& x : in) barrier(list, x.r, x.state & kRead ? x.state : kRead, x.state);
  for (int i : {0, 1}) {
    ID3D12Resource* mine = g_own[i ? kDepthOut : kColourOut];
    barrier(list, mine, kUav, kFromHere), barrier(list, out[i].r, out[i].state, kTo);
    list->CopyResource(out[i].r, mine);
    barrier(list, mine, kFromHere, kUav), barrier(list, out[i].r, kTo, out[i].state);
  }
  *calls += 20;  // the engine only asks whether there were any
  g_now.done = true;
}

// The second eye's fluid is laid over its picture: now it gets the first one's. That is complete, and on the same list before this.
void hk_dispatch(void* command, void* context) {
  if (g_now.compose && command == g_now.compose && !g_now.done && pair_eye() == 2) {
    auto** at = target_fn<uint8_t** (*)()>(kListNow)();
    uint8_t* now = at ? *at : nullptr;
    auto* list = now ? get<ID3D12GraphicsCommandList*>(now, kListD3d) : nullptr;
    if (list && list->GetType() == D3D12_COMMAND_LIST_TYPE_DIRECT) {
      move(list, reinterpret_cast<uint64_t*>(now + kListCalls));
      target_fn<void (*)(void*)>(kListAgain)(now);
    }
  }
  o_dispatch(command, context);
}

}  // namespace

void flames_register() {
  cfg_listen("stereo.", [](const std::string& id, const std::string& v) {
    if (id == "stereo.hiss_once") g_on = v == "1" || v == "true" || v == "on" || v == "yes";
  });
}

void flames_install() {
  g_ok = target_ok(kNameId) && target_ok(kListNow) && target_ok(kListAgain) && target_hook(kDispatch, (void*)hk_dispatch, (void**)&o_dispatch);
  if (!g_ok) TH_LOG("flames: not on this build: the Hiss' flames are simulated for each eye");
}

void flames_begin(void* renderer, const uint8_t* view, const double shift[2], double convergence) {
  g_now = {};
  Graph g;
  if (g_on && g_ok && !g_dead) {
    Size colour, depth;
    const bool there = find(renderer, g);
    if (!there && !g.compose) return;  // no flames now: what they left stays as it is
    if (there && both(g.colour, kFormats[kColourIn], colour) && both(g.depth, kFormats[kDepthIn], depth) && numbers(view, shift, convergence, g_now.k) && init() &&
        room(colour, depth) && (g_fence->GetCompletedValue() >= g_slots[g_slot] || no("the GPU is behind"))) {
      g_now.k.depth_size[0] = depth.w, g_now.k.depth_size[1] = depth.h, g_now.k.colour_size[0] = colour.w, g_now.k.colour_size[1] = colour.h;
      g_now.compose = g.compose, g_now.colour = g.colour, g_now.depth = g.depth;
      g_moved.insert({g.colour, g.depth}), g_stale.insert(g.written.begin(), g.written.end());
      if (!std::exchange(g_said, true) || g_steps != g.steps.size() || g_needed != g.needed)
        TH_LOG("flames: one fluid for both eyes: %u x %u, depth %u x %u; the second eye leaves %u commands out, %u more are needed by others", colour.w, colour.h,
               depth.w, depth.h, unsigned(g.steps.size()), g.needed);
      g_steps = uint32_t(g.steps.size()), g_needed = g.needed, g_why = "";
      g_now.steps = std::move(g.steps);
      return;
    }
  }
  if (g_moved.empty()) return;
  // The second eye goes on by itself: from the flames it has, and for the rest of the fluid from the first one's, not from what was left in its own.
  for (uint32_t h : g_moved) g_stale.erase(h);
  feedback_forget({g_stale.begin(), g_stale.end()});
  g_stale.clear(), g_moved.clear(), g_forgotten++;
}

void flames_leave_out(std::vector<uint8_t*>& commands) {
  if (g_now.steps.empty()) return;
  std::erase_if(commands, [](uint8_t* c) { return std::find(g_now.steps.begin(), g_now.steps.end(), c) != g_now.steps.end(); });
}

void flames_presented() {
  if (!std::exchange(g_now.compose, nullptr)) return;
  if (g_now.done) {
    g_missed = 0, g_pairs++;
    if (ID3D12CommandQueue* queue = engine_queue()) queue->Signal(g_fence, g_slots[g_slot] = ++g_last);
    g_slot = (g_slot + 1) % kSlots;
  } else if (++g_missed >= 3) {  // or the second eye's flames would stand still
    g_dead = true;
    no("the second eye's never had its turn");
  }
  g_now.steps.clear();
}

std::string flames_json() {
  char b[300];
  snprintf(b, sizeof b, "{\"once\":%s,\"pairs\":%u,\"left_out\":%u,\"needed\":%u,\"forgotten\":%u,\"why\":\"%s\"}", g_on ? "true" : "false", g_pairs.load(),
           g_steps.load(), g_needed.load(), g_forgotten.load(), g_why.load());
  return b;
}

}  // namespace aberrant
