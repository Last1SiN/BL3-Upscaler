#pragma once
// Native D3D12 conversion pipeline for addon-owned private resources.
// The caller supplies a precompiled cs_5_0 DXBC blob. No runtime HLSL compile,
// file I/O or game descriptor heap is used. One shader-visible heap contains one
// immutable-at-submit descriptor range per bounded private slot; owner fence
// retirement prevents a slot range from being overwritten while GPU-visible.
#include "evaluation_recorder_native.hpp"
#include "native_compute_taau_contract.hpp"
#include "../bl3_scene_frame.hpp"
#include "pixel_source_conversion_native.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <d3d12.h>

namespace bl3::ngx { class EngineEvaluation; }
namespace bl3::ngx::private_output {

class D3D12ConversionPipeline final:public ConversionRecordBackend {
 public:
  enum class InputLayout {pixel_taa,compute_taau,scene_view};
  static constexpr size_t kDescriptorsPerSlot=8;
  static constexpr size_t kDescriptorCount=PrivateOwner::kSlots*kDescriptorsPerSlot;

  D3D12ConversionPipeline()=default;
  D3D12ConversionPipeline(const D3D12ConversionPipeline&)=delete;
  D3D12ConversionPipeline& operator=(const D3D12ConversionPipeline&)=delete;
  ~D3D12ConversionPipeline()=default; // explicit Close only after slot retirement

  // Only immutable pipeline objects are shared. Each recording slot retains
  // its own descriptor heap and lease. The pinned controller owns the cache.
  struct SceneCache {
    ID3D12Device* device{};
    std::span<const uint8_t> shader{};
    ID3D12RootSignature* root{};
    ID3D12PipelineState* pipeline{};
    bool hit{};
  };
  inline static const SceneCache* scene_cache=nullptr;
  bool Open(ID3D12Device* device,std::span<const uint8_t> shader,InputLayout input=InputLayout::pixel_taa,
            SceneCache* prime=nullptr,D3D12_CACHED_PIPELINE_STATE cached={}) noexcept {
    if(open_||!device||device->GetNodeCount()!=1||shader.size()<32||
       std::memcmp(shader.data(),"DXBC",4)!=0)return false;
    device_=device;

    auto* entry=scene_cache;
    if(!prime&&input==InputLayout::scene_view&&entry&&entry->device==device&&
       entry->shader.data()==shader.data()&&entry->shader.size()==shader.size()){
      root_=entry->root;root_->AddRef();
      pso_=entry->pipeline;pso_->AddRef();
    }else{
      D3D12_DESCRIPTOR_RANGE ranges[2]{};
      ranges[0].RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
      ranges[0].NumDescriptors=5;ranges[0].BaseShaderRegister=0;ranges[0].RegisterSpace=0;
      ranges[0].OffsetInDescriptorsFromTableStart=0;
      ranges[1].RangeType=D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
      ranges[1].NumDescriptors=3;ranges[1].BaseShaderRegister=0;ranges[1].RegisterSpace=0;
      ranges[1].OffsetInDescriptorsFromTableStart=5;
      D3D12_ROOT_PARAMETER parameter{};
      parameter.ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
      parameter.DescriptorTable.NumDescriptorRanges=2;parameter.DescriptorTable.pDescriptorRanges=ranges;
      parameter.ShaderVisibility=D3D12_SHADER_VISIBILITY_ALL;
      D3D12_ROOT_SIGNATURE_DESC root_desc{};
      root_desc.NumParameters=1;root_desc.pParameters=&parameter;root_desc.Flags=D3D12_ROOT_SIGNATURE_FLAG_NONE;

      ID3DBlob* serialized=nullptr;ID3DBlob* errors=nullptr;
      const auto serialize=D3D12SerializeRootSignature(&root_desc,D3D_ROOT_SIGNATURE_VERSION_1,&serialized,&errors);
      if(errors)errors->Release();
      if(FAILED(serialize)||!serialized){ReleaseInitialization();return false;}
      const auto root_result=device_->CreateRootSignature(0,serialized->GetBufferPointer(),serialized->GetBufferSize(),
        __uuidof(ID3D12RootSignature),reinterpret_cast<void**>(&root_));
      serialized->Release();
      if(FAILED(root_result)||!root_){ReleaseInitialization();return false;}

      D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};
      pso.pRootSignature=root_;pso.CS.pShaderBytecode=shader.data();pso.CS.BytecodeLength=shader.size();
      pso.CachedPSO=cached;
      auto create=[&](){return device_->CreateComputePipelineState(&pso,IID_PPV_ARGS(&pso_));};
      auto result=create();
      if(FAILED(result)&&cached.CachedBlobSizeInBytes){
        pso.CachedPSO={};
        result=create();
      }
      if(FAILED(result)||!pso_){ReleaseInitialization();return false;}
      if(prime)prime->hit=pso.CachedPSO.CachedBlobSizeInBytes!=0;
    }
    D3D12_DESCRIPTOR_HEAP_DESC heap{};
    heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;heap.NumDescriptors=static_cast<UINT>(kDescriptorCount);
    heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;heap.NodeMask=0;
    if(FAILED(device_->CreateDescriptorHeap(&heap,__uuidof(ID3D12DescriptorHeap),reinterpret_cast<void**>(&heap_)))||!heap_) {
      ReleaseInitialization();return false;
    }
    descriptor_size_=device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    if(!descriptor_size_){ReleaseInitialization();return false;}
    if(prime){
      prime->device=device;prime->shader=shader;
      prime->root=root_;root_->AddRef();
      prime->pipeline=pso_;pso_->AddRef();
    }
    input_=input;open_=true;return true;
  }

