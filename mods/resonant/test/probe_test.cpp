// The probe's reading of the finished picture on a real Direct3D 12 device: back buffers with known halves, behind a
// stand-in for the swapchain. The probe's source is included, its surroundings are stubs.
#include "../src/probe.cpp"

#include <cstdarg>
#include <functional>
#include <fstream>
#include <iterator>

static int fails = 0;
#define CHECK(c) \
  do { \
    bool ok_ = (c); \
    printf("%s line %d: %s\n", ok_ ? "ok  " : "FAIL", __LINE__, #c); \
    fails += !ok_; \
  } while (0)

static ID3D12Device* dev;
static ID3D12CommandQueue* queue;
static ID3D12Resource* buffer;
static std::string said;
static std::vector<std::function<void(const std::string&, const std::string&)>> listeners;
static void config(const std::string& id, const std::string& v) {
  for (auto& f : listeners) f(id, v);
}
namespace th {
void logf(const char* fmt, ...) {
  char b[400];
  va_list a;
  va_start(a, fmt), vsnprintf(b, sizeof b, fmt, a), va_end(a);
  said += std::string(b) + "\n";
}
void cfg_listen(const std::string&, std::function<void(const std::string&, const std::string&)> f) { listeners.push_back(f); }
void* present_queue(IDXGISwapChain*) { return queue; }
const Image& game_image() { static Image m{}; return m; }
}  // namespace th
namespace aberrant {
bool target_hook(const Target&, void*, void**) { return false; }
}

static HRESULT STDMETHODCALLTYPE query(void* self, REFIID, void** out) { return *out = self, S_OK; }
static ULONG STDMETHODCALLTYPE release(void*) { return 1; }
static HRESULT STDMETHODCALLTYPE get_buffer(void*, UINT, REFIID, void** out) { return buffer->AddRef(), *out = buffer, S_OK; }
static UINT STDMETHODCALLTYPE index_now(void*) { return 0; }

int main() {
  using namespace aberrant;
  auto create = (PFN_D3D12_CREATE_DEVICE)(void*)GetProcAddress(LoadLibraryW(L"d3d12.dll"), "D3D12CreateDevice");
  if (!create || FAILED(create(nullptr, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**)&dev))) return puts("SKIPPED: no Direct3D 12 device"), 0;
  D3D12_COMMAND_QUEUE_DESC qd{};
  dev->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&queue);
  void* vtable[40] = {};
  vtable[0] = (void*)query, vtable[2] = (void*)release, vtable[9] = (void*)get_buffer, vtable[36] = (void*)index_now;
  void** object = vtable;
  auto* sc = reinterpret_cast<IDXGISwapChain*>(&object);
  probe_register(), record_register();
  config("debug.pictures", "1");
  ID3D12CommandAllocator* a;
  ID3D12GraphicsCommandList* l;
  dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), (void**)&a);
  dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, a, nullptr, __uuidof(ID3D12GraphicsCommandList), (void**)&l);
  l->Close();
  D3D12_DESCRIPTOR_HEAP_DESC hd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
  ID3D12DescriptorHeap* heap;
  dev->CreateDescriptorHeap(&hd, __uuidof(ID3D12DescriptorHeap), (void**)&heap);
  const D3D12_CPU_DESCRIPTOR_HANDLE rtv = heap->GetCPUDescriptorHandleForHeapStart();
  uint64_t pair = 0;
  for (auto [format, w] : {std::pair{DXGI_FORMAT_R10G10B10A2_UNORM, 1000u}, {DXGI_FORMAT_R8G8B8A8_UNORM, 1920u}, {DXGI_FORMAT_R16G16B16A16_FLOAT, 640u}}) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = w, d.Height = 360, d.DepthOrArraySize = d.MipLevels = 1, d.Format = format, d.SampleDesc.Count = 1;
    d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_PRESENT, nullptr, __uuidof(ID3D12Resource), (void**)&buffer);
    dev->CreateRenderTargetView(buffer, nullptr, rtv);
    auto show = [&](float left, float right, int times) {
      for (int i = 0; i < times; i++) {
        a->Reset(), l->Reset(a, nullptr);
        D3D12_RESOURCE_BARRIER b{};
        b.Transition = {buffer, 0, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET};
        l->ResourceBarrier(1, &b);
        for (int half = 0; half < 2; half++) {
          const float c[4] = {half ? right : left, 0, 0, 1};
          const D3D12_RECT r{LONG(half * w / 2), 0, LONG((half + 1) * w / 2), 360};
          l->ClearRenderTargetView(rtv, c, 1, &r);
        }
        std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
        l->ResourceBarrier(1, &b);
        l->Close();
        ID3D12CommandList* cl = l;
        queue->ExecuteCommandLists(1, &cl);
        probe_begin(++pair, false);
        probe_present(sc);
        Sleep(20);
      }
    };
    said.clear();
    const uint32_t before = g_pictures;
    if (w == 1920) config("debug.record", "12:test");
    show(.5f, .5f, 5), show(0, .5f, 4), show(.5f, 0, 3), show(0, 0, 2), show(.5f, .5f, 3), show(.2f, .5f, 2), show(.5f, .5f, 3);
    Sleep(50), read_pictures();
    printf("%s", said.c_str());
    CHECK(g_missed == 0 && g_pictures - before == 22);
    CHECK(said.find("LEFT BLACK after") != std::string::npos && said.find("RIGHT BLACK after 4 pictures") != std::string::npos);
    CHECK(said.find("both black after 3 pictures") != std::string::npos && said.find("left darker after 3 pictures") != std::string::npos);
    buffer->Release();
  }
  // Where the rows are: all over the picture, or in a band of it. Anything else is the whole picture.
  CHECK(row_at(0, 360) == 20 && row_at(8, 360) == 340 && row_at(0, 2160) == 120);
  config("debug.rows", "368-376");
  CHECK(row_at(0, 2160) == 795 && row_at(4, 2160) == 803 && row_at(8, 2160) == 811);
  for (const char* v : {"", "376-368", "0-1001", "x"}) {
    config("debug.rows", v);
    CHECK(row_at(8, 360) == 340);
  }
  CHECK(g_spells.size() == 12 && g_spells[0].state == 2 && g_spells[0].pictures == 4);
  // The recording: the first 12 pictures of the 1920 wide run, 9 rows each, as they were.
  std::ifstream in("rows-test.bin", std::ios::binary);
  const std::string file{std::istreambuf_iterator<char>(in), {}};
  uint32_t h[6]{};
  if (file.size() > 32) memcpy(h, file.data() + 8, sizeof h);
  constexpr size_t kRow = 1920 * 4, kOne = 16 + 9 * kRow;
  CHECK(h[0] == 1920 && h[1] == 9 && h[2] == 4 && h[4] == 12 && h[5] == 0 && file.size() == 32 + 12 * kOne);
  auto red = [&](size_t picture, size_t row, size_t x) { return uint8_t(file[32 + picture * kOne + 16 + row * kRow + x * 4]); };
  if (!fails) CHECK(red(0, 0, 0) > 120 && red(6, 8, 959) == 0 && red(6, 8, 960) > 120 && red(10, 4, 0) > 120 && red(10, 4, 1919) == 0);
  puts(fails ? "FAILED" : "PASSED");
  return fails != 0;
}
