#include "features/stereo/astime.h"

#include <windows.h>
#include <d3d12.h>

#include <atomic>
#include <cstdio>
#include <vector>

#include "core/hook.h"
#include "core/log.h"

namespace th::stereo {
namespace {

constexpr uint32_t kRows = 16384, kMarks = 3;  // pairs per recording (over 5 minutes at 50 a second)
struct Row {
  uint64_t pair = 0;
  int64_t begin = 0, update = 0, job = 0, empty = 0;  // QPC: when the pair began; durations
  AstLists l;
  bool gpu = false;
};
std::vector<Row> g_rows;
std::atomic<bool> g_on{false};
std::atomic<uint64_t> g_first{0};
ID3D12QueryHeap* g_heap = nullptr;
ID3D12Resource* g_rb = nullptr;
uint64_t g_gpu_freq = 0;

using Build_t = void(STDMETHODCALLTYPE*)(ID3D12GraphicsCommandList4*, const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC*,
                                         UINT, const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC*);
Build_t o_build;
struct Job {  // the job being recorded on this thread
  int64_t row = -1;
  bool first = false, tlas = false;
  ID3D12GraphicsCommandList4* cl = nullptr;
};
thread_local Job t_job;

Row* row(uint64_t pair) {
  if (!g_on.load(std::memory_order_acquire)) return nullptr;
  uint64_t f = g_first.load();
  return f && pair >= f && pair - f < kRows ? &g_rows[size_t(pair - f)] : nullptr;
}
void mark(ID3D12GraphicsCommandList4* cl, int64_t r, uint32_t k) {
  cl->EndQuery(g_heap, D3D12_QUERY_TYPE_TIMESTAMP, UINT(r * kMarks + k));
}
void STDMETHODCALLTYPE hk_build(ID3D12GraphicsCommandList4* cl, const D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC* d,
                                UINT n, const D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC* p) {
  Job& j = t_job;
  if (j.row >= 0) {
    if (!j.first) mark(cl, j.row, 0), j.first = true;
    if (j.tlas) mark(cl, j.row, 1), j.cl = cl;
  }
  o_build(cl, d, n, p);
}

}  // namespace

int64_t ast_now() {
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return t.QuadPart;
}
bool ast_on() { return g_on.load(std::memory_order_relaxed); }

std::string ast_start(ID3D12Device* dev, ID3D12CommandQueue* q) {
  if (g_on) return "already recording";
  if (!dev || !q) return "no device yet";
  if (!g_heap) {
    D3D12_QUERY_HEAP_DESC hd{};
    hd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
    hd.Count = kRows * kMarks;
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    rd.Width = uint64_t(kRows) * kMarks * 8;
    rd.Height = rd.DepthOrArraySize = rd.MipLevels = 1;
    rd.SampleDesc.Count = 1;
    rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(q->GetTimestampFrequency(&g_gpu_freq)) ||
        FAILED(dev->CreateQueryHeap(&hd, __uuidof(ID3D12QueryHeap), (void**)&g_heap)) ||
        FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                            __uuidof(ID3D12Resource), (void**)&g_rb)))
      return "query heap or readback buffer failed";
    // The build is a slot of the command lists' shared vtable: any list will do.
    ID3D12CommandAllocator* a = nullptr;
    ID3D12GraphicsCommandList4* cl = nullptr;
    if (SUCCEEDED(dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COMPUTE, __uuidof(ID3D12CommandAllocator), (void**)&a)) &&
        SUCCEEDED(dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COMPUTE, a, nullptr, __uuidof(ID3D12GraphicsCommandList4),
                                         (void**)&cl))) {
      cl->Close();
      o_build = reinterpret_cast<Build_t>(hook_vtable(cl, 72, (void*)hk_build));
    }
    if (cl) cl->Release();
    if (a) a->Release();
    if (!o_build) return "no BuildRaytracingAccelerationStructure to hook";
  }
  void* p = nullptr;
  if (SUCCEEDED(g_rb->Map(0, nullptr, &p))) {
    memset(p, 0, size_t(kRows) * kMarks * 8);
    g_rb->Unmap(0, nullptr);
  }
  g_rows.assign(kRows, Row{});
  g_first = 0;
  g_on = true;
  return "recording the acceleration structures' cost";
}

