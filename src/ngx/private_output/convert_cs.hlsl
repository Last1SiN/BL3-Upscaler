// BL3 private TAA-input conversion. Build-time FXC target: cs_5_0.
// CS sources are owned copies; pixel extraction retains the original TAA
// root signature/SRV tables and reads the same execution-time pixel views.
// Exact recovered semantics:
// - active/allocation/origin from View rows 138/139/140 and pixel b0 row42;
// - reversed-Z closest-depth diagonal selection with native tie order;
//   pixel TAA uses +/-2, native compute TAAU 3E42A7F7 uses +/-1;
// - encoded velocity X>0 decode, otherwise camera fallback rows127/131;
// - NGX motion in unjittered previous-minus-current input pixels.
// The center reversed depth, not the closest-depth motion helper, is exported to NGX.

#ifdef BL3_PIXEL_INPUT
// Exact original TAA registers. Only b0/b1 are redirected to sealed UPLOAD CBVs.
Texture2D<float>  RawDepth : register(t0);
Texture2D<float4> RawColor : register(t1);
Texture2D<float4> RawMotion : register(t2);
cbuffer PixelB0 : register(b0) { float4 PixelData[48]; };
cbuffer ViewB1 : register(b1) { float4 ViewData[141]; };
float4 PixelRow(uint row) { return PixelData[row]; }
float4 ViewRow(uint row) { return ViewData[row]; }
#elif defined(BL3_COMPUTE_TAAU_CAPTURE)
Texture2D<float>  RawDepth : register(t0);
Texture2D<float4> RawColor : register(t2);
Texture2D<float4> RawMotion : register(t3);
cbuffer ViewB1 : register(b1) { float4 ViewData[141]; };
cbuffer CaptureLayout : register(b2) { uint3 Offsets; uint3 Pitches; };
RWByteAddressBuffer Packed : register(u0);
float4 ViewRow(uint row) { return ViewData[row]; }
#else
Texture2D<float4> RawColor : register(t0);
Texture2D<float>  RawDepth : register(t1);
Texture2D<float4> RawMotion : register(t2);
ByteAddressBuffer PixelB0 : register(t3);
ByteAddressBuffer ViewB1 : register(t4);
RWTexture2D<float4> OutColor : register(u0);
RWTexture2D<float>  OutDepth : register(u1);
RWTexture2D<float2> OutMotion : register(u2);
float4 PixelRow(uint row) { return asfloat(PixelB0.Load4(row * 16)); }
float4 ViewRow(uint row) { return asfloat(ViewB1.Load4(row * 16)); }
#endif
struct ConvertedPixel { float4 color : SV_Target0; float depth : SV_Target1; float2 motion : SV_Target2; };

int2 ClampAllocation(int2 p, int2 allocation)
{
    return clamp(p, int2(0,0), allocation - int2(1,1));
}
float LoadDepth(int2 p, int2 allocation)
{
    return RawDepth.Load(int3(ClampAllocation(p, allocation), 0));
}
float2 LoadMotion(int2 p, int2 allocation)
{
    return RawMotion.Load(int3(ClampAllocation(p, allocation), 0)).xy;
}

#ifdef BL3_COMPUTE_TAAU
static const int DepthRadius = 1;
#else
static const int DepthRadius = 2;
#endif

