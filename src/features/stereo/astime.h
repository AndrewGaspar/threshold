#pragma once
#include <cstdint>
#include <string>

struct ID3D12Device;
struct ID3D12CommandQueue;

namespace th::stereo {

// Dev: what one update's ray-tracing scene work costs (`stereo astime start|stop`, docs/stereo.md "Cost of the
// acceleration structures"). CPU: the RT scene update and the acceleration-structure job, by clock. GPU: three
// timestamps on the job's own command list: before its first build, before the TLAS build, after it. Nothing is
// hooked or recorded before the first `start`. stop writes astime.csv into the run folder.
struct AstLists {
  uint32_t refits = 0, builds = 0, compactions = 0, instances = 0;
};
std::string ast_start(ID3D12Device* dev, ID3D12CommandQueue* q);
std::string ast_stop();
bool ast_on();
int64_t ast_now();                                // QPC ticks
void ast_pair(uint64_t pair);                     // a pair begins (render thread)
void ast_update(uint64_t pair, int64_t t0);       // the left eye's RT scene update is done
void ast_job_begin(uint64_t pair, const AstLists& l);  // the left eye's job, on its thread
void ast_job_end(uint64_t pair, int64_t t0);
void ast_job_empty(uint64_t pair, int64_t t0);    // the right eye's job without its work
void ast_tlas_begin();                            // around the job's TLAS build
void ast_tlas_end();

}  // namespace th::stereo
