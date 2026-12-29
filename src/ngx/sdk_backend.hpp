#pragma once
#include "capability.hpp"
namespace bl3::ngx {
// Public pinned NGX SDK, statically linked /MT variant. CUSTOM identifies this
// addon integration, rather than pretending to have BL3's Unreal project ID.
class SdkBackend final : public Backend {
 public:
  inline static constexpr char kProjectId[]="b2b83354-34d5-4b95-ae17-58216a901ddf";
  NVSDK_NGX_Result Init(ID3D12Device* device,const wchar_t* cache,const wchar_t* features) noexcept override {
    const wchar_t* paths[]={features};NVSDK_NGX_FeatureCommonInfo info{};
    info.PathListInfo.Path=paths;info.PathListInfo.Length=1;
    return NVSDK_NGX_D3D12_Init_with_ProjectID(kProjectId,NVSDK_NGX_ENGINE_TYPE_CUSTOM,
      "BL3 Upscaler 0.9",cache,device,&info,NVSDK_NGX_Version_API);
  }
  NVSDK_NGX_Result Capabilities(NVSDK_NGX_Parameter** result) noexcept override {
    return NVSDK_NGX_D3D12_GetCapabilityParameters(result);
  }
  NVSDK_NGX_Result Get(NVSDK_NGX_Parameter* parameters,const char* key,int* value) noexcept override {
    return parameters->Get(key,value);
  }
  NVSDK_NGX_Result Destroy(NVSDK_NGX_Parameter* parameters) noexcept override {
    return NVSDK_NGX_D3D12_DestroyParameters(parameters);
  }
  NVSDK_NGX_Result Shutdown(ID3D12Device* device) noexcept override {
    return NVSDK_NGX_D3D12_Shutdown1(device);
  }
};
} // namespace bl3::ngx
