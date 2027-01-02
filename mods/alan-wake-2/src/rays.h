#pragma once
#include <string>

#include "pair.h"

// Ray tracing and path tracing in 3D (stereo.ray_tracing, stereo.path_tracing): both eyes trace one scene. The engine's builder (RI+0x310) prepares its builds and
// queues them once per render, and its static structures count those calls: compaction reads a size back exactly two after
// the build, and frees memory one later. So the second render of an update leaves both calls out, if the first made
// them. raytracing.md, "One scene build per pair".
namespace overlap {

void rays_config(const std::string& id, const std::string& value);  // the stereo.* settings
void rays_prepare();                                                // hooks, once, if an option is on

// Why a pair can't run with the ray tracing that is on now; empty: it can, or none is on.
std::string rays_refusal(const void* ri);

// Around each world render of a pair: call 1 or 2.
class RaysCall {
 public:
  RaysCall(const void* ri, int call);
  ~RaysCall();
  RaysCall(const RaysCall&) = delete;
  RaysCall& operator=(const RaysCall&) = delete;

 private:
  const void* builder_;
  int call_;
};

// Where the engine keeps the textures of kRayTextures, for the pair to split; null without ray tracing in 3D.
void rays_histories(void** where[kRayHistories]);

std::string rays_status();  // JSON; empty: never wanted

}  // namespace overlap
