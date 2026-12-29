#pragma once
// Host-side admission contract for the private TAA-input conversion shader.
// Exact BL3 DXBC proves sample_l LOD0 and the recovered offset/tie math. UE4
// renderer source of the matching TemporalAA generation binds point samplers
// whose static default address mode is clamp. This is sufficient to author and
// compile the deterministic Load+explicit-clamp shader, but live evaluation is
// admitted only after the selected BL3 draw itself proves point+clamp.
#include "frame_scalars.hpp"
#include "private_owner.hpp"
#include <cstdint>
#include <string>

namespace bl3::ngx::private_output {

enum class SamplingProofLevel : uint8_t {
  unproven=0,
  exact_dxbc_plus_ue4_point_clamp_source=1,
  selected_bl3_draw_point_clamp_observed=2
};
struct ConversionShaderPlan {
  bool source_valid=false,evaluation_ready=false;
  uint32_t dispatch_x=0,dispatch_y=0;
  SamplingProofLevel sampling=SamplingProofLevel::unproven;
  FrameScalarProof scalars{};
  std::string refusal;
};
inline ConversionShaderPlan PlanConversionShader(const FrameScalarProof& scalars,const PrivateOwnerConfig& config,
                                                  SamplingProofLevel sampling) {
  ConversionShaderPlan plan;plan.scalars=scalars;plan.sampling=sampling;
  const auto fail=[&](const char* reason){plan.refusal=reason?reason:"conversion_shader_contract_refused";return plan;};
  if(!scalars.valid||!scalars.jitter_proven||!scalars.submit_scope.Valid())
    return fail("conversion_frame_scalar_proof_incomplete");
  if(!config.Valid()||scalars.active_width!=config.active_width||scalars.active_height!=config.active_height||
     scalars.allocation_width!=config.allocation_width||scalars.allocation_height!=config.allocation_height)
    return fail("conversion_owner_extent_contract_mismatch");
  if(scalars.viewport_x>config.allocation_width-config.active_width||
     scalars.viewport_y>config.allocation_height-config.active_height)
    return fail("conversion_viewport_out_of_allocation");
  if(sampling==SamplingProofLevel::unproven)
    return fail("conversion_point_clamp_sampling_unproven");
  plan.dispatch_x=(config.active_width+7u)/8u;plan.dispatch_y=(config.active_height+7u)/8u;
  if(!plan.dispatch_x||!plan.dispatch_y)return fail("conversion_dispatch_invalid");
  plan.source_valid=true;
  plan.evaluation_ready=sampling==SamplingProofLevel::selected_bl3_draw_point_clamp_observed;
  if(!plan.evaluation_ready)plan.refusal="conversion_BL3_sampler_observation_pending";
  return plan;
}

// Deliberately distinct from the post-submit proof: no future queue/submit can
// be assigned by the record-time planner. The caller owns the immutable CBVs.
struct RecordingConversionShaderPlan {
  bool ready=false;uint32_t dispatch_x=0,dispatch_y=0;
  RecordingFrameScalars scalars{};std::string refusal;
};
inline RecordingConversionShaderPlan PlanRecordingConversionShader(
    const RecordingFrameScalars& scalars,const PrivateOwnerConfig& config,SamplingProofLevel sampling){
  RecordingConversionShaderPlan plan;plan.scalars=scalars;
  if(!scalars.valid||!scalars.jitter_proven||!scalars.refusal.empty())plan.refusal="recording_conversion_scalars_unproven";
  else if(!config.Valid()||scalars.active_width!=config.active_width||scalars.active_height!=config.active_height||
    scalars.allocation_width!=config.allocation_width||scalars.allocation_height!=config.allocation_height||
    scalars.viewport_x>config.allocation_width-config.active_width||scalars.viewport_y>config.allocation_height-config.active_height)
    plan.refusal="recording_conversion_extent_mismatch";
  else if(sampling!=SamplingProofLevel::selected_bl3_draw_point_clamp_observed)plan.refusal="recording_conversion_selected_sampler_unproven";
  else {plan.dispatch_x=(config.active_width+7u)/8u;plan.dispatch_y=(config.active_height+7u)/8u;plan.ready=plan.dispatch_x&&plan.dispatch_y;}
  return plan;
}

} // namespace bl3::ngx::private_output

