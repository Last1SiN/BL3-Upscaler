#pragma once
#include <d3d12.h>
#include <wrl/client.h>
#include <cstring>
#include "bl3_taau_engine_rotation.hpp"
#include "private_output/native_compute_taau_contract.hpp"

namespace bl3::ngx {
// Retains both BL3 UPLOAD allocations through queue admission. A CPU
// comparison does not replace the GPU-time upload guard.
struct FrameUploads {
  std::array<Microsoft::WRL::ComPtr<ID3D12Resource>,2> buffers;
  std::array<uint8_t,private_output::kComputeTaauConstantsBytes> constants;
  std::array<uint8_t,private_output::kComputeTaauEngineViewBytes> view;
  Bl3TaauEngineRotation::Uploads ranges;
  private_output::ComputeTaauFrame frame;

  bool Read(size_t index,std::span<uint8_t> bytes,bool compare) noexcept {
    auto* buffer=buffers[index].Get();
    const auto range=ranges[index];
    const auto desc=buffer->GetDesc();
    D3D12_HEAP_PROPERTIES heap{};
    D3D12_HEAP_FLAGS flags{};
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER||range.offset>desc.Width||
       bytes.size()>desc.Width-range.offset||buffer->GetGPUVirtualAddress()!=range.gpu-range.offset||
       FAILED(buffer->GetHeapProperties(&heap,&flags))||heap.Type!=D3D12_HEAP_TYPE_UPLOAD)return false;
    D3D12_RANGE read{range.offset,range.offset+bytes.size()},written{};
    void* memory=nullptr;
    if(FAILED(buffer->Map(0,&read,&memory)))return false;
    bool ok=memory!=nullptr;
    if(memory) {
      auto* begin=static_cast<uint8_t*>(memory)+range.offset;
      if(compare)ok=std::memcmp(bytes.data(),begin,bytes.size())==0;
      else std::memcpy(bytes.data(),begin,bytes.size());
    }
    buffer->Unmap(0,&written);
    return ok;
  }

  bool Unchanged() noexcept {return Read(0,constants,true)&&Read(1,view,true);}
};

} // namespace bl3::ngx
