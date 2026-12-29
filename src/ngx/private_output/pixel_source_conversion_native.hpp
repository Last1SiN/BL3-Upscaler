#pragma once
// Pixel extraction shares the ORIGINAL root signature, descriptor heaps and
// SRV table bindings with the immediately following original TAA draw. Only
// pixel b0/b1 root CBVs are redirected to immutable owned upload buffers.
#include "evaluation_recorder_native.hpp"
#include <cstring>
#include <climits>
#include <span>
#include <vector>
namespace bl3::ngx::private_output {
class D3D12PixelSourceConversion final {
 public:
  bool Shaders(std::span<const uint8_t> vs,std::span<const uint8_t> ps)noexcept{
    if(pso_||vs.size()<32||ps.size()<32||std::memcmp(vs.data(),"DXBC",4)||std::memcmp(ps.data(),"DXBC",4))return false;
    try{vs_.assign(vs.begin(),vs.end());ps_.assign(ps.begin(),ps.end());return true;}catch(...){return false;}
  }
  bool Prepare(ID3D12Device* device,ID3D12RootSignature* signature)noexcept{
    if(pso_)return device_==device&&root_==signature&&heap_&&stride_;
    if(!device||!signature||vs_.empty()||ps_.empty())return false;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};desc.pRootSignature=signature;
    desc.VS={vs_.data(),vs_.size()};desc.PS={ps_.data(),ps_.size()};
    for(auto& blend:desc.BlendState.RenderTarget){
      blend.SrcBlend=blend.SrcBlendAlpha=D3D12_BLEND_ONE;blend.DestBlend=blend.DestBlendAlpha=D3D12_BLEND_ZERO;
      blend.BlendOp=blend.BlendOpAlpha=D3D12_BLEND_OP_ADD;blend.LogicOp=D3D12_LOGIC_OP_NOOP;
      blend.RenderTargetWriteMask=D3D12_COLOR_WRITE_ENABLE_ALL;
    }
    desc.SampleMask=UINT_MAX;desc.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;desc.RasterizerState.DepthClipEnable=TRUE;
    desc.DepthStencilState.DepthWriteMask=D3D12_DEPTH_WRITE_MASK_ZERO;desc.DepthStencilState.DepthFunc=D3D12_COMPARISON_FUNC_ALWAYS;
    desc.DepthStencilState.FrontFace={D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_STENCIL_OP_KEEP,D3D12_COMPARISON_FUNC_ALWAYS};
    desc.DepthStencilState.BackFace=desc.DepthStencilState.FrontFace;
    desc.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;desc.NumRenderTargets=3;
    desc.RTVFormats[0]=DXGI_FORMAT_R16G16B16A16_FLOAT;desc.RTVFormats[1]=DXGI_FORMAT_R32_FLOAT;desc.RTVFormats[2]=DXGI_FORMAT_R16G16_FLOAT;
    desc.SampleDesc.Count=1;
    if(FAILED(device->CreateGraphicsPipelineState(&desc,IID_PPV_ARGS(&pso_)))||!pso_){Close();return false;}
    D3D12_DESCRIPTOR_HEAP_DESC heap{};heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV;heap.NumDescriptors=3;
    if(FAILED(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&heap_)))||!heap_){Close();return false;}
    stride_=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    if(!stride_){Close();return false;}
    device_=device;root_=signature;root_->AddRef();return true;
  }
  bool Record(ID3D12GraphicsCommandList* list,const OwnedTextureSet& owned,
      const RecordingConversionShaderPlan& plan,const std::array<ID3D12Resource*,2>& uploads,
      const std::array<uint32_t,2>& indices)noexcept{
    if(!device_||!root_||!pso_||!heap_||!list||!owned.Valid()||!plan.ready||!plan.refusal.empty()||
       indices[0]>=64||indices[1]>=64||indices[0]==indices[1]||!uploads[0]||!uploads[1]||
       !plan.scalars.valid||!plan.scalars.jitter_proven||!plan.scalars.active_width||!plan.scalars.active_height||
       plan.scalars.active_width>16384||plan.scalars.active_height>16384)return false;
    const auto pixel=uploads[0]->GetGPUVirtualAddress(),view=uploads[1]->GetGPUVirtualAddress();
    if(!pixel||!view||(pixel&255u)||(view&255u))return false;
    auto handle=heap_->GetCPUDescriptorHandleForHeapStart();
    if(!handle.ptr||uint64_t(handle.ptr)>uint64_t(SIZE_MAX)-uint64_t(2)*stride_)return false;
    std::array<D3D12_CPU_DESCRIPTOR_HANDLE,3> targets{};
    const std::array<OwnedObject,3> outputs{owned.converted_color,owned.converted_depth,owned.converted_motion};
    const std::array<DXGI_FORMAT,3> formats{DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R32_FLOAT,DXGI_FORMAT_R16G16_FLOAT};
    for(size_t i=0;i<3;++i){D3D12_RENDER_TARGET_VIEW_DESC rtv{};rtv.Format=formats[i];rtv.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;
      device_->CreateRenderTargetView(reinterpret_cast<ID3D12Resource*>(outputs[i].native),&rtv,handle);targets[i]=handle;handle.ptr+=stride_;}
    const D3D12_VIEWPORT viewport{0,0,static_cast<float>(plan.scalars.active_width),static_cast<float>(plan.scalars.active_height),0,1};
    const D3D12_RECT rect{0,0,static_cast<LONG>(plan.scalars.active_width),static_cast<LONG>(plan.scalars.active_height)};
    // No SetDescriptorHeaps/SetGraphicsRootSignature/table setters: preserve
    // descriptor volatility and execution-time identity of the original draw.
    list->SetPipelineState(pso_);list->SetGraphicsRootConstantBufferView(indices[0],pixel);
    list->SetGraphicsRootConstantBufferView(indices[1],view);list->OMSetRenderTargets(3,targets.data(),FALSE,nullptr);
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);list->RSSetViewports(1,&viewport);list->RSSetScissorRects(1,&rect);
    list->DrawInstanced(3,1,0,0);return true;
  }
  void Close()noexcept{if(heap_)heap_->Release();if(pso_)pso_->Release();if(root_)root_->Release();
    heap_=nullptr;pso_=nullptr;root_=nullptr;device_=nullptr;stride_=0;}
  ~D3D12PixelSourceConversion()=default; // explicit release only after GPU retirement
 private:
  std::vector<uint8_t> vs_,ps_;ID3D12Device* device_=nullptr;ID3D12RootSignature* root_=nullptr;
  ID3D12PipelineState* pso_=nullptr;ID3D12DescriptorHeap* heap_=nullptr;UINT stride_=0;
};
} // namespace bl3::ngx::private_output
