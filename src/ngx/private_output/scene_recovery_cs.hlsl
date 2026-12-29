Texture2D<float4> Scene : register(t0);
RWTexture2D<float4> Output : register(u0);
cbuffer Extent : register(b0) { uint2 active; uint2 display; }

// Use only the active scene, excluding alignment padding.
[numthreads(8,8,1)]
void main(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= display)) return;
  float2 uv = clamp((float2(id.xy)+0.5)*float2(active)/float2(display)-0.5,
                    0.0, float2(active)-1.0);
  uint2 a = uint2(uv), b = min(a+1,active-1);
  float2 f = frac(uv);
  Output[id.xy] = lerp(lerp(Scene[a],Scene[uint2(b.x,a.y)],f.x),
                       lerp(Scene[uint2(a.x,b.y)],Scene[b],f.x),f.y);
}
