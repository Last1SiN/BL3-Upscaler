#pragma once
// CPU reference for the exact reviewed BL3 TAA input math. This is used to
// validate the future GPU conversion shader. It consumes the exact GPU-time
// private copies of pixel b0 (768 B) and View b1 (2448 B); no presentation-size
// or backing-size inference is permitted.
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <span>

namespace bl3::ngx::private_output {

struct Float2 {float x=0,y=0;};
struct Float4 {float x=0,y=0,z=0,w=0;};
struct InputGeometry {
  Float2 active_extent,allocation_extent,viewport_origin,allocation_texel;
  Float4 input_uv_mapping;
};
struct Int2 {int32_t x=0,y=0;};
struct DepthSelection {float depth=0;Int2 texel_offset;};
inline bool Finite(float v){return std::isfinite(v);}
inline bool Finite(Float2 v){return Finite(v.x)&&Finite(v.y);}
inline bool Finite(Float4 v){return Finite(v.x)&&Finite(v.y)&&Finite(v.z)&&Finite(v.w);}
inline float FloatBits(uint32_t bits){return std::bit_cast<float>(bits);}
inline std::optional<Float4> LoadFloat4(std::span<const uint8_t> bytes,size_t row) {
  if(row>std::numeric_limits<size_t>::max()/16 || row*16>bytes.size() || bytes.size()-row*16<16)return std::nullopt;
  Float4 out;float* values=&out.x;
  for(size_t i=0;i<4;++i)std::memcpy(values+i,bytes.data()+row*16+i*4,4);
  return Finite(out)?std::optional<Float4>{out}:std::nullopt;
}
inline std::optional<InputGeometry> ReadInputGeometryRows(std::span<const uint8_t> pixel_b0,std::span<const uint8_t> view_b1) {
  const auto pixel_extent=LoadFloat4(pixel_b0,0),mapping=LoadFloat4(pixel_b0,42),origin=LoadFloat4(view_b1,138),active=LoadFloat4(view_b1,139),allocation=LoadFloat4(view_b1,140);
  if(!pixel_extent||!mapping||!origin||!active||!allocation || active->x<=0||active->y<=0||allocation->x<=0||allocation->y<=0 ||
     origin->x<0||origin->y<0 || origin->x+active->x>allocation->x || origin->y+active->y>allocation->y)return std::nullopt;
  const auto close=[](float a,float b){return std::abs(a-b)<=1e-5f*std::max(1.0f,std::max(std::abs(a),std::abs(b)));};
  if(!close(active->z*active->x,1.0f)||!close(active->w*active->y,1.0f)||
     !close(allocation->z*allocation->x,1.0f)||!close(allocation->w*allocation->y,1.0f)||
     !close(pixel_extent->x,allocation->x)||!close(pixel_extent->y,allocation->y)||
     !close(pixel_extent->z,allocation->z)||!close(pixel_extent->w,allocation->w))return std::nullopt;
  const Float4 expected{active->x/allocation->x,active->y/allocation->y,origin->x/allocation->x,origin->y/allocation->y};
  if(!close(mapping->x,expected.x)||!close(mapping->y,expected.y)||!close(mapping->z,expected.z)||!close(mapping->w,expected.w))return std::nullopt;
  return InputGeometry{{active->x,active->y},{allocation->x,allocation->y},{origin->x,origin->y},{allocation->z,allocation->w},*mapping};
}
inline std::optional<InputGeometry> ReadInputGeometry(std::span<const uint8_t> pixel_b0,std::span<const uint8_t> view_b1) {
  if(pixel_b0.size()!=768 || view_b1.size()!=2448)return std::nullopt;
  return ReadInputGeometryRows(pixel_b0,view_b1);
}
inline std::optional<DepthSelection> SelectReversedZDepth(float center,float top_left,float top_right,float bottom_left,float bottom_right) {
  if(!Finite(center)||!Finite(top_left)||!Finite(top_right)||!Finite(bottom_left)||!Finite(bottom_right))return std::nullopt;
  const bool top_choose_left=top_right<top_left;
  const float top=std::max(top_left,top_right);const int32_t top_x=top_choose_left?-2:2;
  const bool bottom_choose_left=bottom_right<bottom_left;
  const float bottom=std::max(bottom_left,bottom_right);const int32_t bottom_x=bottom_choose_left?-2:2;
  // Exact LT/MOVC tie behavior from 09EE1A63/06BDEC93: diagonal pairs choose right,
  // a top/bottom tie chooses bottom, and center wins equality against diagonal max.
  const bool choose_top=bottom<top;
  const float diagonal=std::max(top,bottom);
  const Int2 diagonal_offset{choose_top?top_x:bottom_x,choose_top?-2:2};
  if(center<diagonal)return DepthSelection{diagonal,diagonal_offset};
  return DepthSelection{center,{0,0}};
}
inline std::optional<Float2> JitterPixels(std::span<const uint8_t> view_b1,const InputGeometry& geometry) {
  const auto row=LoadFloat4(view_b1,30);if(!row||!Finite(geometry.active_extent))return std::nullopt;
  return Float2{row->x*geometry.active_extent.x*0.5f,-row->y*geometry.active_extent.y*0.5f};
}
inline std::optional<Float2> MapActiveUvToAllocation(Float2 active_uv,const InputGeometry& geometry) {
  if(!Finite(active_uv)||active_uv.x<0||active_uv.y<0||active_uv.x>1||active_uv.y>1)return std::nullopt;
  return Float2{active_uv.x*geometry.input_uv_mapping.x+geometry.input_uv_mapping.z,
                active_uv.y*geometry.input_uv_mapping.y+geometry.input_uv_mapping.w};
}
inline std::optional<Float2> VelocitySampleUv(Float2 active_uv,const InputGeometry& geometry,Int2 texel_offset) {
  const auto allocation_uv=MapActiveUvToAllocation(active_uv,geometry);if(!allocation_uv)return std::nullopt;
  const Float2 result{allocation_uv->x+float(texel_offset.x)*geometry.allocation_texel.x,
                      allocation_uv->y+float(texel_offset.y)*geometry.allocation_texel.y};
  return Finite(result)?std::optional<Float2>{result}:std::nullopt;
}
inline std::optional<std::array<Float4,4>> LoadViewMatrix(std::span<const uint8_t> view_b1,size_t first_row) {
  std::array<Float4,4> m{};for(size_t i=0;i<4;++i){auto row=LoadFloat4(view_b1,first_row+i);if(!row)return std::nullopt;m[i]=*row;}return m;
}
inline Float4 RowVectorMultiply(Float4 v,const std::array<Float4,4>& m) {
  return {
    v.x*m[0].x+v.y*m[1].x+v.z*m[2].x+v.w*m[3].x,
    v.x*m[0].y+v.y*m[1].y+v.z*m[2].y+v.w*m[3].y,
    v.x*m[0].z+v.y*m[1].z+v.z*m[2].z+v.w*m[3].z,
    v.x*m[0].w+v.y*m[1].w+v.z*m[2].w+v.w*m[3].w};
}
inline std::optional<Float2> NativeCurrentMinusPreviousNdc(Float2 active_uv,float depth,Float2 encoded_rg,
                                                            std::span<const uint8_t> view_b1) {
  if(!Finite(active_uv)||!Finite(depth)||!Finite(encoded_rg)||active_uv.x<0||active_uv.y<0||active_uv.x>1||active_uv.y>1)return std::nullopt;
  if(encoded_rg.x>0) {
    constexpr uint32_t scale_bits=0x408041ABu,bias_bits=0xC000412Bu;
    const float scale=FloatBits(scale_bits),bias=FloatBits(bias_bits);
    return Float2{encoded_rg.x*scale+bias,encoded_rg.y*scale+bias};
  }
  const size_t first=depth>=0.875f?131u:127u;
  const auto matrix=LoadViewMatrix(view_b1,first);if(!matrix)return std::nullopt;
  const Float2 current{2.0f*active_uv.x-1.0f,1.0f-2.0f*active_uv.y};
  const auto previous=RowVectorMultiply({current.x,current.y,depth,1.0f},*matrix);
  if(!Finite(previous)||std::abs(previous.w)<1e-12f)return std::nullopt;
  return Float2{current.x-previous.x/previous.w,current.y-previous.y/previous.w};
}
inline std::optional<Float2> NgxMotionPixels(Float2 active_uv,float depth,Float2 encoded_rg,
                                             std::span<const uint8_t> view_b1,const InputGeometry& geometry) {
  const auto delta=NativeCurrentMinusPreviousNdc(active_uv,depth,encoded_rg,view_b1);if(!delta)return std::nullopt;
  return Float2{-geometry.active_extent.x*0.5f*delta->x,geometry.active_extent.y*0.5f*delta->y};
}

} // namespace bl3::ngx::private_output
