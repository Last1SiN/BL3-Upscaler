// UI-only pass. No scene descriptors, depth, camera or temporal history.
ByteAddressBuffer Pixels : register(t0);
cbuffer Rect : register(b0) { uint width, height; };
struct Vertex { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
Vertex VS(uint id : SV_VertexID) {
    Vertex v;
    v.uv = float2((id << 1) & 2, id & 2);
    v.pos = float4(v.uv * float2(2,-2) + float2(-1,1), 0, 1);
    return v;
}
float4 PS(Vertex v) : SV_Target {
    uint2 size=uint2(width,height);
    uint2 p=min(uint2(v.uv * size),size-1);
    uint c=Pixels.Load((p.y * width+p.x)*4);
    return float4((c>>16)&255,(c>>8)&255,c&255,c>>24)/255.0;
}
