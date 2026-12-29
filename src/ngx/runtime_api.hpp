#pragma once
// Stable C/POD boundary between the ReShade addon and the delayed NGX helper.
// No NVIDIA SDK type or C++ ownership crosses this ABI. The helper owns every
// Session/SDK object and all allocations associated with the opaque handle.
#include <cstdint>
#include <type_traits>

struct ID3D12Device;
struct ID3D12GraphicsCommandList;
struct ID3D12Resource;

namespace bl3::ngx {

inline constexpr uint32_t kRuntimeAbi=1;

enum class RuntimePhase:uint32_t {closed=0,ready=1,recorded=2,submitted=3,failed=4,cleanup_failed=5};
enum class RuntimeQuality:uint32_t {
  max_performance=0,balanced=1,max_quality=2,ultra_performance=3,ultra_quality=4,dlaa=5
};

struct RuntimeConfig {
  uint32_t width=0,height=0,output_width=0,output_height=0;
  RuntimeQuality quality=RuntimeQuality::balanced;
  uint32_t hdr=1;
  bool operator==(const RuntimeConfig&) const = default;
};
struct RuntimeFrame {
  ID3D12Resource *color=nullptr,*depth=nullptr,*motion=nullptr,*output=nullptr;
  float jitter_x=0,jitter_y=0,pre_exposure=0,exposure_scale=0,frame_ms=0;
  uint32_t reset=0,jitter_proven=0;
};
struct RuntimeStatus {
  uint32_t opened=0,call_succeeded=0,requires_submission=0,cleanup_debt=0;
  RuntimePhase phase=RuntimePhase::closed;
  uint32_t init_result=0,parameters_result=0,create_result=0,evaluate_result=0;
  uint32_t release_result=0,destroy_result=0,shutdown_result=0;
  uint64_t recorded_evaluations=0,completed_evaluations=0;
};
using RuntimeHandle=void*;
static_assert(std::is_standard_layout_v<RuntimeConfig> && std::is_trivially_copyable_v<RuntimeConfig>);
static_assert(std::is_standard_layout_v<RuntimeFrame> && std::is_trivially_copyable_v<RuntimeFrame>);
static_assert(std::is_standard_layout_v<RuntimeStatus> && std::is_trivially_copyable_v<RuntimeStatus>);

#if defined(_WIN32)
#define BL3NGX_RUNTIME_CALL __cdecl
#else
#define BL3NGX_RUNTIME_CALL
#endif
using RuntimeOpenFunction=int (BL3NGX_RUNTIME_CALL*)(uint32_t,uint32_t,uint32_t,ID3D12Device*,uint64_t,
  const wchar_t*,const wchar_t*,const RuntimeConfig*,RuntimeHandle*,RuntimeStatus*) noexcept;
using RuntimeRecordFunction=int (BL3NGX_RUNTIME_CALL*)(uint32_t,uint32_t,RuntimeHandle,ID3D12GraphicsCommandList*,
  uint64_t,const RuntimeFrame*,RuntimeStatus*) noexcept;
using RuntimeSubmittedFunction=int (BL3NGX_RUNTIME_CALL*)(uint32_t,uint32_t,RuntimeHandle,ID3D12GraphicsCommandList*,
  uint64_t,uint64_t,uint64_t,uint64_t,RuntimeStatus*) noexcept;
using RuntimeCompleteFunction=int (BL3NGX_RUNTIME_CALL*)(uint32_t,uint32_t,RuntimeHandle,uint64_t,uint64_t,RuntimeStatus*) noexcept;
using RuntimeCloseFunction=int (BL3NGX_RUNTIME_CALL*)(uint32_t,uint32_t,RuntimeHandle,RuntimeStatus*) noexcept;
#undef BL3NGX_RUNTIME_CALL

} // namespace bl3::ngx