  bool Close(bool safe_to_release) noexcept {
    if(!open_)return true;
    if(!safe_to_release)return false;
    pixel_.Close();
    if(heap_)heap_->Release();
    if(pso_)pso_->Release();
    if(root_)root_->Release();
    heap_=nullptr;pso_=nullptr;root_=nullptr;device_=nullptr;descriptor_size_=0;open_=false;return true;
  }

  bool PixelShaders(std::span<const uint8_t> vs,std::span<const uint8_t> ps){return pixel_.Shaders(vs,ps);}
  bool PreparePixelSources(ID3D12RootSignature* signature)noexcept override{
    return input_==InputLayout::pixel_taa&&Ready()&&pixel_.Prepare(device_,signature);
  }
  bool RecordPixelSources(ID3D12GraphicsCommandList* list,const OwnedTextureSet& owned,
      const RecordingConversionShaderPlan& plan,const std::array<ID3D12Resource*,2>& uploads,
      const std::array<uint32_t,2>& indices)noexcept override{return pixel_.Record(list,owned,plan,uploads,indices);}
  bool Ready() const {return open_&&device_&&root_&&pso_&&heap_&&descriptor_size_;}

  bool Record(ID3D12GraphicsCommandList* list,size_t slot,const OwnedTextureSet& owned,
              const ConversionShaderPlan& plan) noexcept override {
    if(input_==InputLayout::scene_view||!Ready()||!list||slot>=PrivateOwner::kSlots||!owned.Valid()||
       !plan.source_valid||!plan.evaluation_ready||!plan.refusal.empty()||
       !plan.dispatch_x||!plan.dispatch_y)return false;

    return RecordDispatch(list,slot,owned,plan.dispatch_x,plan.dispatch_y);
  }
  bool RecordAtOriginalPrefix(ID3D12GraphicsCommandList* list,size_t slot,const OwnedTextureSet& owned,
      const RecordingConversionShaderPlan& plan) noexcept override {
    if(input_==InputLayout::scene_view||!Ready()||!list||slot>=PrivateOwner::kSlots||!owned.Valid()||!plan.ready||!plan.refusal.empty()||
      !plan.scalars.valid||!plan.scalars.jitter_proven||!plan.dispatch_x||!plan.dispatch_y)return false;
    return RecordDispatch(list,slot,owned,plan.dispatch_x,plan.dispatch_y);
  }
  // At the proven BL3 barrier position, read the game textures and UPLOAD
  // slices as SRVs. Only private outputs are transitioned or written.
  using Resources=std::array<ID3D12Resource*,8>;
  bool RecordDirectTaau(ID3D12GraphicsCommandList* list,size_t slot,const Resources& r,
      std::array<uint64_t,2> offsets,const ComputeTaauFrame& frame) noexcept {
    if(!Ready()||input_!=InputLayout::compute_taau||!list||slot>=PrivateOwner::kSlots||
       list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||!frame.Valid()||!frame.active[0]||!frame.active[1])return false;
    return Direct(list,slot,r,offsets,frame.active,frame.backing);
  }
  // FXC strips unused t3. Bind a null raw SRV there to preserve descriptor
  // layout without a temporal pass constant buffer or a fabricated upload.
  bool RecordScene(ID3D12GraphicsCommandList* list,size_t slot,const Resources& r,
                   uint64_t offset,const Bl3SceneFrame& frame,bool borrow_color=false) noexcept {
    if(!Ready()||input_!=InputLayout::scene_view||!list||slot>=PrivateOwner::kSlots||
       list->GetType()!=D3D12_COMMAND_LIST_TYPE_DIRECT||r[3]||!frame.Supersampling())return false;
    for(unsigned i=0;i<2;++i)if(frame.active[i]>frame.backing[i]||frame.backing[i]>16384)return false;
    if(borrow_color&&(r[5]||frame.active!=frame.backing))return false;
    return Direct(list,slot,r,{0,offset},frame.active,frame.backing,borrow_color);
  }
 private:
  bool Direct(ID3D12GraphicsCommandList* list,size_t slot,const Resources& r,
              std::array<uint64_t,2> offsets,Bl3SceneFrame::Size active,Bl3SceneFrame::Size backing,bool borrow_color=false) noexcept {
    constexpr std::array formats{DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R32G8X24_TYPELESS,
      DXGI_FORMAT_R16G16B16A16_UNORM,DXGI_FORMAT_UNKNOWN,DXGI_FORMAT_UNKNOWN,
      DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R16G16_FLOAT};
    for(size_t i=0;i<r.size();++i) {
      if((i==3&&input_==InputLayout::scene_view)||(i==5&&borrow_color))continue;
      if(!r[i])return false;
      const auto d=r[i]->GetDesc();
      if(i==3||i==4) {
        const auto offset=offsets[i-3];
        const auto size=i==3?kComputeTaauConstantsBytes:kComputeTaauViewBytes;
        if(d.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER||(offset&255)||offset>d.Width||
           size>d.Width-offset||(d.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE))return false;
        continue;
      }
      const auto extent=i<3?backing:active;
      if(d.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||d.DepthOrArraySize!=1||d.MipLevels!=1||
         d.Width!=extent[0]||d.Height!=extent[1]||d.SampleDesc.Count!=1||
         (d.Format!=formats[i]&&!(i==1&&d.Format==DXGI_FORMAT_R32_FLOAT)&&
          !(i==0&&input_==InputLayout::scene_view&&!borrow_color&&d.Format==DXGI_FORMAT_R11G11B10_FLOAT))||
         (d.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)||
         (i>=5&&!(d.Flags&D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)))return false;
      for(size_t j=0;j<i;++j)if(r[i]==r[j])return false;
    }
    return BindDispatch(list,slot,r,offsets,(active[0]+7)/8,(active[1]+7)/8);
  }
 private:
  bool RecordDispatch(ID3D12GraphicsCommandList* list,size_t slot,const OwnedTextureSet& owned,
                      uint32_t dispatch_x,uint32_t dispatch_y) noexcept {
    const bool compute_taau=input_==InputLayout::compute_taau;
    const UINT b0_bytes=compute_taau?kComputeTaauConstantsBytes:768u;
    const UINT b1_bytes=compute_taau?kComputeTaauViewBytes:2448u;
    if(compute_taau&&
       (reinterpret_cast<ID3D12Resource*>(owned.raw_pixel.native)->GetDesc().Width<b0_bytes||
        reinterpret_cast<ID3D12Resource*>(owned.raw_view.native)->GetDesc().Width<b1_bytes))return false;
    const auto resource=[](auto object){return reinterpret_cast<ID3D12Resource*>(object.native);};
    return BindDispatch(list,slot,{resource(owned.raw_color),resource(owned.raw_depth),resource(owned.raw_motion),
      resource(owned.raw_pixel),resource(owned.raw_view),resource(owned.converted_color),
      resource(owned.converted_depth),resource(owned.converted_motion)},{},dispatch_x,dispatch_y);
  }

