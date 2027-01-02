// The first eye's fluid of the Hiss' flames, at the places where the second eye sees it (src/flames.cpp, feasibility.md section 20).
// scripts/shaders compiles this into src/flames_shaders.h: four steps, 8 x 8 texels a group.
cbuffer C : register(b0) {
  float at_zero, per_depth;  // how far right of the first eye's place, in widths: at_zero + per_depth * the depth's number (0..1, near is large)
  uint2 depth_size, colour_size;
}
Texture2D<float4> colour : register(t0);
Texture2D<uint> depth : register(t1);  // carried along by the fluid; 2^32 is the near plane
SamplerState smooth : register(s0);
RWTexture2D<uint> nearest : register(u0);
RWTexture2D<uint> depth_out : register(u1);
RWTexture2D<float> from : register(u2);  // where the first eye has it, in widths right of here
RWTexture2D<float4> colour_out : register(u3);

static const uint kNone = 429568;  // the game's own limit: up to here there is no depth
float shift(uint v) { return at_zero + per_depth * (float(v) * (1. / 4294967296.)); }

[numthreads(8, 8, 1)] void clear(uint3 id : SV_DispatchThreadID) {
  if (all(id.xy < depth_size)) nearest[id.xy] = 0;
}

// Every texel with a depth goes to its place. Of two at one place the nearer stays.
[numthreads(8, 8, 1)] void scatter(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= depth_size)) return;
  uint v = depth[id.xy];
  if (v <= kNone) return;
  int x = int(floor(float(id.x) + .5 + shift(v) * float(depth_size.x)));
  uint was;
  if (x >= 0 && x < int(depth_size.x)) InterlockedMax(nearest[uint2(x, id.y)], v, was);
}

// Places nothing came to. What lay side by side for the first eye and is apart now has the farther one's going on behind the nearer one;
// anything else was empty there too.
[numthreads(8, 8, 1)] void settle(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= depth_size)) return;
  const float w = float(depth_size.x);
  uint v = nearest[id.xy];
  float s = -shift(v);
  if (v == 0) {
    uint l = 0, r = 0;
    int a = 1, b = 1;
    [loop] for (; a <= 48 && l == 0; a++)
      if (int(id.x) >= a) l = nearest[uint2(id.x - uint(a), id.y)];
    [loop] for (; b <= 48 && r == 0; b++)
      if (id.x + uint(b) < depth_size.x) r = nearest[uint2(id.x + uint(b), id.y)];
    a--, b--;
    const float gap = float(a + b) - (shift(r) - shift(l)) * w;  // between the two, for the first eye
    if (l != 0 && r != 0 && gap < 2.5) {
      v = min(l, r);
      s = l < r ? -float(a + 1) / w - shift(l) : float(b + 1) / w - shift(r);  // one further in: the last one has some of the nearer one's colour
    }
  }
  depth_out[id.xy] = v;
  from[id.xy] = v == 0 ? 9. : s;
}

// The game shows colour up to a texel of depth beside the last one that has any, by the nearest around it.
[numthreads(8, 8, 1)] void paint(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= colour_size)) return;
  const float2 uv = (float2(id.xy) + .5) / float2(colour_size);
  const int2 at = int2(uv * float2(depth_size)), last = int2(depth_size) - 1;
  float s = from[uint2(at)];
  const bool searched = s > 8.;
  if (searched) {
    uint best = 0;
    [loop] for (int y = -2; y <= 2; y++)
      [loop] for (int x = -2; x <= 2; x++) {
        const uint2 p = uint2(clamp(at + int2(x, y), int2(0, 0), last));
        const uint v = depth_out[p];
        if (v > best) best = v, s = -shift(v);
      }
  }
  const float u = uv.x + s;
  if (searched && s < 8. && u >= 0. && u < 1.) {  // what has a depth of its own there is at its own place already, not here too
    const uint v = depth[uint2(u * float(depth_size.x), at.y)];
    if (v > kNone && abs(shift(v) + s) * float(depth_size.x) > 1.) s = 9.;
  }
  colour_out[id.xy] = s > 8. || u < 0. || u > 1. ? float4(0, 0, 0, 0) : colour.SampleLevel(smooth, float2(u, uv.y), 0);
}
