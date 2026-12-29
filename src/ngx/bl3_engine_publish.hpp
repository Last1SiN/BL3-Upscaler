#pragma once
#include "bl3_taau_frame_uploads.hpp"
#include "private_output/compute_taau_upload_guard_native.hpp"

namespace bl3::ngx {
// One gate per isolated stock recording. Keep the two buffers resident
// for as long as BL3 can replay that recording, even after an aborted split.
// Every list independently enters and leaves the latch in COMMON.
class EngineStockGate final {
  template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
  Ptr<ID3D12Resource> zero_,latch_,statistics_;
  Ptr<ID3D12QueryHeap> queries_;
  ID3D12GraphicsCommandList* stock_=nullptr;
  bool ended_=false,consumed_=false,measured_=true;
  void Move(ID3D12GraphicsCommandList* list,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after)const {
    D3D12_RESOURCE_BARRIER b{};
    b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition={latch_.Get(),0,before,after};
    list->ResourceBarrier(1,&b);
  }
  void Store(ID3D12GraphicsCommandList* list,ID3D12Resource* src,D3D12_RESOURCE_STATES prior)const {
    Move(list,prior,D3D12_RESOURCE_STATE_COPY_DEST);
    list->CopyBufferRegion(latch_.Get(),0,src,0,8);
    Move(list,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
  }
 public:
  bool Initialize(ID3D12GraphicsCommandList* prefix) noexcept {
    Ptr<ID3D12Device> device;
    if(!prefix||zero_||prefix->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||
       FAILED(prefix->GetDevice(IID_PPV_ARGS(&device))))return false;
    D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_UPLOAD,D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
      D3D12_MEMORY_POOL_UNKNOWN,1,1};
    const D3D12_RESOURCE_DESC desc{D3D12_RESOURCE_DIMENSION_BUFFER,0,8,1,1,1,DXGI_FORMAT_UNKNOWN,
      {1,0},D3D12_TEXTURE_LAYOUT_ROW_MAJOR,D3D12_RESOURCE_FLAG_NONE};
    if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
       D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&zero_))))return false;
    const D3D12_RANGE none{},written{0,8};
    void* memory=nullptr;
    if(FAILED(zero_->Map(0,&none,&memory))||!memory)return false;
    std::memset(memory,0,8);
    zero_->Unmap(0,&written);
    heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    auto latch_desc=desc;
    latch_desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&latch_desc,
       D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&latch_))))return false;
    const D3D12_QUERY_HEAP_DESC query{D3D12_QUERY_HEAP_TYPE_PIPELINE_STATISTICS,1,0};
    heap.Type=D3D12_HEAP_TYPE_READBACK;
    auto readback=desc;
    readback.Width=sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS);
    if(FAILED(device->CreateQueryHeap(&query,IID_PPV_ARGS(&queries_)))||
       FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&readback,
         D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&statistics_))))return false;
    Store(prefix,zero_.Get(),D3D12_RESOURCE_STATE_COMMON);
    return true;
  }
  // Called only after the queue fence covers the previous stock End and resolve.
  bool Rearm(ID3D12GraphicsCommandList* prefix) noexcept {
    Ptr<ID3D12Device> a,b;
    if(!ended_||!consumed_||!prefix||prefix->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||
       FAILED(prefix->GetDevice(IID_PPV_ARGS(&a)))||FAILED(latch_->GetDevice(IID_PPV_ARGS(&b)))||
       a.Get()!=b.Get())return false;
    stock_=nullptr;
    ended_=consumed_=false;
    Store(prefix,zero_.Get(),D3D12_RESOURCE_STATE_COMMON);
    return true;
  }
  bool Measured()const noexcept{return measured_;}
  bool Begin(ID3D12GraphicsCommandList* stock,bool measure=true) noexcept {
    if(!latch_||stock_||!stock)return false;
    stock_=stock;
    Move(stock,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_PREDICATION);
    measured_=measure;
    if(measured_)stock->BeginQuery(queries_.Get(),D3D12_QUERY_TYPE_PIPELINE_STATISTICS,0);
    stock->SetPredication(latch_.Get(),0,D3D12_PREDICATION_OP_NOT_EQUAL_ZERO);
    return true;
  }
  void End() noexcept {
    stock_->SetPredication(nullptr,0,D3D12_PREDICATION_OP_EQUAL_ZERO);
    if(measured_)stock_->EndQuery(queries_.Get(),D3D12_QUERY_TYPE_PIPELINE_STATISTICS,0);
    if(measured_)stock_->ResolveQueryData(queries_.Get(),D3D12_QUERY_TYPE_PIPELINE_STATISTICS,0,1,statistics_.Get(),0);
    Store(stock_,zero_.Get(),D3D12_RESOURCE_STATE_PREDICATION);
    ended_=true;
  }
  uint64_t NativeInvocationsAfterFence()const noexcept {
    const D3D12_RANGE read{0,sizeof(D3D12_QUERY_DATA_PIPELINE_STATISTICS)},none{};
    void* memory=nullptr;
    if(!measured_||!consumed_||FAILED(statistics_->Map(0,&read,&memory)))return UINT64_MAX;
    const auto value=memory?static_cast<D3D12_QUERY_DATA_PIPELINE_STATISTICS*>(memory)->CSInvocations:UINT64_MAX;
    statistics_->Unmap(0,&none);
    return value;
  }
  bool Matches(ID3D12CommandList* stock)const noexcept {return ended_&&!consumed_&&stock_==stock;}
  ID3D12Resource* Latch()const noexcept {return ended_&&!consumed_?latch_.Get():nullptr;}
  // The guard writes the same word that the stock packet tests. The
  // independently recorded prefix still clears it if insertion is refused.
  bool Resolve(ID3D12GraphicsCommandList* list,ID3D12Resource* result) noexcept {
    if(!Latch()||!result)return false;
    consumed_=true;
    Move(list,D3D12_RESOURCE_STATE_PREDICATION,D3D12_RESOURCE_STATE_COPY_SOURCE);
    list->CopyBufferRegion(result,0,latch_.Get(),0,8);
    Move(list,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COMMON);
    return true;
  }
};

