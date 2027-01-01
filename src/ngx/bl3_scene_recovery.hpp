#pragma once
#include "bl3_scene_frame.hpp"
#include <d3d12.h>
#include <wrl/client.h>
#include <span>

namespace bl3::ngx {
// One-shot recovery list. No replay or reuse until its own direct queue
// fence has retired. A failed signal quarantines the entire slot.
class SceneRecovery {
  template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
  Ptr<ID3D12Resource> input_,output_;
  Ptr<ID3D12CommandQueue> queue_;
  Ptr<ID3D12CommandAllocator> allocator_;
  Ptr<ID3D12GraphicsCommandList> list_;
  Ptr<ID3D12RootSignature> root_;
  Ptr<ID3D12PipelineState> pipeline_;
  Ptr<ID3D12DescriptorHeap> heap_;
  Ptr<ID3D12Fence> fence_;
  bool executed_{},signalled_{};
 public:
  SceneRecovery()=default;
  SceneRecovery(const SceneRecovery&)=delete;
  SceneRecovery& operator=(const SceneRecovery&)=delete;
  bool Complete()const noexcept {
    return executed_&&signalled_&&fence_->GetCompletedValue()==1;
  }
  bool Executed()const noexcept{return executed_;}
  bool Prepare(ID3D12CommandQueue* queue,ID3D12Resource* input,ID3D12Resource* output,
               const Bl3SceneFrame& f,unsigned before,unsigned after,std::span<const uint8_t> shader) noexcept {
    if(queue_||!queue||!input||!output||input==output||shader.empty()||!f.Supersampling()||
       queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT)return false;
    auto valid=[](unsigned state){return state==0||state==4||state==8||state==64||state==128||state==192;};
    if(!before||!valid(before)||!valid(after))return false;
    Ptr<ID3D12Device> device;
    if(FAILED(queue->GetDevice(IID_PPV_ARGS(&device))))return false;
    for(auto* tex:{input,output}){
      Ptr<ID3D12Device> owner;
      const auto d=tex->GetDesc();
      const auto size=tex==input?f.backing:f.display;
      const auto state=tex==input?before:after;
      if(FAILED(tex->GetDevice(IID_PPV_ARGS(&owner)))||device.Get()!=owner.Get()||
         d.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||d.Width!=size[0]||d.Height!=size[1]||
         (d.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT&&!(tex==input&&d.Format==DXGI_FORMAT_R11G11B10_FLOAT))||d.MipLevels!=1||d.DepthOrArraySize!=1||
         d.SampleDesc.Count!=1||d.SampleDesc.Quality||d.Flags&D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE||
         (state==4&&!(d.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))||
         ((state==8||tex==output)&&!(d.Flags&D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)))return false;
    }
    if(f.active[0]>f.backing[0]||f.active[1]>f.backing[1])return false;
    queue_=queue;input_=input;output_=output;
    D3D12_DESCRIPTOR_RANGE ranges[]={{D3D12_DESCRIPTOR_RANGE_TYPE_SRV,1,0,0,0},
                                     {D3D12_DESCRIPTOR_RANGE_TYPE_UAV,1,0,0,1}};
    D3D12_ROOT_PARAMETER params[2]{};
    params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    params[0].DescriptorTable={2,ranges};
    params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants={0,0,4};
    D3D12_ROOT_SIGNATURE_DESC signature{2,params,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    Ptr<ID3DBlob> blob;
    if(FAILED(D3D12SerializeRootSignature(&signature,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr))||
       FAILED(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root_))))return false;
    D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature=root_.Get();pso.CS={shader.data(),shader.size()};
    const D3D12_DESCRIPTOR_HEAP_DESC desc{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,2,D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,0};
    if(FAILED(device->CreateComputePipelineState(&pso,IID_PPV_ARGS(&pipeline_)))||
       FAILED(device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(&heap_)))||
       FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence_)))||
       FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator_)))||
       FAILED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator_.Get(),pipeline_.Get(),IID_PPV_ARGS(&list_))))return false;
    auto cpu=heap_->GetCPUDescriptorHandleForHeapStart();
    device->CreateShaderResourceView(input,nullptr,cpu);
    cpu.ptr+=device->GetDescriptorHandleIncrementSize(desc.Type);
    device->CreateUnorderedAccessView(output,nullptr,nullptr,cpu);
    auto barriers=[&](bool restore){
      for(auto* tex:{input,output}){
        auto a=D3D12_RESOURCE_STATES(tex==input?before:after);
        auto b=tex==input?D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE:D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        if(tex==input&&(a&b))continue;
        D3D12_RESOURCE_BARRIER barrier{};
        if(a==b){barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;barrier.UAV.pResource=tex;}
        else barrier.Transition={tex,0,restore?b:a,restore?a:b};
        list_->ResourceBarrier(1,&barrier);
      }
    };
    barriers(false);
    ID3D12DescriptorHeap* heaps[]={heap_.Get()};
    list_->SetDescriptorHeaps(1,heaps);
    list_->SetComputeRootSignature(root_.Get());
    list_->SetComputeRootDescriptorTable(0,heap_->GetGPUDescriptorHandleForHeapStart());
    const unsigned extent[]={f.active[0],f.active[1],f.display[0],f.display[1]};
    list_->SetComputeRoot32BitConstants(1,4,extent,0);
    list_->Dispatch((extent[2]+7)/8,(extent[3]+7)/8,1);
    barriers(true);
    ready_=SUCCEEDED(list_->Close());
    return ready_;
  }
  bool Submit() noexcept {
    if(!ready_||executed_)return false;
    executed_=true;
    ID3D12CommandList* batch[]={list_.Get()};
    queue_->ExecuteCommandLists(1,batch);
    signalled_=SUCCEEDED(queue_->Signal(fence_.Get(),1));
    return signalled_;
  }
 private:
  bool ready_{};
};
}