ConvertedPixel ConvertPixel(uint2 pixel)
{
    const float4 origin_row = ViewRow(138);
    const float4 active_row = ViewRow(139);
    const float4 allocation_row = ViewRow(140);

    const uint2 active = uint2(active_row.xy);
    const uint2 allocation_u = uint2(allocation_row.xy);
    const uint2 origin_u = uint2(origin_row.xy);

    // Host proof establishes positive integral extents/origin and exact row42 mapping.
    const int2 allocation = int2(allocation_u);
    const int2 center_coord = int2(origin_u + pixel);
    const float2 active_uv = (float2(pixel) + 0.5f) / float2(active);

    // Current color/depth are the exact active pixel. Integer Load reproduces the
    // point sample at its texel center without depending on command-list sampler state.
    const float4 current_color = RawColor.Load(int3(center_coord,0));
    const float center_depth = LoadDepth(center_coord, allocation);

    const float top_left     = LoadDepth(center_coord + int2(-DepthRadius,-DepthRadius), allocation);
    const float top_right    = LoadDepth(center_coord + int2( DepthRadius,-DepthRadius), allocation);
    const float bottom_left  = LoadDepth(center_coord + int2(-DepthRadius, DepthRadius), allocation);
    const float bottom_right = LoadDepth(center_coord + int2( DepthRadius, DepthRadius), allocation);

    const bool top_choose_left = top_right < top_left;
    const float top = max(top_left, top_right);
    const int top_x = top_choose_left ? -DepthRadius : DepthRadius;
    const bool bottom_choose_left = bottom_right < bottom_left;
    const float bottom = max(bottom_left, bottom_right);
    const int bottom_x = bottom_choose_left ? -DepthRadius : DepthRadius;
    const bool choose_top = bottom < top;
    const float diagonal = max(top, bottom);
    const int2 diagonal_offset = int2(choose_top ? top_x : bottom_x, choose_top ? -DepthRadius : DepthRadius);

    const bool use_diagonal = center_depth < diagonal;
    const float motion_depth = use_diagonal ? diagonal : center_depth;
    const int2 motion_offset = use_diagonal ? diagonal_offset : int2(0,0);
    const float2 encoded = LoadMotion(center_coord + motion_offset, allocation);

    float2 current_minus_previous_ndc;
    if (encoded.x > 0.0f)
    {
        const float scale = asfloat(0x408041ABu);
        const float bias = asfloat(0xC000412Bu);
        current_minus_previous_ndc = encoded * scale + bias;
    }
    else
    {
        const uint first = motion_depth >= 0.875f ? 131u : 127u;
        const float4 r0 = ViewRow(first + 0u);
        const float4 r1 = ViewRow(first + 1u);
        const float4 r2 = ViewRow(first + 2u);
        const float4 r3 = ViewRow(first + 3u);
        const float2 current_ndc = float2(2.0f * active_uv.x - 1.0f, 1.0f - 2.0f * active_uv.y);
        const float4 previous = current_ndc.x * r0 + current_ndc.y * r1 + motion_depth * r2 + r3;
        // Matches the native temporal shader's perspective division. The host-side
        // contract refuses non-finite CBV data; no alternate camera math is invented.
        current_minus_previous_ndc = current_ndc - previous.xy / previous.w;
    }

    ConvertedPixel result;
    result.color = current_color;
    result.depth = center_depth;
    result.motion = float2(
        -0.5f * float(active.x) * current_minus_previous_ndc.x,
         0.5f * float(active.y) * current_minus_previous_ndc.y);
    return result;
}
#ifdef BL3_PIXEL_INPUT
float4 pixel_vs(uint vertex : SV_VertexID) : SV_Position
{
    const float2 uv = float2((vertex << 1u) & 2u, vertex & 2u);
    return float4(uv * float2(2.0f,-2.0f) + float2(-1.0f,1.0f), 0.0f, 1.0f);
}
ConvertedPixel pixel_ps(float4 position : SV_Position)
{
    return ConvertPixel(uint2(position.xy));
}
#elif defined(BL3_COMPUTE_TAAU_CAPTURE)
[numthreads(8,8,1)]
void main(uint3 id3 : SV_DispatchThreadID)
{
    const uint2 active = uint2(ViewRow(139).xy);
    if (any(id3.xy >= active)) return;
    const uint2 backing = uint2(ViewRow(140).xy);
    uint2 color, depth, motion;
    RawColor.GetDimensions(color.x, color.y);
    RawDepth.GetDimensions(depth.x, depth.y);
    RawMotion.GetDimensions(motion.x, motion.y);
    if (any(color != backing) || any(depth != backing) || any(motion != backing)) return;
    const ConvertedPixel result = ConvertPixel(id3.xy);
    const uint3 base = Offsets + Pitches * id3.y;
    const uint4 rgba = f32tof16(result.color);
    const uint2 mv = f32tof16(result.motion);
    const uint3 address = base + id3.x * uint3(8, 4, 4);
    const uint2 colorBits = uint2(rgba.x | (rgba.y << 16), rgba.z | (rgba.w << 16));
    const uint depthBits = asuint(result.depth);
    const uint motionBits = mv.x | (mv.y << 16);
    Packed.Store2(address.x, colorBits);
    Packed.Store(address.y, depthBits);
    Packed.Store(address.z, motionBits);
    if (all(id3.xy == 0)) Packed.Store(0, 1);
}
#else
[numthreads(8,8,1)]
void main(uint3 id3 : SV_DispatchThreadID)
{
    const uint2 active = uint2(ViewRow(139).xy);
    if (id3.x >= active.x || id3.y >= active.y) return;
    const ConvertedPixel result = ConvertPixel(id3.xy);
    OutColor[id3.xy] = result.color;
    OutDepth[id3.xy] = result.depth;
    OutMotion[id3.xy] = result.motion;
}
#endif
