#pragma once
// Whose thread and queue the depth is read on (src/closeup.cpp), on a real Direct3D 12 device: a swapchain that Streamline presents on
// a thread of its own while the renderer is in the middle of the next picture. Included by fake_game.cpp; the case "thread".
#include <dxgi1_4.h>

struct DepthPicture {  // the engine's kept texture, and the entry in its list
  UiTexture *ready, *unfinished;
  uint8_t entry[2][0x68];
};
static std::map<uint32_t, DepthPicture> depth_pictures;  // by width
static void* depth_rebuilt;  // the list while the engine makes it anew: null, or memory that is gone
static bool depth_own_thread;
static HANDLE depth_go, depth_done;
struct DepthChain {  // an IDXGISwapChain
  void** vtable;
};
static DepthChain depth_chain[2];
static int depth_presents, depth_chains;
static ID3D12CommandQueue* depth_streamline;  // Streamline's own queue, which it makes the swapchain with
static DWORD depth_renderer;
static int depth_reads, depth_wrong_thread, depth_wrong_queue;

using DepthExecute_t = void(STDMETHODCALLTYPE*)(ID3D12CommandQueue*, UINT, ID3D12CommandList* const*);
static DepthExecute_t depth_execute;
static void STDMETHODCALLTYPE depth_executed(ID3D12CommandQueue* q, UINT n, ID3D12CommandList* const* l) {
  if (n != 1 || l[0] != hall.list) {  // the mod's
    depth_reads++;
    depth_wrong_thread += GetCurrentThreadId() != depth_renderer, depth_wrong_queue += q != hall.queue;
  }
  depth_execute(q, n, l);
}

static HRESULT STDMETHODCALLTYPE depth_query(void*, REFIID, void** out) { return *out = nullptr, E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE depth_count(void*) { return 1; }
static HRESULT STDMETHODCALLTYPE depth_real_present(void*, UINT, UINT) { return depth_presents++, S_OK; }
static HRESULT STDMETHODCALLTYPE depth_desc(void*, DXGI_SWAP_CHAIN_DESC* d) {
  *d = {};
  d->BufferDesc.Width = W, d->BufferDesc.Height = H, d->BufferCount = 2;
  return S_OK;
}
static HRESULT STDMETHODCALLTYPE depth_make_chain(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain** out) {
  static void* table[40];
  table[0] = (void*)depth_query, table[1] = table[2] = (void*)depth_count, table[8] = table[8] ? table[8] : (void*)depth_real_present,
  table[12] = table[12] ? table[12] : (void*)depth_desc;
  depth_chain[depth_chains].vtable = table;
  *out = reinterpret_cast<IDXGISwapChain*>(&depth_chain[depth_chains++]);
  return S_OK;
}

static void depth_slot(void* object, size_t i, void* f, void** was) {
  void** slot = *reinterpret_cast<void***>(object) + i;
  DWORD old;
  VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old);
  if (was) *was = *slot;
  *slot = f;
  VirtualProtect(slot, sizeof *slot, old, &old);
}

static DWORD WINAPI depth_pacer(void*) {
  for (;;) {
    WaitForSingleObject(depth_go, INFINITE);
    reinterpret_cast<IDXGISwapChain*>(&depth_chain[1])->Present(0, 0);
    SetEvent(depth_done);
  }
}
static void depth_present() {  // for the picture just made
  if (depth_own_thread) SetEvent(depth_go), WaitForSingleObject(depth_done, 5000);
  else reinterpret_cast<IDXGISwapChain*>(&depth_chain[0])->Present(0, 0);
}
static DepthPicture& depth_picture() {
  const uint32_t w = at<uint32_t>(0x6172548), h = at<uint32_t>(0x617254c);
  if (auto i = depth_pictures.find(w); i != depth_pictures.end()) return i->second;
  DepthPicture& p = depth_pictures[w];
  for (int i : {0, 1}) {
    UiTexture*& t = i ? p.unfinished : p.ready;
    t = hall_texture(w, h, 1);
    const HallRows rows{std::vector<float>(w, i ? 100.f : .4f)};
    hall_copy(t, &rows);
    const uint64_t name = 0xca970354dafdca24;
    const uint32_t type = 1;
    memset(p.entry[i], 0, sizeof p.entry[i]);
    memcpy(p.entry[i], &name, 8), memcpy(p.entry[i] + 0x4c, &type, 4), memcpy(p.entry[i] + 0x58, &t, 8);
  }
  return p;
}
// At the end of a render: the kept textures are listed. With generation on, Streamline's thread presents in the middle of that.
static void depth_render() {
  DepthPicture& p = depth_picture();
  if (depth_own_thread) at<Kept>(0x6119610) = {depth_rebuilt ? depth_rebuilt : p.entry[1], 1, 1}, depth_present();
  at<Kept>(0x6119610) = {p.entry[0], 1, 1};
}