  bool BindDispatch(ID3D12GraphicsCommandList* list,size_t slot,const Resources& resources,
      std::array<uint64_t,2> offsets,uint32_t dispatch_x,uint32_t dispatch_y) noexcept {
    const bool compute_taau=input_==InputLayout::compute_taau;
    const UINT b0_bytes=compute_taau?kComputeTaauConstantsBytes:768u;
    const UINT b1_bytes=compute_taau?kComputeTaauViewBytes:2448u;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpu{};
#if defined(__MINGW32__) && !defined(_MSC_VER)
    heap_->GetCPUDescriptorHandleForHeapStart(&cpu);
    heap_->GetGPUDescriptorHandleForHeapStart(&gpu);
#else
    cpu=heap_->GetCPUDescriptorHandleForHeapStart();
    gpu=heap_->GetGPUDescriptorHandleForHeapStart();
#endif
    const SIZE_T offset=SIZE_T(slot)*kDescriptorsPerSlot*descriptor_size_;
    cpu.ptr+=offset;gpu.ptr+=UINT64(offset);

    const auto next=[&](){cpu.ptr+=descriptor_size_;};
    const auto texture_srv=[&](ID3D12Resource* resource,DXGI_FORMAT format,UINT plane)->bool {
      if(!resource)return false;
      D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
      desc.Format=format;desc.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D;
      desc.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      desc.Texture2D.MostDetailedMip=0;desc.Texture2D.MipLevels=1;desc.Texture2D.PlaneSlice=plane;desc.Texture2D.ResourceMinLODClamp=0.0f;
      device_->CreateShaderResourceView(resource,&desc,cpu);next();return true;
    };
    const auto buffer_srv=[&](ID3D12Resource* resource,UINT elements,uint64_t byte_offset)->bool {
      if(!elements||(!resource&&input_!=InputLayout::scene_view))return false;
      D3D12_SHADER_RESOURCE_VIEW_DESC desc{};
      desc.Format=DXGI_FORMAT_R32_TYPELESS;desc.ViewDimension=D3D12_SRV_DIMENSION_BUFFER;
      desc.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
      desc.Buffer.FirstElement=byte_offset/4;desc.Buffer.NumElements=elements;desc.Buffer.StructureByteStride=0;desc.Buffer.Flags=D3D12_BUFFER_SRV_FLAG_RAW;
      device_->CreateShaderResourceView(resource,&desc,cpu);next();return true;
    };
    const auto texture_uav=[&](ID3D12Resource* resource,DXGI_FORMAT format)->bool {
      // A typed null u0 discards the redundant store from the pinned
      // shader. Only RecordScene with an exact-size borrowed color opts in.
      if(!resource&&(input_!=InputLayout::scene_view||format!=DXGI_FORMAT_R16G16B16A16_FLOAT))return false;
      D3D12_UNORDERED_ACCESS_VIEW_DESC desc{};
      desc.Format=format;desc.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;desc.Texture2D.MipSlice=0;desc.Texture2D.PlaneSlice=0;
      device_->CreateUnorderedAccessView(resource,nullptr,&desc,cpu);next();return true;
    };

    if(!texture_srv(resources[0],resources[0]?resources[0]->GetDesc().Format:DXGI_FORMAT_UNKNOWN,0)||
       !texture_srv(resources[1],resources[1]->GetDesc().Format==DXGI_FORMAT_R32_FLOAT?
         DXGI_FORMAT_R32_FLOAT:DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS,0)||
       !texture_srv(resources[2],DXGI_FORMAT_R16G16B16A16_UNORM,0)||
       !buffer_srv(resources[3],b0_bytes/4u,offsets[0])||
       !buffer_srv(resources[4],b1_bytes/4u,offsets[1])||
       !texture_uav(resources[5],DXGI_FORMAT_R16G16B16A16_FLOAT)||
       !texture_uav(resources[6],DXGI_FORMAT_R32_FLOAT)||
       !texture_uav(resources[7],DXGI_FORMAT_R16G16_FLOAT))
      return false;

    return DispatchBound(list,gpu,dispatch_x,dispatch_y);
  }