// A single sealed dispatch. The caller owns a UAV destination, readable
// motion and NGX RGB, and retains them through the submission fence.
class EnginePublish final {
  template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
 public:
  ~EnginePublish() {
    if(mapped_) {
      const D3D12_RANGE none{};
      result_->Unmap(0,&none);
    }
  }
  bool Open(ID3D12Device* device,const FrameUploads& frame,ID3D12Resource* rgb,
      ID3D12Resource* velocity,ID3D12Resource* destination,std::span<const uint8_t> shader,
      std::span<const uint8_t> compare,bool retired=false) {
    if(!device||bool(heap_)!=retired||!frame.frame.Valid()||!rgb||!velocity||!destination||
       rgb==destination||velocity==destination||shader.empty())return false;
    for(auto* r:{rgb,velocity,destination}) {
      Ptr<ID3D12Device> owner;
      if(FAILED(r->GetDevice(IID_PPV_ARGS(&owner)))||owner.Get()!=device)return false;
      const auto d=r->GetDesc();
      const auto extent=r==velocity?frame.frame.backing:frame.frame.display;
      if(d.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||d.Width!=extent[0]||d.Height!=extent[1]||
         d.MipLevels!=1||d.DepthOrArraySize!=1||d.SampleDesc.Count!=1||
         d.Format!=(r==velocity?DXGI_FORMAT_R16G16B16A16_UNORM:DXGI_FORMAT_R16G16B16A16_FLOAT)||
         (r==destination?!(d.Flags&D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS):
          !!(d.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)))return false;
    }
    if(retired) {
      if(!recorded_||!result_||!guard_.RefreshAfterFence(frame.constants,frame.view))return false;
      recorded_=false;
    } else {
      if(!guard_.Open(device,compare,frame.constants,frame.view))return false;
      const D3D12_DESCRIPTOR_RANGE ranges[]{
        {D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,3,0,1},
        {D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,0,0,2}};
      D3D12_ROOT_PARAMETER params[2]{};
      params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      params[0].DescriptorTable={3,ranges};
      params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_CBV;
      D3D12_STATIC_SAMPLER_DESC sampler{};
      sampler.Filter=D3D12_FILTER_MIN_MAG_MIP_POINT;
      sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
      sampler.MaxAnisotropy=1;sampler.ComparisonFunc=D3D12_COMPARISON_FUNC_ALWAYS;
      sampler.MaxLOD=D3D12_FLOAT32_MAX;sampler.ShaderRegister=2;
      const D3D12_ROOT_SIGNATURE_DESC signature{2,params,1,&sampler,D3D12_ROOT_SIGNATURE_FLAG_NONE};
      Ptr<ID3DBlob> blob;
      if(FAILED(D3D12SerializeRootSignature(&signature,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr))||
         FAILED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root_))))return false;
      D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
      pipeline.pRootSignature=root_.Get();pipeline.CS={shader.data(),shader.size()};
      const D3D12_DESCRIPTOR_HEAP_DESC desc{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,3,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
      if(FAILED(device->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&pso_)))||
         FAILED(device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&heap_))))return false;
      const D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_READBACK,D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
        D3D12_MEMORY_POOL_UNKNOWN,1,1};
      const D3D12_RESOURCE_DESC result{D3D12_RESOURCE_DIMENSION_BUFFER,0,8,1,1,1,DXGI_FORMAT_UNKNOWN,
        {1,0},D3D12_TEXTURE_LAYOUT_ROW_MAJOR,D3D12_RESOURCE_FLAG_NONE};
      if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&result,
         D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&result_))))return false;
      const D3D12_RANGE read{0,8};
      if(FAILED(result_->Map(0,&read,&mapped_))||!mapped_)return false;
    }
    auto handle=heap_->GetCPUDescriptorHandleForHeapStart();
    const auto stride=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    device->CreateShaderResourceView(rgb,nullptr,handle);handle.ptr+=stride;
    device->CreateShaderResourceView(velocity,nullptr,handle);handle.ptr+=stride;
    device->CreateUnorderedAccessView(destination,nullptr,nullptr,handle);
    offsets_={frame.ranges[0].offset,frame.ranges[1].offset};
    extent_=frame.frame.display;
    return true;
  }
  bool Record(ID3D12GraphicsCommandList* list,ID3D12Resource* b0,ID3D12Resource* b1,EngineStockGate* gate=nullptr) noexcept {
    if(!heap_||std::exchange(recorded_,true)||(gate&&!guard_.BindEngineLatch(gate->Latch()))||
       !guard_.RecordEngineCompare(list,b0,b1,offsets_))return false;
    auto* heap=heap_.Get();
    list->SetDescriptorHeaps(1,&heap);
    list->SetComputeRootSignature(root_.Get());
    list->SetPipelineState(pso_.Get());
    list->SetComputeRootDescriptorTable(0,heap->GetGPUDescriptorHandleForHeapStart());
    list->SetComputeRootConstantBufferView(1,guard_.ReferenceB0());
    list->SetPredication(guard_.Permit(),0,D3D12_PREDICATION_OP_EQUAL_ZERO);
    list->Dispatch((extent_[0]+7)/8,(extent_[1]+7)/8,1);
    list->SetPredication(nullptr,0,D3D12_PREDICATION_OP_EQUAL_ZERO);
    return gate?gate->Resolve(list,result_.Get()):guard_.RecordReadback(list,result_.Get(),0);
  }
  // Called only after the submission fence completes. No image readback.
  bool Selected()const noexcept {
    if(!mapped_)return false;
    uint64_t value=0;
    std::memcpy(&value,mapped_,sizeof value);
    return value==1;
  }
 private:
  Ptr<ID3D12Resource> result_;
  void* mapped_=nullptr;
  private_output::ComputeTaauUploadGuard guard_;
  Ptr<ID3D12RootSignature> root_;
  Ptr<ID3D12PipelineState> pso_;
  Ptr<ID3D12DescriptorHeap> heap_;
  std::array<uint64_t,2> offsets_{};
  std::array<uint32_t,2> extent_{};
  bool recorded_=false;
};
} // namespace bl3::ngx