static int test_thread() {
  auto u32 = [](size_t at) -> uint32_t& { return *reinterpret_cast<uint32_t*>(self_obj + at); };
  u32(0x654) = W, u32(0x658) = H, u32(0x65c) = W, u32(0x660) = H, u32(0x664) = 1280, u32(0x668) = 720;
  at<uint32_t>(0x6172548) = 1280, at<uint32_t>(0x617254c) = 720;
  auto ini = [](const char* more) {
    write_ini((std::string("[stereo]\nmode = sbs\nseparation = 50\nconvergence = 4\nstage = e\nmax_crossed = 3\nframe_gen = 1\n") + more +
               "[trace]\nenabled = 0\n").c_str());
    Sleep(600);
  };
  ini("half_width = 0\n");
  HMODULE ours = LoadLibraryW(L"dxgi.dll");  // first: later the name would find the system's
  HMODULE real = LoadLibraryW(L"C:\\windows\\system32\\dxgi.dll");
  CHECK(ours && real && ours != real);
  using Create_t = HRESULT(WINAPI*)(REFIID, void**);
  auto make = [](HMODULE m) {
    IDXGIFactory1* f = nullptr;
    auto create = m ? (Create_t)(void*)GetProcAddress(m, "CreateDXGIFactory1") : nullptr;
    return create && SUCCEEDED(create(__uuidof(IDXGIFactory1), (void**)&f)) ? f : nullptr;
  };
  IDXGIFactory1* system = make(real);
  if (!system) return puts("SKIPPED: no DXGI factory"), 0;
  depth_slot(system, 10, (void*)depth_make_chain, nullptr);  // before the mod hooks it, at the first factory made through it
  Sleep(1500);
  if (!hall_device()) return puts("SKIPPED: no Direct3D 12 device"), 0;
  D3D12_COMMAND_QUEUE_DESC qd{};
  hall.dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&depth_streamline);
  static struct { void* unknown[2]; ID3D12CommandQueue* q; } holder{};
  holder.q = hall.queue;
  at<void*>(0x5ed76a8) = &holder;
  depth_renderer = GetCurrentThreadId();
  depth_slot(hall.queue, 10, (void*)depth_executed, (void**)&depth_execute);
  CHECK(depth_streamline && *(void**)depth_streamline == *(void**)hall.queue);  // one class: both are watched
  IDXGIFactory1* f = make(ours);
  auto chain = [&](ID3D12CommandQueue* q) {
    DXGI_SWAP_CHAIN_DESC d{};
    IDXGISwapChain* sc = nullptr;
    return f && SUCCEEDED(f->CreateSwapChain(q, &d, &sc)) && sc;
  };
  const Opt w = make_options(true, true);
  // The last pair, with a wall at 0.4 m in it: 10.1 % of the width, and in play 2.5 times max_crossed is allowed.
  auto limited = [&] { return calls.size() > 1 && fabs((calls.back().x - calls[calls.size() - 2].x) / 2 - .05 * 7.5 / 10.125) < 1e-6; };
  auto no_reading = [] { return read_log().find("the close-up limit has no depth reading") != std::string::npos; };
  depth_on = true;
  CHECK(chain(hall.queue));  // nothing generated: the renderer presents, on its own queue
  frames(w, 4000);
  CHECK(depth_presents > 50 && depth_reads > 10 && !depth_wrong_thread && !depth_wrong_queue && limited() && !no_reading());
  // Generation on: another swapchain, on Streamline's queue and thread.
  depth_go = CreateEventW(nullptr, FALSE, FALSE, nullptr), depth_done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  CloseHandle(CreateThread(nullptr, 0, depth_pacer, nullptr, 0, nullptr));
  CHECK(chain(depth_streamline));
  depth_own_thread = true, set_fg(2, 0);
  auto fine = [&](const char* what) {
    const int before = depth_reads;
    frames(w, 1500);
    printf("     %s: %d read, on another thread %d, on another queue %d\n", what, depth_reads - before, depth_wrong_thread, depth_wrong_queue);
    return depth_reads - before > 5 && !depth_wrong_thread && !depth_wrong_queue && limited() && !no_reading();
  };
  CHECK(fine("full width"));
  // Another width: the numbers go into another buffer, which must not happen while the renderer's thread reads the old one.
  for (int i = 0; i < 3; i++) {
    ini("half_width = 1\n");
    CHECK(fine("half width") && at<uint32_t>(0x6172548) == 640);
    ini("half_width = 0\n");
    CHECK(fine("full width again") && at<uint32_t>(0x6172548) == 1280);
  }
  fflush(stdout);
  depth_rebuilt = VirtualAlloc(nullptr, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);  // the old list's memory is gone
  CHECK(depth_rebuilt && fine("the list's memory gone"));
  depth_own_thread = false, set_fg(0, 0);  // off again
  CHECK(fine("nothing generated"));
  if (getenv("SHOW")) puts(read_log().c_str());
  return 0;
}
