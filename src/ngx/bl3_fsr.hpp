#pragma once
#include "runtime_api.hpp"
#include "bl3_full_tensor.hpp"
#include <windows.h>
#include <bit>
#include <algorithm>
#include <cmath>
#include <limits>
#include <chrono>
#include <atomic>
#include <array>
#include <wrl/client.h>
#include <cstring>
#ifdef _MSC_VER
#pragma warning(push,0)
#endif
#include "amd/api/include/dx12/ffx_api_dx12.h"
#include "amd/upscalers/include/ffx_upscale.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace bl3::ngx {
enum class FsrModel { automatic, full, full_navi2=3 };
struct FsrApi {
  PfnFfxCreateContext create{};
  PfnFfxDestroyContext destroy{};
  PfnFfxDispatch dispatch{};
  PfnFfxQuery query{};
  FullTensor::Load tensor_load{};
  static bool AllowInt8(void*,void*){return true;}
  // Only for the SHA-256 pinned AMD 2.4 DX12 runtime. RTTI class
  // IsSupported slot 2, scoped to context creation. Both full providers
  // report 4.1.2. Keep the requested variant in the warmup key.
  bool CreateInt8(ffxContext& context,ffxCreateContextDescHeader* desc,FsrModel model){
    if(model==FsrModel::automatic)return false;
    HMODULE module{};
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
       reinterpret_cast<LPCWSTR>(create),&module))return false;
    auto base=reinterpret_cast<uintptr_t>(module);
    struct Provider { uintptr_t slot,method; };
    Provider provider{};
    switch(model){
      case FsrModel::full: provider={0x3635270,0x9960};break;
      case FsrModel::full_navi2: provider={0x3635300,0xa3c0};break;
      default:return false;
    }
    auto slot=reinterpret_cast<void**>(base+provider.slot);
    auto original=reinterpret_cast<void*>(base+provider.method);
    MEMORY_BASIC_INFORMATION region{};
    if(!VirtualQuery(slot,&region,sizeof region)||region.AllocationBase!=module||
       region.State!=MEM_COMMIT||region.Protect!=PAGE_READONLY)return false;
    DWORD old{},ignored{};
    if(*slot!=original||!VirtualProtect(slot,sizeof(void*),PAGE_READWRITE,&old))return false;
    const auto hook=reinterpret_cast<void*>(&AllowInt8);
    const bool acquired=InterlockedCompareExchangePointer(slot,hook,original)==original;
    if(acquired){
      const auto status=create(&context,desc,nullptr);
      InterlockedCompareExchangePointer(slot,original,hook);
      VirtualProtect(slot,sizeof(void*),old,&ignored);
      return status==FFX_API_RETURN_OK&&context;
    }
    VirtualProtect(slot,sizeof(void*),old,&ignored);
    return false;
  }
  bool Analytical(ffxContext& context,ID3D12Device* device,ffxCreateContextDescUpscale& desc){
    uint64_t count=16,ids[16]{};
    const char* names[16]{};
    ffxQueryDescGetVersions versions{};
    versions.header.type=FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
    versions.createDescType=desc.header.type;
    versions.device=device;
    versions.outputCount=&count;versions.versionIds=ids;versions.versionNames=names;
    if(context||query(nullptr,&versions.header)!=FFX_API_RETURN_OK||count>16)return false;
    for(uint64_t i=0;i<count;++i){
      if(!names[i]||std::strcmp(names[i],"3.1.6")!=0)continue;
      ffxOverrideVersion choice{{FFX_API_DESC_TYPE_OVERRIDE_VERSION,desc.header.pNext},ids[i]};
      desc.header.pNext=&choice.header;
      const auto status=create(&context,&desc.header,nullptr);
      desc.header.pNext=choice.header.pNext;
      return status==FFX_API_RETURN_OK&&context;
    }
    return false;
  }
  bool Load(const wchar_t* path){
    if(create)return true;
    const auto dll=LoadLibraryExW(path,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!dll)return false;
    FsrApi api{
      std::bit_cast<PfnFfxCreateContext>(GetProcAddress(dll,"ffxCreateContext")),
      std::bit_cast<PfnFfxDestroyContext>(GetProcAddress(dll,"ffxDestroyContext")),
      std::bit_cast<PfnFfxDispatch>(GetProcAddress(dll,"ffxDispatch")),
      std::bit_cast<PfnFfxQuery>(GetProcAddress(dll,"ffxQuery"))};
    if(!api.create||!api.destroy||!api.dispatch||!api.query){FreeLibrary(dll);return false;}
    *this=api; // Pinned plugin retains the module across feature changes.
    return true;
  }
};
struct FsrCamera {
  float vertical{},near_plane{};
  static FsrCamera Projection(const float* m){
    // UE reversed infinite perspective, in centimetres.
    if(!std::isfinite(m[5])||m[5]==0||m[10]!=0||m[11]!=1||
       !std::isfinite(m[14])||m[14]<=0||m[15]!=0)return {};
    return {2.f*std::atan(1.f/std::abs(m[5])),m[14]};
  }
  bool Valid()const{return vertical>0&&vertical<3.142f&&near_plane>0&&std::isfinite(near_plane);}
};