  friend class bl3::ngx::EngineEvaluation;
  // EngineEvaluation owns an exclusive slot-zero heap until retirement.
  bool RepeatScene(ID3D12GraphicsCommandList* list,Bl3SceneFrame::Size active) noexcept {
    if(!Ready()||input_!=InputLayout::scene_view||!list)return false;
#if defined(__MINGW32__) && !defined(_MSC_VER)
    D3D12_GPU_DESCRIPTOR_HANDLE gpu{};
    heap_->GetGPUDescriptorHandleForHeapStart(&gpu);
#else
    const auto gpu=heap_->GetGPUDescriptorHandleForHeapStart();
#endif
    return DispatchBound(list,gpu,(active[0]+7)/8,(active[1]+7)/8);
  }
  bool DispatchBound(ID3D12GraphicsCommandList* list,D3D12_GPU_DESCRIPTOR_HANDLE gpu,
                     uint32_t dispatch_x,uint32_t dispatch_y) noexcept {
    ID3D12DescriptorHeap* heaps[]={heap_};
    list->SetDescriptorHeaps(1,heaps);list->SetComputeRootSignature(root_);list->SetPipelineState(pso_);
    list->SetComputeRootDescriptorTable(0,gpu);list->Dispatch(dispatch_x,dispatch_y,1);
    return true;
  }

 private:
  InputLayout input_=InputLayout::pixel_taa;
  void ReleaseInitialization() noexcept {
    if(heap_)heap_->Release();
    if(pso_)pso_->Release();
    if(root_)root_->Release();
    heap_=nullptr;pso_=nullptr;root_=nullptr;device_=nullptr;descriptor_size_=0;open_=false;
  }
  D3D12PixelSourceConversion pixel_;
  ID3D12Device* device_=nullptr;
  ID3D12RootSignature* root_=nullptr;
  ID3D12PipelineState* pso_=nullptr;
  ID3D12DescriptorHeap* heap_=nullptr;
  UINT descriptor_size_=0;
  bool open_=false;
};

} // namespace bl3::ngx::private_output


