#pragma once
// SDK-free addon-side client for the delayed BL3NGXRuntime* helper ABI.
// The helper module itself is intentionally kept outside this type; the live addon
// may retain that HMODULE for process lifetime. This client owns only the opaque
// runtime handle and refuses uncertain reuse/cleanup.
#include "runtime_api.hpp"
#include "private_output/evaluation_backend.hpp"
#include <cstdint>

namespace bl3::ngx {

struct RuntimeExports {
  RuntimeOpenFunction open=nullptr;
  RuntimeRecordFunction record=nullptr;
  RuntimeSubmittedFunction submitted=nullptr;
  RuntimeCompleteFunction complete=nullptr;
  RuntimeCloseFunction close=nullptr;
  bool Valid() const {return open&&record&&submitted&&complete&&close;}
};

class RuntimeClient final {
 public:
  explicit RuntimeClient(RuntimeExports exports):exports_(exports){}
  RuntimeClient(const RuntimeClient&)=delete;
  RuntimeClient& operator=(const RuntimeClient&)=delete;
  ~RuntimeClient()=default; // no implicit helper cleanup or module unload

  bool BindExports(RuntimeExports exports) noexcept {
    if(exports_.Valid()||!exports.Valid()||handle_||blocked_||device_||queue_||
       status_.phase!=RuntimePhase::closed)return false;
    exports_=exports;return true; // immutable for the retained client's lifetime
  }

  bool Open(ID3D12Device* device,uint64_t direct_queue,const wchar_t* cache,const wchar_t* features,
            const RuntimeConfig& config) noexcept {
    if(!exports_.Valid()||handle_||blocked_||!device||!direct_queue||!cache||!features)return false;
    RuntimeHandle handle=nullptr;RuntimeStatus status{};
    const int transport=exports_.open(kRuntimeAbi,sizeof(RuntimeConfig),sizeof(RuntimeStatus),
      device,direct_queue,cache,features,&config,&handle,&status);
    status_=status;
    if(handle)handle_=handle; // retain even if transport reports an uncertain failure
    if(!transport){blocked_=true;return false;}
    if(!status.call_succeeded||!status.opened||status.phase!=RuntimePhase::ready||!handle_) {
      if(status.cleanup_debt||handle_)blocked_=true;
      return false;
    }
    device_=device;queue_=direct_queue;config_=config;
    return true;
  }

  bool Record(ID3D12GraphicsCommandList* list,uint64_t recording_generation,const RuntimeFrame& frame) noexcept {
    if(!Ready()||!list||!recording_generation)return false;
    recorded_once_=true;
    RuntimeStatus status{};
    const int transport=exports_.record(kRuntimeAbi,sizeof(RuntimeStatus),handle_,list,recording_generation,&frame,&status);
    status_=status;
    if(!transport){blocked_=true;return false;}
    if(!status.call_succeeded||status.phase!=RuntimePhase::recorded||!status.requires_submission) {
      if(status.cleanup_debt||status.requires_submission||status.phase==RuntimePhase::recorded)blocked_=true;
      return false;
    }
    return true;
  }

  bool Submitted(ID3D12GraphicsCommandList* list,uint64_t recording_generation,
                 uint64_t queue,uint64_t fence,uint64_t value) noexcept {
    if(!handle_||blocked_||status_.phase!=RuntimePhase::recorded||
       !list||!recording_generation||!queue||!fence||!value)return false;
    RuntimeStatus status{};
    const int transport=exports_.submitted(kRuntimeAbi,sizeof(RuntimeStatus),handle_,list,recording_generation,
      queue,fence,value,&status);
    status_=status;
    if(!transport){blocked_=true;return false;}
    if(!status.call_succeeded||status.phase!=RuntimePhase::submitted||status.requires_submission) {
      blocked_=true;return false;
    }
    return true;
  }

  bool Complete(uint64_t fence,uint64_t completed) noexcept {
    if(!handle_||blocked_||status_.phase!=RuntimePhase::submitted||!fence)return false;
    RuntimeStatus status{};
    const int transport=exports_.complete(kRuntimeAbi,sizeof(RuntimeStatus),handle_,fence,completed,&status);
    status_=status;
    if(!transport){blocked_=true;return false;}
    if(!status.call_succeeded||status.phase!=RuntimePhase::ready||status.requires_submission) {
      blocked_=true;return false;
    }
    return true;
  }

  bool Close() noexcept {
    if(!handle_)return !blocked_;
    if(status_.phase==RuntimePhase::recorded||status_.phase==RuntimePhase::submitted)return false;
    RuntimeStatus status{};
    const int transport=exports_.close(kRuntimeAbi,sizeof(RuntimeStatus),handle_,&status);
    status_=status;
    if(!transport){blocked_=true;return false;}
    if(!status.call_succeeded||status.cleanup_debt||status.phase!=RuntimePhase::closed) {
      blocked_=true;return false;
    }
    handle_=nullptr;device_=nullptr;queue_=0;config_={};return true;
  }

  bool Ready() const noexcept {
    return exports_.Valid()&&handle_&&!blocked_&&status_.opened&&status_.phase==RuntimePhase::ready;
  }
  bool HasRecorded() const noexcept {return recorded_once_;}
  bool Blocked() const noexcept {return blocked_||status_.cleanup_debt!=0;}
  ID3D12Device* Device() const noexcept {return device_;}
  uint64_t Queue() const noexcept {return queue_;}
  const RuntimeConfig& Config() const noexcept {return config_;}
  RuntimeHandle Handle() const noexcept {return handle_;}
  const RuntimeStatus& Status() const noexcept {return status_;}

 private:
  ID3D12Device* device_=nullptr;uint64_t queue_=0;RuntimeConfig config_{};
  RuntimeExports exports_{};
  RuntimeHandle handle_=nullptr;
  RuntimeStatus status_{};
  bool blocked_=false,recorded_once_=false;
};

class RuntimeRecordBackend final:public private_output::NgxRecordBackend {
 public:
  explicit RuntimeRecordBackend(RuntimeClient& client):client_(client){}
  bool Record(ID3D12GraphicsCommandList* list,uint64_t recording_generation,
              const private_output::EvaluationFrame& frame) noexcept override {
    RuntimeFrame input;
    input.color=frame.color;input.depth=frame.depth;input.motion=frame.motion;input.output=frame.output;
    input.jitter_x=frame.jitter_x;input.jitter_y=frame.jitter_y;
    input.pre_exposure=frame.pre_exposure;input.exposure_scale=frame.exposure_scale;input.frame_ms=frame.frame_ms;
    input.reset=frame.reset?1u:0u;input.jitter_proven=frame.jitter_proven?1u:0u;
    return client_.Record(list,recording_generation,input);
  }
 private:
  RuntimeClient& client_;
};

} // namespace bl3::ngx