void ast_pair(uint64_t pair) {
  if (!ast_on()) return;
  uint64_t none = 0;
  g_first.compare_exchange_strong(none, pair);
  if (Row* r = row(pair)) r->pair = pair, r->begin = ast_now();
}
void ast_update(uint64_t pair, int64_t t0) {
  if (Row* r = row(pair)) r->update = ast_now() - t0;
}
void ast_job_begin(uint64_t pair, const AstLists& l) {
  t_job = Job{};
  if (Row* r = row(pair)) r->l = l, t_job.row = r - g_rows.data();
}
void ast_job_end(uint64_t pair, int64_t t0) {
  t_job.row = -1;
  if (Row* r = row(pair)) r->job = ast_now() - t0;
}
void ast_job_empty(uint64_t pair, int64_t t0) {
  if (Row* r = row(pair)) r->empty = ast_now() - t0;
}
void ast_tlas_begin() { t_job.tlas = true; }
void ast_tlas_end() {
  Job& j = t_job;
  j.tlas = false;
  if (j.row < 0 || !j.cl) return;
  // vkd3d-proton collects builds and records them at the next barrier: without one the TLAS build came after the
  // timestamp (0.1 us for 3805 instances, r74).
  D3D12_RESOURCE_BARRIER b{};
  b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
  j.cl->ResourceBarrier(1, &b);
  mark(j.cl, j.row, 2);
  j.cl->ResolveQueryData(g_heap, D3D12_QUERY_TYPE_TIMESTAMP, UINT(j.row * kMarks), kMarks, g_rb, uint64_t(j.row) * kMarks * 8);
  g_rows[size_t(j.row)].gpu = true;
}

std::string ast_stop() {
  if (!g_on) return "not recording";
  g_on = false;
  Sleep(500);  // the last pairs' jobs and GPU work
  wchar_t dir[MAX_PATH];
  DWORD n = GetEnvironmentVariableW(L"QUIVER_LAB_RUN_DIR", dir, MAX_PATH);
  std::wstring path = (n && n < MAX_PATH ? std::wstring(dir) : std::wstring(L".")) + L"\\astime.csv";
  FILE* f = _wfopen(path.c_str(), L"w");
  if (!f) return "cannot write astime.csv";
  LARGE_INTEGER qf;
  QueryPerformanceFrequency(&qf);
  void* p = nullptr;
  D3D12_RANGE rr{0, SIZE_T(kRows) * kMarks * 8};
  const uint64_t* ts = SUCCEEDED(g_rb->Map(0, &rr, &p)) ? static_cast<const uint64_t*>(p) : nullptr;
  auto us = [&](int64_t t) { return double(t) * 1e6 / double(qf.QuadPart); };
  fprintf(f, "pair,begin_us,cpu_update_us,cpu_job_us,cpu_empty_job_us,gpu_blas_us,gpu_tlas_us,refits,builds,compactions,instances\n");
  size_t rows = 0;
  for (size_t i = 0; i < g_rows.size(); i++) {
    const Row& r = g_rows[i];
    if (!r.pair || !r.gpu || !ts) continue;
    const uint64_t* t = ts + i * kMarks;
    if (!t[0] || t[1] < t[0] || t[2] < t[1]) continue;
    double g = 1e6 / double(g_gpu_freq);
    fprintf(f, "%llu,%.1f,%.2f,%.2f,%.2f,%.3f,%.3f,%u,%u,%u,%u\n", (unsigned long long)r.pair, us(r.begin), us(r.update),
            us(r.job), us(r.empty), double(t[1] - t[0]) * g, double(t[2] - t[1]) * g, r.l.refits, r.l.builds,
            r.l.compactions, r.l.instances);
    rows++;
  }
  D3D12_RANGE none{0, 0};
  if (ts) g_rb->Unmap(0, &none);
  fclose(f);
  TH_LOG("stereo: astime.csv: %zu pairs (GPU clock %llu Hz)", rows, (unsigned long long)g_gpu_freq);
  return std::to_string(rows) + " pairs in astime.csv";
}

}  // namespace th::stereo
