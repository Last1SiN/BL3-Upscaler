#pragma once

#include "../native_device_identity.hpp"
#include "native_compute_taau_contract.hpp"
#include <d3d12.h>
#include <wrl/client.h>

namespace bl3::ngx::private_output {

// One slot owned by the producer and both readers. The caller retains this
// object and the two snapshots through all executions and their last fence.
// RecordClear is queued before the readers, even when the producer is absent.
class ComputeTaauUploadGuard final {
 public:
  ComputeTaauUploadGuard()=default;
  ComputeTaauUploadGuard(const ComputeTaauUploadGuard&)=delete;
  ComputeTaauUploadGuard& operator=(const ComputeTaauUploadGuard&)=delete;

  bool Open(ID3D12Device* device,std::span<const uint8_t> shader,
      std::span<const uint8_t> b0,std::span<const uint8_t> b1) {
    if(!device||permit_||shader.size()<32||std::memcmp(shader.data(),"DXBC",4)||
       b0.size()!=kComputeTaauConstantsBytes||
       (b1.size()!=kComputeTaauViewBytes&&b1.size()!=kComputeTaauEngineViewBytes))return false;
    D3D12_ROOT_PARAMETER params[7]{};
    for(UINT i=0;i<5;++i){params[i].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;params[i].Descriptor.ShaderRegister=i;}
    params[5].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
    params[6].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;params[6].Constants={0,0,2};
    const D3D12_ROOT_SIGNATURE_DESC signature{7,params,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    using Microsoft::WRL::ComPtr;
    ComPtr<ID3DBlob> serialized;
    ComPtr<ID3D12RootSignature> root;
    ComPtr<ID3D12PipelineState> pipeline;
    if(FAILED(D3D12SerializeRootSignature(&signature,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,nullptr))||
       FAILED(device->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),IID_PPV_ARGS(&root))))return false;
    D3D12_COMPUTE_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature=root.Get();desc.CS={shader.data(),shader.size()};
    if(FAILED(device->CreateComputePipelineState(&desc,IID_PPV_ARGS(&pipeline))))return false;
    const auto buffer=[&](UINT64 bytes,D3D12_HEAP_TYPE heap_type,D3D12_RESOURCE_STATES state,D3D12_RESOURCE_FLAGS flags) {
      const D3D12_HEAP_PROPERTIES heap{heap_type,D3D12_CPU_PAGE_PROPERTY_UNKNOWN,D3D12_MEMORY_POOL_UNKNOWN,1,1};
      const D3D12_RESOURCE_DESC resource{D3D12_RESOURCE_DIMENSION_BUFFER,0,bytes,1,1,1,DXGI_FORMAT_UNKNOWN,{1,0},D3D12_TEXTURE_LAYOUT_ROW_MAJOR,flags};
      ComPtr<ID3D12Resource> out;
      if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&resource,state,nullptr,IID_PPV_ARGS(&out))))out.Reset();
      return out;
    };
    auto reference=buffer(kAdmissionOffset+8,D3D12_HEAP_TYPE_UPLOAD,D3D12_RESOURCE_STATE_GENERIC_READ,D3D12_RESOURCE_FLAG_NONE);
    auto permit=buffer(8,D3D12_HEAP_TYPE_DEFAULT,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
    if(!reference||!permit)return false;
    device_=device;root_=std::move(root);pipeline_=std::move(pipeline);
    reference_=std::move(reference);permit_=std::move(permit);view_bytes_=static_cast<uint32_t>(b1.size());
    return RefreshAfterFence(b0,b1);
  }

  // Only for the original owner after all readers have retired.
  bool RefreshAfterFence(std::span<const uint8_t> b0,std::span<const uint8_t> b1) noexcept {
    if(!reference_||admitted_||b0.size()!=kComputeTaauConstantsBytes||b1.size()!=view_bytes_)return false;
    void* mapped=nullptr;const D3D12_RANGE reads{};
    if(FAILED(reference_->Map(0,&reads,&mapped))||!mapped)return false;
    auto* bytes=static_cast<uint8_t*>(mapped);
    std::memcpy(bytes,b0.data(),b0.size());std::memcpy(bytes+kB1Offset,b1.data(),b1.size());
    std::memset(bytes+kZeroOffset,0,16);
    const D3D12_RANGE writes{0,kAdmissionOffset+8};reference_->Unmap(0,&writes);
    return true;
  }

  bool RecordClear(ID3D12GraphicsCommandList* list) const noexcept {
    if(!permit_||!list||list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||!SameDevice(*list))return false;
    Transition(*list,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
    list->CopyBufferRegion(permit_.Get(),0,reference_.Get(),kZeroOffset,8);
    Transition(*list,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
    return true;
  }
  // Both owned snapshots are already NON_PIXEL_SHADER_RESOURCE and the
  // dedicated permit is COMMON. The caller orders this behind successful NGX
  // recording and restores command bindings before any original command.
  bool RecordCompare(ID3D12GraphicsCommandList* list,ID3D12Resource* b0,ID3D12Resource* b1,
      ID3D12Resource* capture=nullptr) const noexcept {
    return RecordCompareAt(list,b0,b1,capture,{},false);
  }
  // The original reopened dispatch uses these exact UPLOAD addresses.
  // Recheck them in the owned prefix and preserve any earlier GPU refusal.
  // One owned list, no prior permit. The buffers can share an upload page.
  // The gate owns the predicate through the original stock recording.
  // Called before recording on a fresh or fence-retired evaluation only.
  bool BindEngineLatch(ID3D12Resource* latch) noexcept {
    if(!permit_||admitted_||!latch||!SameDevice(*latch))return false;
    const auto d=latch->GetDesc();
    if(d.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER||d.Width!=8||
       !(d.Flags&D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS))return false;
    permit_=latch;
    return true;
  }
  bool RecordEngineCompare(ID3D12GraphicsCommandList* list,ID3D12Resource* b0,ID3D12Resource* b1,
      std::array<uint64_t,2> offsets) const noexcept {
    const auto upload=[](ID3D12Resource* r) {
      D3D12_HEAP_PROPERTIES heap{};D3D12_HEAP_FLAGS flags{};
      return r&&SUCCEEDED(r->GetHeapProperties(&heap,&flags))&&heap.Type==D3D12_HEAP_TYPE_UPLOAD&&
        !(flags&(D3D12_HEAP_FLAG_SHARED|D3D12_HEAP_FLAG_SHARED_CROSS_ADAPTER));
    };
    if(!upload(b0)||!upload(b1))return false;
    if(b0==b1&&(offsets[0]<offsets[1]?offsets[1]-offsets[0]<kComputeTaauConstantsBytes:
       offsets[0]-offsets[1]<view_bytes_))return false;
    return RecordCompareAt(list,b0,b1,nullptr,offsets,false,true);
  }
  D3D12_GPU_VIRTUAL_ADDRESS ReferenceB0()const noexcept{return reference_->GetGPUVirtualAddress();}
  bool RecordCompareReopenedUpload(ID3D12GraphicsCommandList* list,ID3D12Resource* b0,ID3D12Resource* b1,
      std::array<uint64_t,2> offsets) const noexcept {
    const auto upload=[](ID3D12Resource* resource) {
      D3D12_HEAP_PROPERTIES properties{};D3D12_HEAP_FLAGS flags{};
      return resource&&SUCCEEDED(resource->GetHeapProperties(&properties,&flags))&&
        properties.Type==D3D12_HEAP_TYPE_UPLOAD&&!(flags&(D3D12_HEAP_FLAG_SHARED|D3D12_HEAP_FLAG_SHARED_CROSS_ADAPTER));
    };
    if(!upload(b0)||!upload(b1)||!RecordCompareAt(list,b0,b1,nullptr,offsets,true))return false;
    Transition(*list,D3D12_RESOURCE_STATE_PREDICATION,D3D12_RESOURCE_STATE_COMMON);
    return true;
  }
 private:
  bool RecordCompareAt(ID3D12GraphicsCommandList* list,ID3D12Resource* b0,ID3D12Resource* b1,
      ID3D12Resource* capture,std::array<uint64_t,2> offsets,bool require_prior,bool engine=false) const noexcept {
    if(!permit_||!list||list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||!SameDevice(*list)||
       (!require_prior&&!engine&&b0==b1)||!Snapshot(b0,kComputeTaauConstantsBytes,offsets[0])||
       !Snapshot(b1,view_bytes_,offsets[1])||(capture&&!Snapshot(capture,4)))return false;
    Transition(*list,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    list->SetPipelineState(pipeline_.Get());list->SetComputeRootSignature(root_.Get());
    list->SetComputeRootShaderResourceView(0,b0->GetGPUVirtualAddress()+offsets[0]);
    list->SetComputeRootShaderResourceView(1,b1->GetGPUVirtualAddress()+offsets[1]);
    const auto address=reference_->GetGPUVirtualAddress();
    list->SetComputeRootShaderResourceView(2,address);
    list->SetComputeRootShaderResourceView(3,address+kB1Offset);
    list->SetComputeRootShaderResourceView(4,capture?capture->GetGPUVirtualAddress():address+kZeroOffset);
    list->SetComputeRootUnorderedAccessView(5,permit_->GetGPUVirtualAddress());
    const std::array<UINT,2> options{view_bytes_/16,(capture?1u:0u)|(require_prior?2u:0u)};
    list->SetComputeRoot32BitConstants(6,static_cast<UINT>(options.size()),options.data(),0);
    list->Dispatch(1,1,1);
    Transition(*list,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_PREDICATION);
    return true;
  }
 public:
  ID3D12Resource* Permit()const noexcept{return permit_.Get();}
  D3D12_GPU_VIRTUAL_ADDRESS ViewReference()const noexcept{return reference_->GetGPUVirtualAddress()+kB1Offset;}
  void ClearCaptureMarker(ID3D12GraphicsCommandList& list,ID3D12Resource* capture)const noexcept {
    list.CopyBufferRegion(capture,0,reference_.Get(),kZeroOffset,8);
  }
  // Initialize the permit to zero at the first reader whenever submission was
  // not admitted. This also covers an absent producer on the first use. The
  // caller may set admission once, before the first exact owner-queue submit,
  // and never CPU-write this upload range again while readers are recorded.
  bool AdmitReaders() noexcept {
    if(!reference_||admitted_)return false;
    void* mapped=nullptr;const D3D12_RANGE empty{};
    if(FAILED(reference_->Map(0,&empty,&mapped))||!mapped)return false;
    constexpr uint64_t one=1;
    std::memcpy(static_cast<uint8_t*>(mapped)+kAdmissionOffset,&one,sizeof(one));
    const D3D12_RANGE written{kAdmissionOffset,kAdmissionOffset+8};
    reference_->Unmap(0,&written);
    admitted_=true;return true;
  }
  void BeginReader(ID3D12GraphicsCommandList& list,bool graphics) const noexcept {
    if(!graphics){Transition(list,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PREDICATION);return;}
    list.SetPredication(reference_.Get(),kAdmissionOffset,D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
    Transition(list,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
    list.CopyBufferRegion(permit_.Get(),0,reference_.Get(),kZeroOffset,8);
    list.SetPredication(nullptr,0,D3D12_PREDICATION_OP_EQUAL_ZERO);
    Transition(list,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_PREDICATION);
  }
  void EndReader(ID3D12GraphicsCommandList& list,bool graphics) const noexcept {
    if(graphics){Transition(list,D3D12_RESOURCE_STATE_PREDICATION,D3D12_RESOURCE_STATE_COMMON);return;}
    Transition(list,D3D12_RESOURCE_STATE_PREDICATION,D3D12_RESOURCE_STATE_COPY_DEST);
    list.CopyBufferRegion(permit_.Get(),0,reference_.Get(),kZeroOffset,8);
    Transition(list,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
  }
  // Optional diagnostic readback. Preserve the consumer-facing state.
  bool RecordReadback(ID3D12GraphicsCommandList* list,ID3D12Resource* result,uint64_t offset) const noexcept {
    if(!permit_||!list||!result||!SameDevice(*list)||!SameDevice(*result)||(offset&7u))return false;
    const auto desc=result->GetDesc();
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER||offset>desc.Width||desc.Width-offset<8)return false;
    Transition(*list,D3D12_RESOURCE_STATE_PREDICATION,D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->CopyBufferRegion(result,offset,permit_.Get(),0,8);
    Transition(*list,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PREDICATION);
    return true;
  }

 private:
  bool Snapshot(ID3D12Resource* resource,UINT64 bytes,UINT64 offset=0) const noexcept {
    if(!resource||resource==reference_.Get()||resource==permit_.Get()||!resource->GetGPUVirtualAddress())return false;
    const auto desc=resource->GetDesc();
    return desc.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER&&!(offset&15)&&offset<=desc.Width&&
      bytes<=desc.Width-offset&&offset<=UINT64_MAX-resource->GetGPUVirtualAddress()&&SameDevice(*resource);
  }
  bool SameDevice(ID3D12DeviceChild& object) const noexcept {
    Microsoft::WRL::ComPtr<ID3D12Device> owner;
    return SUCCEEDED(object.GetDevice(IID_PPV_ARGS(&owner)))&&
      MatchesOriginalD3D12Device(owner.Get(),reinterpret_cast<uint64_t>(device_.Get()));
  }
  void Transition(ID3D12GraphicsCommandList& list,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)const noexcept {
    D3D12_RESOURCE_BARRIER barrier{};barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={permit_.Get(),0,before,after};list.ResourceBarrier(1,&barrier);
  }
  static constexpr size_t kB1Offset=1024,kZeroOffset=kB1Offset+kComputeTaauEngineViewBytes,kAdmissionOffset=kZeroOffset+8;
  Microsoft::WRL::ComPtr<ID3D12Device> device_;
  Microsoft::WRL::ComPtr<ID3D12RootSignature> root_;
  Microsoft::WRL::ComPtr<ID3D12PipelineState> pipeline_;
  Microsoft::WRL::ComPtr<ID3D12Resource> reference_,permit_;
  uint32_t view_bytes_=0;
  bool admitted_=false;
};

// A verdict alone cannot grant access. The bridge copies it in the same
// native Execute array as the reader. A prior execution permanently sets the
// latch buffer, even when that first execution was outside our coverage.
class ComputeTaauReaderPermit final {
 public:
  bool Open(ID3D12Device& device) noexcept {
    if(bits_)return false;
    const D3D12_RESOURCE_DESC desc{D3D12_RESOURCE_DIMENSION_BUFFER,0,16,1,1,1,DXGI_FORMAT_UNKNOWN,
      {1,0},D3D12_TEXTURE_LAYOUT_ROW_MAJOR,D3D12_RESOURCE_FLAG_NONE};
    D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT,D3D12_CPU_PAGE_PROPERTY_UNKNOWN,D3D12_MEMORY_POOL_UNKNOWN,1,1};
    if(FAILED(device.CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&bits_))))return false;
    if(FAILED(device.CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&latch_))))return false;
    heap.Type=D3D12_HEAP_TYPE_UPLOAD;
    if(FAILED(device.CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&values_))))return false;
    heap.Type=D3D12_HEAP_TYPE_READBACK;
    if(FAILED(device.CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&proof_))))return false;
    void* mapped=nullptr;const D3D12_RANGE empty{};
    if(FAILED(values_->Map(0,&empty,&mapped))||!mapped)return false;
    constexpr std::array<uint64_t,2> values{0,1};
    std::memcpy(mapped,values.data(),sizeof(values));values_->Unmap(0,nullptr);
    return true;
  }
  bool Ready() const noexcept{return bits_&&latch_&&values_&&proof_;}
  ID3D12Resource* Permit() const noexcept{return bits_.Get();}
  void Initialize(ID3D12GraphicsCommandList& list) const noexcept {
    Transition(list,bits_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
    Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
    list.CopyBufferRegion(bits_.Get(),0,values_.Get(),0,8);
    list.CopyBufferRegion(latch_.Get(),0,values_.Get(),0,8);
    list.CopyBufferRegion(latch_.Get(),kHistoryOffset,values_.Get(),0,8);
    list.CopyBufferRegion(proof_.Get(),0,values_.Get(),0,8);
    Transition(list,bits_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
    Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
  }
  void Publish(ID3D12GraphicsCommandList& list,ID3D12Resource* verdict) const noexcept {
    Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PREDICATION);
    list.SetPredication(latch_.Get(),0,D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
    Transition(list,bits_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
    Transition(list,verdict,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE);
    list.CopyBufferRegion(bits_.Get(),0,verdict,0,8);
    list.SetPredication(nullptr,0,D3D12_PREDICATION_OP_EQUAL_ZERO);
    Transition(list,bits_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
    Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_PREDICATION,D3D12_RESOURCE_STATE_COMMON);
    Transition(list,verdict,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COMMON);
  }
  void EnableCapture(ID3D12GraphicsCommandList& list)const noexcept {
    Transition(list,bits_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
    list.CopyBufferRegion(bits_.Get(),0,values_.Get(),8,8);
    Transition(list,bits_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
  }
  void PublishCopiedOutput(ID3D12GraphicsCommandList& list) const noexcept {
    Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PREDICATION);
    list.SetPredication(latch_.Get(),0,D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
    EnableCapture(list);
    list.SetPredication(nullptr,0,D3D12_PREDICATION_OP_EQUAL_ZERO);
    Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_PREDICATION,D3D12_RESOURCE_STATE_COMMON);
  }
  void BeginCapture(ID3D12GraphicsCommandList& list)const noexcept {
    Transition(list,bits_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PREDICATION);
    list.SetPredication(bits_.Get(),0,D3D12_PREDICATION_OP_EQUAL_ZERO);
  }
  void EndCapture(ID3D12GraphicsCommandList& list)const noexcept {
    list.SetPredication(nullptr,0,D3D12_PREDICATION_OP_EQUAL_ZERO);
    Transition(list,bits_.Get(),D3D12_RESOURCE_STATE_PREDICATION,D3D12_RESOURCE_STATE_COPY_DEST);
    list.CopyBufferRegion(bits_.Get(),0,values_.Get(),0,8);
    Transition(list,bits_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
  }
  void BeginReader(ID3D12GraphicsCommandList& list,bool graphics) const noexcept {
    if(graphics) {
      Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
      list.CopyBufferRegion(latch_.Get(),0,values_.Get(),8,8);
      Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
    }
    Transition(list,bits_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PREDICATION);
  }
  void EndReader(ID3D12GraphicsCommandList& list,bool graphics) const noexcept {
    if(graphics){Transition(list,bits_.Get(),D3D12_RESOURCE_STATE_PREDICATION,D3D12_RESOURCE_STATE_COMMON);return;}
    Consume(list,false);
  }
  void BeginProducer(ID3D12GraphicsCommandList& list) const noexcept {
    Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
    list.CopyBufferRegion(latch_.Get(),0,values_.Get(),8,8);
    list.CopyBufferRegion(latch_.Get(),kHistoryOffset,values_.Get(),0,8);
    Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
    Transition(list,bits_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PREDICATION);
  }
  void EndProducer(ID3D12GraphicsCommandList& list) const noexcept {Consume(list,true);}

  // The terminal consumes the bit even on replay. A later execution of the
  // terminal alone cannot erase fresh stock history from the same surface.
  template<class Scrub>
  void RecordHistoryScrub(ID3D12GraphicsCommandList& list,Scrub&& scrub) const noexcept {
    static_assert(noexcept(scrub()));
    Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PREDICATION);
    list.SetPredication(latch_.Get(),kHistoryOffset,D3D12_PREDICATION_OP_EQUAL_ZERO);
    scrub();
    list.SetPredication(nullptr,0,D3D12_PREDICATION_OP_EQUAL_ZERO);
    Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_PREDICATION,D3D12_RESOURCE_STATE_COPY_DEST);
    list.CopyBufferRegion(latch_.Get(),kHistoryOffset,values_.Get(),0,8);
    Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
  }

  // Queue after the exact predecessor producer on the same DIRECT queue.
  // Bind the verified original table in warm() and an owned cold table/CBV
  // in cold(). Both callbacks record only binds and Dispatch; restore native
  // roots afterwards. Do not use this bit for an unrelated output epoch.
  template<class Warm,class Cold>
  void RecordStockRestart(ID3D12GraphicsCommandList& list,Warm&& warm,Cold&& cold) const noexcept {
    static_assert(noexcept(warm())&&noexcept(cold()));
    Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PREDICATION);
    list.SetPredication(latch_.Get(),kHistoryOffset,D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
    warm();
    list.SetPredication(latch_.Get(),kHistoryOffset,D3D12_PREDICATION_OP_EQUAL_ZERO);
    cold();
    list.SetPredication(nullptr,0,D3D12_PREDICATION_OP_EQUAL_ZERO);
    Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_PREDICATION,D3D12_RESOURCE_STATE_COMMON);
  }
  bool ReadSelected() const noexcept {
    const D3D12_RANGE read{0,8},empty{};void* data=nullptr;
    if(!proof_||FAILED(proof_->Map(0,&read,&data))||!data)return false;
    uint64_t value=0;std::memcpy(&value,data,8);proof_->Unmap(0,&empty);
    return value==1;
  }
 private:
  static constexpr UINT64 kHistoryOffset=8;
  void Consume(ID3D12GraphicsCommandList& list,bool history) const noexcept {
    if(history)Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
    list.SetPredication(bits_.Get(),0,D3D12_PREDICATION_OP_EQUAL_ZERO);
    list.CopyBufferRegion(proof_.Get(),0,values_.Get(),8,8);
    if(history)list.CopyBufferRegion(latch_.Get(),kHistoryOffset,values_.Get(),8,8);
    list.SetPredication(nullptr,0,D3D12_PREDICATION_OP_EQUAL_ZERO);
    if(history)Transition(list,latch_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
    Transition(list,bits_.Get(),D3D12_RESOURCE_STATE_PREDICATION,D3D12_RESOURCE_STATE_COPY_DEST);
    list.CopyBufferRegion(bits_.Get(),0,values_.Get(),0,8);
    Transition(list,bits_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
  }
  static void Transition(ID3D12GraphicsCommandList& list,ID3D12Resource* resource,
      D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) noexcept {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition={resource,0,before,after};list.ResourceBarrier(1,&barrier);
  }
  Microsoft::WRL::ComPtr<ID3D12Resource> bits_,latch_,values_,proof_;
};
} // namespace bl3::ngx::private_output
