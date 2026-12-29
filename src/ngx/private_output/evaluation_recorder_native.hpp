#pragma once
// Private evaluation recording boundary. The selected game submission and private
// copy have already been proven/submitted by the caller. This file records only
// addon-owned state transitions, conversion and NGX create/evaluate work on the
// slot's private DIRECT evaluation list. It never submits, signals or waits.
//
// Baseline slot states:
//   raw color/depth/motion/View/pixel : COPY_DEST
//   converted color/depth/motion     : COMMON
//   DLSS output                      : COMMON
// Before NGX Evaluate the pinned SDK contract requires converted inputs in
// NON_PIXEL_SHADER_RESOURCE and output in UNORDERED_ACCESS. A successful
// evaluation is followed by barriers back to baseline. A failed SDK call may
// have recorded GPU work and may have changed resource states; do not invent a
// restore path. Close/submit/retire that list if possible, then quarantine.
#include "conversion_shader.hpp"
#include "private_owner.hpp"
#include "evaluation_backend.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <algorithm>
#include <string>
#include <d3d12.h>

namespace bl3::ngx::private_output {

struct ConversionRecordBackend {
  virtual ~ConversionRecordBackend()=default;
  virtual bool PreparePixelSources(ID3D12RootSignature*) noexcept{return false;}
  virtual bool RecordPixelSources(ID3D12GraphicsCommandList*,const OwnedTextureSet&,
      const RecordingConversionShaderPlan&,const std::array<ID3D12Resource*,2>&,
      const std::array<uint32_t,2>&) noexcept{return false;}
  virtual bool Record(ID3D12GraphicsCommandList*,size_t slot,const OwnedTextureSet&,const ConversionShaderPlan&) noexcept=0;
  virtual bool RecordAtOriginalPrefix(ID3D12GraphicsCommandList*,size_t,const OwnedTextureSet&,
                                    const RecordingConversionShaderPlan&) noexcept {return false;}
};

struct PrivateOutputReadbackBackend {
  virtual ~PrivateOutputReadbackBackend()=default;
  // Append one 16x16 (or smaller) ROI copy to the SAME DIRECT evaluation list.
  // The existing evaluation signal therefore retires both NGX and this copy.
  virtual bool Record(ID3D12GraphicsCommandList*,size_t,const OwnedTextureSet&,
                      const PrivateOwnerConfig&) noexcept=0;
  // CPU Map is legal only after the caller checked that exact evaluation fence.
  // Must execute before the private owner recycles this slot.
  virtual bool Consume(size_t,uint64_t output_generation,PrivateOutputPixelSample&) noexcept=0;
};

struct EvaluationRecordRequest {
  uint64_t view_generation=0;
  ConversionShaderPlan conversion{};
  float pre_exposure=0.0f;
  float exposure_scale=0.0f;
  float frame_ms=0.0f;
  bool reset=false;
};

// Optional private post replay tail. The source game command lists are never
// supplied here. A non-null backend appends work to this SAME owned DIRECT
// evaluation list, so the existing evaluation fence retires both operations.
struct NativePostRecordBackend {
  virtual ~NativePostRecordBackend()=default;
  virtual bool Record(ID3D12GraphicsCommandList*,size_t slot,
    const OwnedTextureSet&,const EvaluationRecordRequest&) noexcept=0;
};

struct EvaluationRecordResult {
  bool list_closed=false;
  bool conversion_recorded=false;
  bool readback_recorded=false;
  bool native_post_recorded=false;
  bool sdk_succeeded=false;
  bool requires_submission=false;
  bool quarantine_required=false;
  Recording recording{};
  uint64_t view_generation=0;
  std::string refusal;
};

inline void PrivateTransition(ID3D12GraphicsCommandList* list,ID3D12Resource* resource,
                              D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) {
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Flags=D3D12_RESOURCE_BARRIER_FLAG_NONE;
  barrier.Transition.pResource=resource;
  barrier.Transition.Subresource=0;
  barrier.Transition.StateBefore=before;
  barrier.Transition.StateAfter=after;
  list->ResourceBarrier(1,&barrier);
}

inline EvaluationRecordResult RecordPrivateEvaluation(PrivateOwner& owner,const PrivateOwner::Lease& lease,
                                                       NgxRecordBackend& ngx_backend,ConversionRecordBackend& conversion_backend,
                                                       const EvaluationRecordRequest& request,
                                                       PrivateOutputReadbackBackend* readback=nullptr,
                                                       NativePostRecordBackend* native_post=nullptr) {
  EvaluationRecordResult result;result.view_generation=request.view_generation;
  const auto refuse=[&](const char* reason,bool quarantine=false) {
    result.refusal=reason?reason:"private_evaluation_record_refused";
    result.quarantine_required=quarantine;return result;
  };
  const auto* owned=owner.Resolve(lease);
  if(!owned)return refuse("private_evaluation_owner_lease_stale");
  result.recording={owned->eval_list.native,owned->eval_list.generation};

  if(!request.view_generation)
    return refuse("private_evaluation_view_generation_invalid");
  if(!request.conversion.source_valid||!request.conversion.evaluation_ready||
     !request.conversion.refusal.empty()||!request.conversion.scalars.valid||
     request.conversion.scalars.submit_scope.queue!=lease.producer.queue||
     request.conversion.scalars.submit_scope.queue_generation!=lease.producer.queue_generation||
     request.conversion.scalars.submit_scope.sequence!=lease.producer.sequence)
    return refuse("private_evaluation_conversion_proof_mismatch");
  const auto& cfg=owner.Config();
  if(!cfg.Valid()||request.conversion.scalars.active_width!=cfg.active_width||
     request.conversion.scalars.active_height!=cfg.active_height||
     request.conversion.scalars.allocation_width!=cfg.allocation_width||
     request.conversion.scalars.allocation_height!=cfg.allocation_height)
    return refuse("private_evaluation_extent_contract_mismatch");

  if(!owner.BeginEvaluation(lease,request.view_generation))
    return refuse("private_evaluation_slot_order_refused");

  auto* allocator=reinterpret_cast<ID3D12CommandAllocator*>(owned->eval_allocator.native);
  auto* list=reinterpret_cast<ID3D12GraphicsCommandList*>(owned->eval_list.native);
  if(!allocator||!list)return refuse("private_evaluation_native_list_missing",true);
  if(FAILED(allocator->Reset()))return refuse("private_evaluation_allocator_reset_failed",true);
  if(FAILED(list->Reset(allocator,nullptr)))return refuse("private_evaluation_list_reset_failed",true);

  // From this point the list may contain GPU work. Any later failure must not be
  // discarded or reused silently.
  result.requires_submission=true;

  const std::array<ID3D12Resource*,5> raw={
    reinterpret_cast<ID3D12Resource*>(owned->raw_color.native),
    reinterpret_cast<ID3D12Resource*>(owned->raw_depth.native),
    reinterpret_cast<ID3D12Resource*>(owned->raw_motion.native),
    reinterpret_cast<ID3D12Resource*>(owned->raw_view.native),
    reinterpret_cast<ID3D12Resource*>(owned->raw_pixel.native)};
  const std::array<ID3D12Resource*,3> converted={
    reinterpret_cast<ID3D12Resource*>(owned->converted_color.native),
    reinterpret_cast<ID3D12Resource*>(owned->converted_depth.native),
    reinterpret_cast<ID3D12Resource*>(owned->converted_motion.native)};
  auto* output=reinterpret_cast<ID3D12Resource*>(owned->output.native);
  for(auto* resource:raw) {
    if(!resource)return refuse("private_evaluation_raw_resource_missing",true);
    PrivateTransition(list,resource,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
  }
  for(auto* resource:converted) {
    if(!resource)return refuse("private_evaluation_converted_resource_missing",true);
    PrivateTransition(list,resource,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
  }
  if(!output)return refuse("private_evaluation_output_resource_missing",true);

  if(!conversion_backend.Record(list,lease.slot,*owned,request.conversion)) {
    result.refusal="private_evaluation_conversion_record_failed";
    result.quarantine_required=true;
    if(SUCCEEDED(list->Close()))result.list_closed=true;
    else result.refusal="private_evaluation_conversion_failed_and_close_failed";
    return result;
  }
  result.conversion_recorded=true;

  // Conversion inputs are no longer needed. Restore the raw copy destinations,
  // publish converted UAV writes as shader-readable, and prepare the DLSS output.
  for(auto* resource:raw)
    PrivateTransition(list,resource,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
  for(auto* resource:converted)
    PrivateTransition(list,resource,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
  PrivateTransition(list,output,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

  EvaluationFrame frame;
  frame.color=converted[0];frame.depth=converted[1];frame.motion=converted[2];frame.output=output;
  frame.jitter_x=request.conversion.scalars.jitter_x;frame.jitter_y=request.conversion.scalars.jitter_y;
  frame.pre_exposure=request.pre_exposure;frame.exposure_scale=request.exposure_scale;frame.frame_ms=request.frame_ms;
  frame.reset=request.reset;frame.jitter_proven=request.conversion.scalars.jitter_proven;

  if(!ngx_backend.Record(list,owned->eval_list.generation,frame)) {
    result.refusal="private_evaluation_NGX_record_failed";
    result.quarantine_required=true;
    // The SDK contract cannot be assumed after a failed call. Do not emit any
    // post-NGX state restoration based on success-only guarantees.
    if(SUCCEEDED(list->Close()))result.list_closed=true;
    else result.refusal="private_evaluation_NGX_failed_and_close_failed";
    return result;
  }
  result.sdk_succeeded=true;

  // Pinned DLSS guide section 3.4: successful Evaluate returns inputs/output in
  // NON_PIXEL_SHADER_RESOURCE / UNORDERED_ACCESS. Return addon-owned resources
  // to the slot baseline so the next retired generation has one known start.
  for(auto* resource:converted)
    PrivateTransition(list,resource,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COMMON);
  PrivateTransition(list,output,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON);

  // Optional full-resolution post replay must follow a successful NGX call,
  // after the output returned to COMMON. If the tail refuses, submit/quarantine
  // the uncertain private work; never discard the original game submission.
  if(native_post) {
    if(!native_post->Record(list,lease.slot,*owned,request)) {
      result.refusal="private_evaluation_native_post_record_failed";
      result.quarantine_required=true;
      if(SUCCEEDED(list->Close()))result.list_closed=true;
      else result.refusal="private_evaluation_native_post_failed_and_close_failed";
      return result;
    }
    result.native_post_recorded=true;
  }

  // A separate-owned READBACK buffer is filled before closing/submitting this
  // command list. Thus the existing evaluation fence covers its copy as well.
  if(readback) {
    if(!readback->Record(list,lease.slot,*owned,cfg)) {
      result.refusal="private_evaluation_readback_record_failed";
      result.quarantine_required=true;
      if(SUCCEEDED(list->Close()))result.list_closed=true;
      else result.refusal="private_evaluation_readback_failed_and_close_failed";
      return result;
    }
    result.readback_recorded=true;
  }
  if(FAILED(list->Close()))
    return refuse("private_evaluation_list_close_failed",true);
  result.list_closed=true;result.refusal.clear();return result;
}


// Small pinned-format ROI sampler. Buffers are addon-owned READBACK heaps, never
// attached to game command state. Created lazily only by explicit DLSS opt-in.
// COM buffers intentionally survive resident destruction if device state is
// uncertain; there is no destructor-side unsynchronized GPU cleanup.
class D3D12PrivateOutputReadback final:public PrivateOutputReadbackBackend {
 public:
  explicit D3D12PrivateOutputReadback(ID3D12Device* device,
      DXGI_FORMAT format=DXGI_FORMAT_R16G16B16A16_FLOAT):device_(device),format_(format){}
  static constexpr uint32_t BytesPerPixel(DXGI_FORMAT format) noexcept {
    return format==DXGI_FORMAT_R16G16B16A16_FLOAT?8u:
      (format==DXGI_FORMAT_R8G8B8A8_UNORM||format==DXGI_FORMAT_R11G11B10_FLOAT||format==DXGI_FORMAT_R10G10B10A2_UNORM)?4u:0u;
  }
  bool Record(ID3D12GraphicsCommandList* list,size_t slot,const OwnedTextureSet& owned,
              const PrivateOwnerConfig& cfg) noexcept override {
    if(!device_||!list||!BytesPerPixel(format_)||slot>=slots_.size()||!cfg.Valid()||
       cfg.output_width>16384||cfg.output_height>16384||
       !owned.output.Valid()||slots_[slot].pending)return false;
    auto* output=reinterpret_cast<ID3D12Resource*>(owned.output.native);
    if(!output)return false;
    const auto desc=output->GetDesc();
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||
       desc.Width!=cfg.output_width||desc.Height!=cfg.output_height||
       desc.Format!=format_||
       desc.SampleDesc.Count!=1||desc.MipLevels!=1||desc.DepthOrArraySize!=1)
      return false;
    auto& slot_data=slots_[slot];
    if(!slot_data.buffer) {
      D3D12_RESOURCE_DESC buffer{};
      buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;buffer.Width=kBytes;
      buffer.Height=1;buffer.DepthOrArraySize=1;buffer.MipLevels=1;
      buffer.Format=DXGI_FORMAT_UNKNOWN;buffer.SampleDesc.Count=1;
      buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
      D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
      heap.CreationNodeMask=1;heap.VisibleNodeMask=1;
      ID3D12Resource* created=nullptr;
      if(FAILED(device_->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,
          &buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,
          __uuidof(ID3D12Resource),reinterpret_cast<void**>(&created)))||!created)return false;
      slot_data.buffer=created; // held through all in-flight/uncertain work
    }
    const uint32_t width=std::min<uint32_t>(16,cfg.output_width);
    const uint32_t height=std::min<uint32_t>(16,cfg.output_height);
    const uint32_t x=(cfg.output_width-width)/2,y=(cfg.output_height-height)/2;
    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource=output;src.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;src.SubresourceIndex=0;
    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource=slot_data.buffer;dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Offset=0;
    dst.PlacedFootprint.Footprint.Format=format_;
    dst.PlacedFootprint.Footprint.Width=width;
    dst.PlacedFootprint.Footprint.Height=height;
    dst.PlacedFootprint.Footprint.Depth=1;
    dst.PlacedFootprint.Footprint.RowPitch=kPitch;
    const D3D12_BOX box{x,y,0,x+width,y+height,1};
    PrivateTransition(list,output,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->CopyTextureRegion(&dst,0,0,0,&src,&box);
    PrivateTransition(list,output,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COMMON);
    slot_data.output_generation=owned.output.generation;
    slot_data.x=x;slot_data.y=y;slot_data.width=width;slot_data.height=height;
    slot_data.last_consumed=false;slot_data.pending=true;return true;
  }
  bool Consume(size_t slot,uint64_t generation,PrivateOutputPixelSample& result) noexcept override {
    result={};
    if(slot>=slots_.size())return false;
    auto& s=slots_[slot];
    if(!s.pending||!s.buffer||!generation||generation!=s.output_generation)return false;
    const D3D12_RANGE read_range{0,kBytes};
    void* mapped=nullptr;
    if(FAILED(s.buffer->Map(0,&read_range,&mapped))||!mapped)return false;
    const auto* bytes=static_cast<const uint8_t*>(mapped);
    s.last_bytes.fill(0);
    uint64_t hash=14695981039346656037ull;uint32_t nonzero=0;
    for(uint32_t row=0;row<s.height;++row)
      for(uint32_t j=0;j<s.width*BytesPerPixel(format_);++j) {
        const uint8_t value=bytes[row*kPitch+j];
        s.last_bytes[row*kPitch+j]=value;
        hash=(hash^value)*1099511628211ull;
        nonzero+=value!=0;
      }
    const D3D12_RANGE write_range{0,0};
    s.buffer->Unmap(0,&write_range);
    result={hash,s.x,s.y,s.width,s.height,s.width*s.height,nonzero,true};
    s.last_consumed=true;s.pending=false;s.output_generation=0;
    return true;
  }
  bool CopyLastConsumedBytes(size_t slot,std::span<uint8_t> destination)const noexcept {
    if(slot>=slots_.size()||!slots_[slot].last_consumed||destination.size()!=kBytes)return false;
    std::copy(slots_[slot].last_bytes.begin(),slots_[slot].last_bytes.end(),destination.begin());return true;
  }
  bool LastConsumedHasFiniteHdrRgb(size_t slot) const noexcept {
    if(slot>=slots_.size()||format_!=DXGI_FORMAT_R16G16B16A16_FLOAT)return false;
    const auto& s=slots_[slot];
    if(!s.last_consumed)return false;
    bool nonzero=false;
    for(uint32_t y=0;y<s.height;++y)for(uint32_t x=0;x<s.width;++x)for(uint32_t c=0;c<3;++c) {
      const auto offset=y*kPitch+x*8+c*2;
      const uint16_t bits=uint16_t(s.last_bytes[offset])|(uint16_t(s.last_bytes[offset+1])<<8);
      if((bits&0x7c00u)==0x7c00u)return false;
      nonzero|=(bits&0x7fffu)!=0;
    }
    return nonzero;
  }
  // Caller proves successful original Reset AND no execution of this recording.
  // An unacknowledged/unknown submit must quarantine instead of using this.
  void DiscardUnsubmittedRecordingAfterReset()noexcept {
    for(auto& slot:slots_){slot.pending=false;slot.output_generation=0;slot.last_consumed=false;}
  }
  // Caller has proved recording retirement and final fence completion. Never
  // release a pending readback or infer GPU completion from this CPU helper.
  bool ReleaseRetiredResources()noexcept {
    for(const auto& slot:slots_)if(slot.pending)return false;
    for(auto& slot:slots_){if(slot.buffer){slot.buffer->Release();slot.buffer=nullptr;}slot.last_consumed=false;}
    return true;
  }
 private:
  static constexpr uint32_t kPitch=256,kBytes=16*kPitch;
  struct Slot {
    ID3D12Resource* buffer=nullptr;
    uint64_t output_generation=0;
    uint32_t x=0,y=0,width=0,height=0;
    bool pending=false,last_consumed=false;
    std::array<uint8_t,kBytes> last_bytes{};
  };
  ID3D12Device* device_=nullptr;DXGI_FORMAT format_=DXGI_FORMAT_UNKNOWN;
  std::array<Slot,PrivateOwner::kSlots> slots_{};
};

} // namespace bl3::ngx::private_output




