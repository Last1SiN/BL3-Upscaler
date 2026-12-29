#pragma once

#include "conversion_math.hpp"
#include "texture_snapshot.hpp"
#include <string_view>

namespace bl3::ngx::private_output {
inline constexpr std::string_view kBl3ComputeTaauSha256="ac01b191ee14d15307942943c90cfe026747aaf102e31a59a2fb0f33b0adf9b5";
inline constexpr uint32_t kComputeTaauConstantsBytes=816,kComputeTaauViewBytes=2272;
// The pinned cooked shader names its b1 uniform buffer "View". The
// executable registers the full engine layout; only 142 rows survive DXBC
// compilation. Full capture still requires bounded, matching live UPLOAD.
inline constexpr uint32_t kComputeTaauEngineViewBytes=2448;

struct ComputeTaauFrame {
  std::array<uint32_t,2> active{},backing{},input_origin{},display{};
  Float2 jitter{};
  const char* refusal="compute_TAAU_not_observed";
  const char* native_cbv_refusal="compute_TAAU_CBVs_not_checked";
  const char* native_texture_refusal="compute_TAAU_texture_descriptors_not_checked";
  const char* native_prefix_refusal="compute_TAAU_texture_prefix_not_checked";
  bool Valid() const noexcept {return refusal==nullptr;}
};

inline bool ComputeTaauInputStateReadable(size_t index,uint32_t state) noexcept {
  constexpr uint32_t non_pixel_shader_resource=0x40,pixel_shader_resource=0x80,depth_read=0x20;
  const uint32_t allowed=non_pixel_shader_resource|pixel_shader_resource|(index==1?depth_read:0);
  return (state&non_pixel_shader_resource)&&!(state&~allowed);
}

struct ComputeTaauSubmitEntry {
  size_t list_count=0,index=0;
  std::array<bool,3> explicit_compute_read{},no_source_write{};
};

// Observe the ordered array before the trackers consume its receipt. These
// facts identify an entry candidate only. They confer no permission to read
// game resources, infer non-decay, or execute NGX there.
inline ComputeTaauSubmitEntry InspectComputeTaauSubmitEntry(const TextureStateTracker& states,
    const TextureSnapshotTracker& writes,std::span<const TextureRecording> array,TextureRecording selected,
    const std::array<TextureIdentity,3>& sources) {
  ComputeTaauSubmitEntry entry;
  const auto found=std::find(array.begin(),array.end(),selected);
  if(found==array.end()||std::find(found+1,array.end(),selected)!=array.end())return entry;
  entry.list_count=array.size();
  entry.index=static_cast<size_t>(found-array.begin());
  for(size_t i=0;i<sources.size();++i) {
    const auto state=states.ExplicitStateBeforeList(array,entry.index,sources[i],{});
    entry.explicit_compute_read[i]=state&&ComputeTaauInputStateReadable(i,*state);
    entry.no_source_write[i]=writes.RecordingDoesNotWrite(selected,{sources[i],0});
  }
  return entry;
}

// A same-recording observation only. Submission ownership, descriptor
// residency and native heap properties are verified separately before GPU use.
inline const char* CheckComputeTaauTexturePrefix(const TextureStateTracker& state,TextureRecording recording,
    const std::array<TextureIdentity,3>& sources,TextureIdentity target) {
  constexpr uint32_t unordered_access=0x8;
  for(size_t i=0;i<sources.size();++i) {
    const auto input=state.RecordingPrefixProof(recording,sources[i],{});
    if(!input.exact_state||!ComputeTaauInputStateReadable(i,input.state))
      return "compute_TAAU_input_prefix_not_compute_readable";
  }
  const auto output=state.RecordingPrefixProof(recording,target,{});
  return output.exact_state&&output.state==unordered_access?nullptr:"compute_TAAU_output_prefix_not_UAV";
}

// This candidate checks record-time data. The game can update its descriptors
// or UPLOAD memory before Execute. It confers no native GPU-read authority.
inline ComputeTaauFrame DecodeComputeTaauFrame(std::span<const uint8_t> constants,std::span<const uint8_t> view,
    const std::array<uint32_t,2>& input,const std::array<uint32_t,2>& target,
    const std::array<uint32_t,3>& groups) {
  ComputeTaauFrame result;
  result.refusal="compute_TAAU_constant_size";
  if(constants.size()!=kComputeTaauConstantsBytes||view.size()!=kComputeTaauViewBytes)return result;
  result.refusal="compute_TAAU_input_geometry";
  const auto geometry=ReadInputGeometryRows(constants,view);
  constexpr uint32_t max_texture=16384;
  const auto integer_pixel=[](float value){return value>=0&&value<=max_texture&&std::trunc(value)==value;};
  if(!geometry||!integer_pixel(geometry->active_extent.x)||!integer_pixel(geometry->active_extent.y)||
     !integer_pixel(geometry->viewport_origin.x)||!integer_pixel(geometry->viewport_origin.y)||
     !input[0]||!input[1]||input[0]>max_texture||input[1]>max_texture||
     geometry->allocation_extent.x!=float(input[0])||geometry->allocation_extent.y!=float(input[1]))return result;
  result.active={static_cast<uint32_t>(geometry->active_extent.x),static_cast<uint32_t>(geometry->active_extent.y)};
  result.backing=input;
  result.input_origin={static_cast<uint32_t>(geometry->viewport_origin.x),static_cast<uint32_t>(geometry->viewport_origin.y)};
  result.refusal="compute_TAAU_output_geometry";
  // DXBC uses b0[22].zw for inverse output extent and b0[23] as
  // uint min.xy/max.xy. Admit the whole-output dispatch seen in BL3.
  const auto extent=LoadFloat4(constants,22);
  std::array<uint32_t,4> rectangle{};
  std::memcpy(rectangle.data(),constants.data()+23*16,sizeof rectangle);
  if(!target[0]||!target[1]||target[0]>max_texture||target[1]>max_texture||
     target[0]<result.active[0]||target[1]<result.active[1]||
     target==result.active||!extent||extent->x!=float(target[0])||extent->y!=float(target[1])||
     std::abs(extent->z*extent->x-1.0f)>1e-5f||std::abs(extent->w*extent->y-1.0f)>1e-5f||
     rectangle!=std::array<uint32_t,4>{0,0,target[0],target[1]}||
     groups!=std::array<uint32_t,3>{(target[0]+7)/8,(target[1]+7)/8,1})return result;
  result.display=target;
  result.refusal="compute_TAAU_input_jitter";
  const auto jitter=JitterPixels(view,*geometry);
  if(!jitter||!Finite(*jitter))return result;
  result.jitter=*jitter;
  result.refusal=nullptr;
  return result;
}
} // namespace bl3::ngx::private_output
