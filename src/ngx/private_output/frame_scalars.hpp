#pragma once
// Proof bridge for the CPU scalar parameters NGX requires while the conversion
// shader consumes GPU-time private copies of the same UPLOAD ranges. The game
// draw itself reads these exact CBV ranges; a valid D3D12 application must keep
// them stable until its GPU consumption. The private copy is ordered after that
// draw on the same proven queue. v13 additionally observed 44/44 copied UPLOAD
// CBVs byte-equal to their record-time snapshots. This bridge therefore accepts
// only the exact selected-draw mappings paired with the exact GPU copy plans.
#include "buffer_copy.hpp"
#include "conversion_math.hpp"
#include <cmath>
#include <cstring>
#include <cstdint>
#include <limits>
#include <span>
#include <string>

namespace bl3::ngx::private_output {

struct CpuUploadSnapshot {
  BufferInputRole role=BufferInputRole::pixel_b0;
  TextureIdentity source{};
  uint64_t offset=0;
  std::span<const uint8_t> bytes{};
  TextureSubmitScope submit_scope{};
  bool mapped_at_selected_draw=false,upload_heap_proven=false;
};
struct FrameScalarProof {
  bool valid=false,jitter_proven=false;
  float jitter_x=0,jitter_y=0;
  uint32_t active_width=0,active_height=0,allocation_width=0,allocation_height=0;
  uint32_t viewport_x=0,viewport_y=0;
  TextureSubmitScope submit_scope{};
  std::string refusal;
};

// Decoded record-time values only; no future queue or submission is asserted.
// This distinct type cannot enter the existing post-submit conversion gate.
struct RecordingFrameScalars {
  bool valid=false,jitter_proven=false;
  float jitter_x=0,jitter_y=0;
  uint32_t active_width=0,active_height=0,allocation_width=0,allocation_height=0;
  uint32_t viewport_x=0,viewport_y=0;
  std::string refusal;
};

inline RecordingFrameScalars DecodeRecordingFrameScalars(std::span<const uint8_t> pixel,
                                                         std::span<const uint8_t> view) {
  RecordingFrameScalars out;
  const auto fail=[&](const char* reason){out.refusal=reason;return out;};
  const auto geometry=ReadInputGeometry(pixel,view);
  if(!geometry)return fail("frame_scalar_input_geometry_invalid");
  const auto jitter=JitterPixels(view,*geometry);
  if(!jitter||!Finite(*jitter))return fail("frame_scalar_jitter_invalid");
  const auto integral_u32=[](float value,bool positive,uint32_t& result)->bool {
    // Compare in double: float(UINT32_MAX) rounds up to 2^32. Casting that
    // value is undefined, and a relative epsilon also admits fractional pixels.
    if(!std::isfinite(value)||value<0||(positive&&value==0)||
       static_cast<double>(value)>static_cast<double>(std::numeric_limits<uint32_t>::max())||
       std::trunc(value)!=value)return false;
    result=static_cast<uint32_t>(value);return true;
  };
  if(!integral_u32(geometry->active_extent.x,true,out.active_width)||
     !integral_u32(geometry->active_extent.y,true,out.active_height)||
     !integral_u32(geometry->allocation_extent.x,true,out.allocation_width)||
     !integral_u32(geometry->allocation_extent.y,true,out.allocation_height))
    return fail("frame_scalar_extent_not_integral");
  if(!integral_u32(geometry->viewport_origin.x,false,out.viewport_x)||
     !integral_u32(geometry->viewport_origin.y,false,out.viewport_y)||
     out.active_width>out.allocation_width||out.active_height>out.allocation_height||
     out.viewport_x>out.allocation_width-out.active_width||
     out.viewport_y>out.allocation_height-out.active_height)
    return fail("frame_scalar_viewport_origin_not_integral");
  out.jitter_x=jitter->x;out.jitter_y=jitter->y;out.jitter_proven=true;out.valid=true;return out;
}

// Strict CPU-only eligibility for the currently observed stationary View.
// Exact previous/current matrix and jitter links are necessary, never enough
// to establish an engine frame identity, camera-cut flag or NGX reset0 proof.
struct RecordTimeHistoryScalarCheck {bool valid=false;std::string refusal;};
inline bool HistoryMatrixNonsingular(std::span<const uint8_t> view,size_t first) {
  std::array<std::array<double,4>,4> m{};
  for(size_t i=0;i<4;++i) {
    const auto row=LoadFloat4(view,first+i);if(!row)return false;
    m[i]={row->x,row->y,row->z,row->w};
  }
  for(size_t col=0;col<4;++col) {
    size_t pivot=col;
    for(size_t row=col+1;row<4;++row)if(std::abs(m[row][col])>std::abs(m[pivot][col]))pivot=row;
    if(!std::isfinite(m[pivot][col])||m[pivot][col]==0)return false;
    if(pivot!=col)std::swap(m[pivot],m[col]);
    for(size_t row=col+1;row<4;++row) {
      const double scale=m[row][col]/m[col][col];
      for(size_t k=col+1;k<4;++k){m[row][k]-=scale*m[col][k];if(!std::isfinite(m[row][k]))return false;}
    }
  }
  return true;
}
inline bool RecordTimeHistoryScalarsValid(std::span<const uint8_t> pixel,std::span<const uint8_t> view) {
  if(!DecodeRecordingFrameScalars(pixel,view).valid)return false;
  for(const size_t first:{size_t{0},size_t{4},size_t{12},size_t{28},size_t{32},size_t{84},size_t{92},size_t{96},size_t{127},size_t{131}})
    if(!HistoryMatrixNonsingular(view,first))return false;
  for(size_t row=12;row<28;++row)if(!LoadFloat4(view,row))return false;
  if(!LoadFloat4(view,135))return false;
  return std::equal(view.begin()+30*16,view.begin()+30*16+8,view.begin()+135*16)&&
    std::equal(view.begin()+86*16,view.begin()+86*16+8,view.begin()+135*16+8);
}
inline RecordTimeHistoryScalarCheck CompareRecordTimeHistoryScalars(
    std::span<const uint8_t> previous_pixel,std::span<const uint8_t> previous_view,
    std::span<const uint8_t> pixel,std::span<const uint8_t> view) {
  const auto fail=[](const char* reason){return RecordTimeHistoryScalarCheck{false,reason};};
  if(!RecordTimeHistoryScalarsValid(previous_pixel,previous_view)||!RecordTimeHistoryScalarsValid(pixel,view))
    return fail("history_scalar_packet_or_matrix_invalid");
  const auto equal=[](std::span<const uint8_t> a,size_t row_a,std::span<const uint8_t> b,size_t row_b,size_t rows) {
    return std::equal(a.begin()+row_a*16,a.begin()+(row_a+rows)*16,b.begin()+row_b*16);
  };
  if(!equal(previous_pixel,0,pixel,0,1)||!equal(previous_pixel,42,pixel,42,1)||!equal(previous_view,138,view,138,3))
    return fail("history_scalar_geometry_changed");
  if(!equal(previous_view,12,view,12,16))return fail("history_scalar_camera_changed_or_view_uncertain");
  if(!equal(previous_view,32,view,32,4)||!equal(previous_view,127,view,127,8))
    return fail("history_scalar_projection_or_reprojection_changed");
  if(!equal(previous_view,0,view,92,8)||!equal(previous_view,28,view,84,4)||
     !std::equal(previous_view.begin()+135*16,previous_view.begin()+135*16+8,view.begin()+135*16+8))
    return fail("history_scalar_previous_current_link_mismatch");
  return {true,{}};
}

// Installed BL3 EXE View metadata constructor: FrameNumber0x978,
// StateFrameIndexMod8 0x97c, CameraCut0x980. Keep this scoped to the
// reviewed executable; all bytes must also match the original GPU-time copy.
struct EngineViewTemporalIdentity {uint32_t frame=0,state_mod8=0,camera_cut=0;bool valid=false;};
inline EngineViewTemporalIdentity ReadEngineViewTemporalIdentity(std::span<const uint8_t> view) {
  EngineViewTemporalIdentity out;
  if(view.size()<0x984)return out;
  std::memcpy(&out.frame,view.data()+0x978,4);
  std::memcpy(&out.state_mod8,view.data()+0x97c,4);
  // Metadata base type differs: frame/state are uint, CameraCut is float.
  float cut=0;std::memcpy(&cut,view.data()+0x980,4);
  out.valid=out.state_mod8<8&&(cut==0.0f||cut==1.0f);
  out.camera_cut=cut==1.0f?1u:0u;return out;
}

// Private DLSS experiment: camera pose and clip-to-previous reprojection may
// change normally. Require stable geometry/projection and exact previous/current
// matrices+jitter, rather than treating all camera motion as a cut. This remains
// CPU eligibility, NOT authenticated engine camera-cut/View identity.
inline RecordTimeHistoryScalarCheck CompareRecordTimePrivateDlssScalars(
    std::span<const uint8_t> previous_pixel,std::span<const uint8_t> previous_view,
    std::span<const uint8_t> pixel,std::span<const uint8_t> view) {
  const auto fail=[](const char* reason){return RecordTimeHistoryScalarCheck{false,reason};};
  if(!RecordTimeHistoryScalarsValid(previous_pixel,previous_view)||!RecordTimeHistoryScalarsValid(pixel,view))
    return fail("own_history_scalar_packet_or_matrix_invalid");
  const auto equal=[](std::span<const uint8_t> a,size_t first,std::span<const uint8_t> b,size_t second,size_t rows) {
    return std::equal(a.begin()+first*16,a.begin()+(first+rows)*16,b.begin()+second*16);
  };
  const auto prior=ReadEngineViewTemporalIdentity(previous_view),current=ReadEngineViewTemporalIdentity(view);
  if(!prior.valid||!current.valid)return fail("own_history_engine_identity_invalid");
  if(current.camera_cut)return fail("own_history_engine_camera_cut");
  if(current.frame!=uint32_t(prior.frame+1u))return fail("own_history_engine_frame_gap");
  std::string failures;
  const auto add=[&](const char* why){if(!failures.empty())failures+="/";failures+=why;};
  if(!equal(previous_pixel,0,pixel,0,1)||!equal(previous_pixel,42,pixel,42,1)||!equal(previous_view,138,view,138,3))
    add("own_history_scalar_geometry_changed");
  if(!equal(previous_view,32,view,32,4))add("own_history_scalar_projection_changed");
  if(!equal(previous_view,0,view,92,8)||!equal(previous_view,28,view,84,4)||
     !std::equal(previous_view.begin()+135*16,previous_view.begin()+135*16+8,view.begin()+135*16+8))
    add("own_history_scalar_previous_current_link_mismatch");
  return {failures.empty(),failures};
}

inline FrameScalarProof ProveFrameScalars(const CpuUploadSnapshot& pixel,const CpuUploadSnapshot& view,
                                          const BufferCopyPlan& pixel_plan,const BufferCopyPlan& view_plan) {
  FrameScalarProof out;
  const auto fail=[&](const char* reason){out.refusal=reason?reason:"frame_scalar_proof_refused";return out;};
  if(!pixel_plan.Valid()||pixel_plan.role!=BufferInputRole::pixel_b0||!view_plan.Valid()||
     view_plan.role!=BufferInputRole::view_b1)return fail("frame_scalar_copy_plan_invalid");
  if(pixel_plan.submit_scope!=view_plan.submit_scope||!pixel_plan.submit_scope.Valid())
    return fail("frame_scalar_copy_scope_mismatch");
  out.submit_scope=pixel_plan.submit_scope;
  const auto matches=[&](const CpuUploadSnapshot& snap,const BufferCopyPlan& plan,size_t expected)->bool {
    return snap.role==plan.role&&snap.source==plan.source&&snap.offset==plan.source_offset&&
      snap.bytes.size()==expected&&snap.submit_scope==plan.submit_scope&&snap.mapped_at_selected_draw&&snap.upload_heap_proven;
  };
  if(!matches(pixel,pixel_plan,768))return fail("frame_scalar_pixel_snapshot_mismatch");
  if(!matches(view,view_plan,2448))return fail("frame_scalar_view_snapshot_mismatch");
  const auto decoded=DecodeRecordingFrameScalars(pixel.bytes,view.bytes);
  if(!decoded.valid)return fail(decoded.refusal.c_str());
  out.active_width=decoded.active_width;out.active_height=decoded.active_height;
  out.allocation_width=decoded.allocation_width;out.allocation_height=decoded.allocation_height;
  out.viewport_x=decoded.viewport_x;out.viewport_y=decoded.viewport_y;
  out.jitter_x=decoded.jitter_x;out.jitter_y=decoded.jitter_y;
  out.jitter_proven=decoded.jitter_proven;out.valid=true;out.refusal.clear();return out;
}

} // namespace bl3::ngx::private_output