// One context per mode, owned by the same RHI submitter as the scene stream.
class FsrStream {
  friend class FsrWarmup;
  using Clock=std::chrono::steady_clock;
  Clock::time_point previous_{};
  ffxContext context_{};
  ID3D12GraphicsCommandList* recorded_{};
  uint64_t completed_{};
  FsrApi* api_;
  FullTensor tensor_;
  // Selection belongs to this activation, independent of lazy DLL loading.
  const FsrModel model_;
 public:
  explicit FsrStream(FsrApi* api,FsrModel model=FsrModel::automatic):api_(api),model_(model){}
  unsigned TensorPasses()const{return tensor_.last;}
  bool Enabled()const{return api_!=nullptr;}
  char provider[96]="unknown";
  bool Open(ID3D12Device* device,const RuntimeConfig& config){
    if(!api_||!api_->create||context_)return false;
    ffxCreateContextDescUpscaleVersion version{{FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION,nullptr},FFX_UPSCALER_VERSION};
    ffxCreateBackendDX12Desc backend{{FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12,&version.header},device};
    ffxCreateContextDescUpscale desc{};
    desc.header={FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE,&backend.header};
    desc.flags=FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE|FFX_UPSCALE_ENABLE_AUTO_EXPOSURE|
      FFX_UPSCALE_ENABLE_DEPTH_INVERTED|FFX_UPSCALE_ENABLE_DEPTH_INFINITE;
    desc.maxRenderSize={config.width,config.height};
    desc.maxUpscaleSize={config.output_width,config.output_height};
    // Refusal before recording is recoverable. Never retry a dispatch.
    const bool requested=model_!=FsrModel::automatic;
    if(!requested||!api_->CreateInt8(context_,&desc.header,model_)){
      if(context_)return false;
      if(requested||api_->create(&context_,&desc.header,nullptr)!=FFX_API_RETURN_OK||!context_){
        if(!api_->Analytical(context_,device,desc))return false;
      }
    }
    ffxQueryGetProviderVersion query{};
    query.header.type=FFX_API_QUERY_DESC_TYPE_GET_PROVIDER_VERSION;
    if(api_->query(&context_,&query.header)==FFX_API_RETURN_OK&&query.versionName)
      strncpy_s(provider,query.versionName,_TRUNCATE);
    if(requested&&std::strcmp(provider,"4.1.2")!=0&&std::strcmp(provider,"3.1.6")!=0){
      api_->destroy(&context_,nullptr);
      return false;
    }
    if(model_==FsrModel::full_navi2&&!std::strcmp(provider,"4.1.2"))tensor_.Open(device,config,api_->tensor_load);
    return true;
  }
  bool Record(ID3D12GraphicsCommandList* list,const RuntimeConfig& config,const RuntimeFrame& f,FsrCamera camera){
    if(!context_||recorded_||!list||!camera.Valid()||!f.jitter_proven||
       !f.color||!f.depth||!f.motion||!f.output)return false;
    ffxDispatchDescUpscale d{};
    d.header.type=FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    d.commandList=list;
    d.color=ffxApiGetResourceDX12(f.color);
    d.depth=ffxApiGetResourceDX12(f.depth);
    d.motionVectors=ffxApiGetResourceDX12(f.motion);
    d.output=ffxApiGetResourceDX12(f.output,FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    d.jitterOffset={f.jitter_x,f.jitter_y};
    d.motionVectorScale={1.f,1.f};
    d.renderSize={config.width,config.height};
    d.upscaleSize={config.output_width,config.output_height};
    const auto now=Clock::now();
    d.frameTimeDelta=previous_==Clock::time_point{}?16.67f:
      std::clamp(std::chrono::duration<float,std::milli>(now-previous_).count(),0.1f,1000.f);
    d.preExposure=f.pre_exposure>0?f.pre_exposure:1.f;
    d.reset=f.reset!=0;
    d.cameraNear=(std::numeric_limits<float>::max)();
    d.cameraFar=camera.near_plane;
    d.cameraFovAngleVertical=camera.vertical;
    d.viewSpaceToMetersFactor=.01f;
    recorded_=list;
    if(!tensor_.Record(list,[&]{return api_->dispatch(&context_,&d.header)==FFX_API_RETURN_OK;}))return false;
    previous_=now;
    return true;
  }
  bool Submitted(ID3D12GraphicsCommandList* list){
    if(!list||list!=recorded_)return false;
    recorded_=nullptr;return true;
  }
  bool Complete(uint64_t n){if(n!=completed_+1)return false;completed_=n;return true;}
  bool Close(uint64_t last){
    if(recorded_||completed_!=last)return false;
    if(context_&&api_->destroy(&context_,nullptr)!=FFX_API_RETURN_OK)return false;
    tensor_.Close();context_=nullptr;return true;
  }
};
// Cold INT8 pipelines compile on the first dispatch. Record them on an
// isolated, never submitted list. A fresh live context owns real history.
class FsrWarmup final {
  template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
  Ptr<ID3D12Device> device_;
  FsrApi api_{};
  FsrModel model_{};
  RuntimeConfig config_{};
  // Copy SDK metadata before the disposable context goes away. Cache hits
  // must report their own provider even after warming a different model.
  std::array<char,96> version_{};
  struct Entry { RuntimeConfig config{};FsrModel model{};std::array<char,96> version{}; };
  Entry recent_[12]{};
  unsigned next_=0;
  enum class State { idle, running, ready, refused };
  std::atomic<State> state_{State::idle};
  bool Compile(){
    Ptr<ID3D12CommandAllocator> allocator;
    Ptr<ID3D12GraphicsCommandList> list;
    if(FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)))||
       FAILED(device_->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator.Get(),nullptr,IID_PPV_ARGS(&list))))return false;
    Ptr<ID3D12Resource> images[4];
    constexpr DXGI_FORMAT formats[]={DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R32_FLOAT,
                                    DXGI_FORMAT_R16G16_FLOAT,DXGI_FORMAT_R16G16B16A16_FLOAT};
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask=heap.VisibleNodeMask=1;
    for(unsigned i=0;i<4;++i){
      const D3D12_RESOURCE_DESC desc{D3D12_RESOURCE_DIMENSION_TEXTURE2D,0,
        i==3?config_.output_width:config_.width,i==3?config_.output_height:config_.height,
        1,1,formats[i],{1,0},D3D12_TEXTURE_LAYOUT_UNKNOWN,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS};
      if(FAILED(device_->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
          i==3?D3D12_RESOURCE_STATE_UNORDERED_ACCESS:D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
          nullptr,IID_PPV_ARGS(&images[i]))))return false;
    }
    FsrStream scratch(&api_,model_);
    const auto start=GetTickCount64();
    if(!scratch.Open(device_.Get(),config_))return false;
    strcpy_s(version_.data(),version_.size(),scratch.provider);
    create_ms=GetTickCount64()-start;
    RuntimeFrame frame{images[0].Get(),images[1].Get(),images[2].Get(),images[3].Get()};
    frame.reset=frame.jitter_proven=1;
    frame.jitter_y=-1.f/6;
    const bool ok=(model_==FsrModel::automatic||!std::strcmp(scratch.provider,"4.1.2"))&&
      scratch.Record(list.Get(),config_,frame,{1.f,10.f});
    record_ms=GetTickCount64()-start-create_ms;
    const auto result=list->Close();
    list.Reset();
    scratch.recorded_=nullptr; // No queue exists for this disposable list.
    return scratch.Close(0)&&ok&&SUCCEEDED(result);
  }
  static void CALLBACK Work(PTP_CALLBACK_INSTANCE,void* context) noexcept {
    auto& job=*static_cast<FsrWarmup*>(context);
    const bool ok=job.Compile();
    job.state_.store(ok?State::ready:State::refused);
  }
 public:
  ULONGLONG create_ms{},record_ms{};
  bool Running()const{return state_.load()==State::running;}
  bool Ready()const{return state_.load()==State::ready;}
  // Controller only. The worker publishes the copy with State::ready.
  const char* Provider()const noexcept{return Ready()?version_.data():nullptr;}
  // Single controller writer. The pinned plugin owns this job across
  // cancellations. No callback references a cycle, game texture or queue.
  void Start(ID3D12Device* device,const FsrApi& api,const RuntimeConfig& config,FsrModel model){
    if(Running())return;
    if(device_.Get()!=device){
      for(auto& entry:recent_)entry={};
    }else{
      if(Ready()){
        if(config_==config&&model_==model){create_ms=record_ms=0;return;}
        recent_[next_++%12]={config_,model_,version_};
      }
      for(const auto& entry:recent_){
        if(entry.config.width&&entry.config==config&&entry.model==model){
          config_=config;model_=model;version_=entry.version;create_ms=record_ms=0;
          state_=State::ready;
          return;
        }
      }
    }
    device_=device;api_=api;config_=config;model_=model;create_ms=record_ms=0;
    state_=State::running;
    if(!TrySubmitThreadpoolCallback(Work,this,nullptr))state_=State::refused;
  }
};
} // namespace bl3::ngx
