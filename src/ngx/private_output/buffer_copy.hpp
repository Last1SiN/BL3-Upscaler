#pragma once
// Exact GPU-time constant-buffer range transport for private-output conversion.
// The source is required to be a verified UPLOAD buffer, whose D3D12 heap state
// is permanently GENERIC_READ (and therefore copy-source capable). No CPU
// snapshot substitutes for these bytes. The private destination is owned by the
// slot and receives exactly the selected range on the proven graphics queue.
#include "texture_state.hpp"
#include <cstdint>
#include <limits>
#include <string>

namespace bl3::ngx::private_output {

enum class BufferInputRole : uint8_t {pixel_b0=0,view_b1=1};
struct BufferCopyRequest {
  BufferInputRole role=BufferInputRole::pixel_b0;
  TextureIdentity source; // Generic native+generation identity; source is a buffer here.
  uint64_t resource_bytes=0,offset=0;
  uint32_t bytes=0;
  uint64_t destination=0,destination_generation=0,destination_bytes=0;
  bool upload_heap_proven=false;
  TextureSubmitScope submit_scope{};
};
struct BufferCopyPlan {
  BufferInputRole role=BufferInputRole::pixel_b0;
  TextureIdentity source;
  uint64_t source_offset=0,destination=0,destination_generation=0;
  uint32_t bytes=0;
  TextureSubmitScope submit_scope{};
  bool source_transition_required=false;
  std::string refusal;
  bool Valid() const {return refusal.empty()&&source.Valid()&&destination&&destination_generation&&bytes;}
};
inline BufferCopyPlan PlanBufferCopy(const BufferCopyRequest& request) {
  BufferCopyPlan plan;plan.role=request.role;plan.source=request.source;plan.source_offset=request.offset;
  plan.destination=request.destination;plan.destination_generation=request.destination_generation;plan.bytes=request.bytes;
  plan.submit_scope=request.submit_scope;
  const uint32_t expected=request.role==BufferInputRole::pixel_b0?768u:2448u;
  if(!request.source.Valid() || !request.resource_bytes) {plan.refusal="buffer_copy_source_identity_or_extent_invalid";return plan;}
  if(!request.upload_heap_proven) {plan.refusal="buffer_copy_source_not_verified_UPLOAD";return plan;}
  if(!request.submit_scope.Valid()) {plan.refusal="buffer_copy_selected_queue_scope_unproven";return plan;}
  if(request.bytes!=expected) {plan.refusal="buffer_copy_exact_role_extent_mismatch";return plan;}
  if(request.offset>request.resource_bytes || request.bytes>request.resource_bytes-request.offset) {
    plan.refusal="buffer_copy_source_range_out_of_bounds";return plan;
  }
  // These are D3D12 CBV ranges. The selected binding base must retain the API's
  // 256-byte alignment; CopyBufferRegion itself does not require size alignment.
  if(request.offset%256u) {plan.refusal="buffer_copy_cbv_offset_not_256_aligned";return plan;}
  if(!request.destination || !request.destination_generation || request.destination==request.source.native ||
     request.destination_bytes<request.bytes) {plan.refusal="buffer_copy_private_destination_invalid";return plan;}
  plan.source_transition_required=false;return plan;
}

} // namespace bl3::ngx::private_output
