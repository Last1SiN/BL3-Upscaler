#pragma once
// Internal recording/lifetime contract, not a live-game input validator.
// The owner supplies an addon-owned direct command list, converted private
// textures, exact states and native submission/fence receipts. Never call from
// DllMain. Close explicitly after completion; the destructor makes no SDK calls.
#include "../sdk_backend.hpp"
#include "../bl3_model_preset.hpp"
#include "evaluation_backend.hpp"
#include <nvsdk_ngx_helpers.h>
#include <cmath>
#include <limits>

namespace bl3::ngx::private_output {
struct Config {
  uint32_t width=0,height=0,output_width=0,output_height=0;
  NVSDK_NGX_PerfQuality_Value quality=NVSDK_NGX_PerfQuality_Value_Balanced;
  bool hdr=true;
  bool auto_exposure=false;
  bool Valid() const {
    return width && height && width<=output_width && height<=output_height &&
      quality>=NVSDK_NGX_PerfQuality_Value_MaxPerf && quality<=NVSDK_NGX_PerfQuality_Value_DLAA;
  }
};
struct Frame {
  ID3D12Resource *color=nullptr,*depth=nullptr,*motion=nullptr,*output=nullptr;
  float jitter_x=0,jitter_y=0,pre_exposure=0,exposure_scale=0,frame_ms=0;
  bool reset=false,jitter_proven=false;
  bool Valid() const {
    return color && depth && motion && output && color!=depth && color!=motion &&
      color!=output && depth!=motion && depth!=output && motion!=output &&
      jitter_proven && std::isfinite(jitter_x) && std::isfinite(jitter_y) &&
      std::isfinite(pre_exposure) && pre_exposure>=0 &&
      std::isfinite(exposure_scale) && exposure_scale>=0 &&
      std::isfinite(frame_ms) && frame_ms>=0;
  }
};
struct EvaluationBackend {
  virtual ~EvaluationBackend()=default;
  virtual NVSDK_NGX_Result Init(ID3D12Device*,const wchar_t*,const wchar_t*) noexcept=0;
  virtual NVSDK_NGX_Result Parameters(NVSDK_NGX_Parameter**) noexcept=0;
  virtual NVSDK_NGX_Result Create(ID3D12GraphicsCommandList*,NVSDK_NGX_Parameter*,const Config&,NVSDK_NGX_Handle**) noexcept=0;
  virtual NVSDK_NGX_Result Evaluate(ID3D12GraphicsCommandList*,NVSDK_NGX_Handle*,NVSDK_NGX_Parameter*,const Config&,const Frame&,bool) noexcept=0;
  virtual NVSDK_NGX_Result Release(NVSDK_NGX_Handle*) noexcept=0;
  virtual NVSDK_NGX_Result Destroy(NVSDK_NGX_Parameter*) noexcept=0;
  virtual NVSDK_NGX_Result Shutdown(ID3D12Device*) noexcept=0;
};
constexpr auto ResolveHint(ModelHint hint,NVSDK_NGX_PerfQuality_Value quality) noexcept {
  if(hint==ModelHint::automatic)hint=AutomaticPreset(static_cast<RuntimeQuality>(quality));
  if(hint==ModelHint::k)return NVSDK_NGX_DLSS_Hint_Render_Preset_K;
  return hint==ModelHint::l?NVSDK_NGX_DLSS_Hint_Render_Preset_L:NVSDK_NGX_DLSS_Hint_Render_Preset_M;
}
static_assert(ResolveHint(ModelHint::automatic,NVSDK_NGX_PerfQuality_Value_DLAA)==NVSDK_NGX_DLSS_Hint_Render_Preset_K);
static_assert(ResolveHint(ModelHint::automatic,NVSDK_NGX_PerfQuality_Value_MaxQuality)==NVSDK_NGX_DLSS_Hint_Render_Preset_K);
static_assert(ResolveHint(ModelHint::automatic,NVSDK_NGX_PerfQuality_Value_Balanced)==NVSDK_NGX_DLSS_Hint_Render_Preset_K);
static_assert(ResolveHint(ModelHint::automatic,NVSDK_NGX_PerfQuality_Value_MaxPerf)==NVSDK_NGX_DLSS_Hint_Render_Preset_M);
static_assert(ResolveHint(ModelHint::automatic,NVSDK_NGX_PerfQuality_Value_UltraPerformance)==NVSDK_NGX_DLSS_Hint_Render_Preset_L);
static_assert(ResolveHint(ModelHint::k,NVSDK_NGX_PerfQuality_Value_DLAA)==NVSDK_NGX_DLSS_Hint_Render_Preset_K);
static_assert(ResolveHint(ModelHint::l,NVSDK_NGX_PerfQuality_Value_MaxQuality)==NVSDK_NGX_DLSS_Hint_Render_Preset_L);
static_assert(ResolveHint(ModelHint::m,NVSDK_NGX_PerfQuality_Value_UltraPerformance)==NVSDK_NGX_DLSS_Hint_Render_Preset_M);
// Optional device-scoped initialization, independent of feature lifetime.
struct RuntimeLease {
  virtual ~RuntimeLease()=default;
  virtual bool Borrow(ID3D12Device*,const wchar_t*,const wchar_t*)noexcept=0;
  virtual bool Return(ID3D12Device*)noexcept=0;
};
class SdkEvaluationBackend final:public EvaluationBackend {
  ModelHint hint_=ModelHint::automatic;
  RuntimeLease* runtime_{};
 public:
  SdkEvaluationBackend()=default;
  explicit SdkEvaluationBackend(ModelHint hint,RuntimeLease* runtime=nullptr):hint_(hint),runtime_(runtime){}
  NVSDK_NGX_Result Init(ID3D12Device* d,const wchar_t* c,const wchar_t* f) noexcept override {
    if(runtime_)return runtime_->Borrow(d,c,f)?NVSDK_NGX_Result_Success:NVSDK_NGX_Result_Fail;
    return sdk_.Init(d,c,f);
  }
  NVSDK_NGX_Result Parameters(NVSDK_NGX_Parameter** p) noexcept override {return sdk_.Capabilities(p);}
  NVSDK_NGX_Result Create(ID3D12GraphicsCommandList* list,NVSDK_NGX_Parameter* p,const Config& c,NVSDK_NGX_Handle** h) noexcept override {
    // Request the selected transformer preset. A driver override can supersede this hint.
    const auto preset=ResolveHint(hint_,c.quality);
    p->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_DLAA,static_cast<int>(preset));
    p->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Quality,static_cast<int>(preset));
    p->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Balanced,static_cast<int>(preset));
    p->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Performance,static_cast<int>(preset));
    p->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_UltraPerformance,static_cast<int>(preset));
    NVSDK_NGX_DLSS_Create_Params v{};
    v.Feature={c.width,c.height,c.output_width,c.output_height,c.quality};
    v.InFeatureCreateFlags=NVSDK_NGX_DLSS_Feature_Flags_MVLowRes|NVSDK_NGX_DLSS_Feature_Flags_DepthInverted|
      (c.hdr?NVSDK_NGX_DLSS_Feature_Flags_IsHDR:0)|
      (c.auto_exposure?NVSDK_NGX_DLSS_Feature_Flags_AutoExposure:0);
    // Converted vectors are unjittered previous-minus-current pixels.
    return NGX_D3D12_CREATE_DLSS_EXT(list,1,1,h,p,&v);
  }
  NVSDK_NGX_Result Evaluate(ID3D12GraphicsCommandList* list,NVSDK_NGX_Handle* h,NVSDK_NGX_Parameter* p,const Config& c,const Frame& f,bool reset) noexcept override {
    NVSDK_NGX_D3D12_DLSS_Eval_Params v{};
    v.Feature.pInColor=f.color;v.Feature.pInOutput=f.output;
    v.pInDepth=f.depth;v.pInMotionVectors=f.motion;
    v.InJitterOffsetX=f.jitter_x;v.InJitterOffsetY=f.jitter_y;
    v.InRenderSubrectDimensions={c.width,c.height};v.InReset=reset?1:0;
    v.InMVScaleX=1;v.InMVScaleY=1;
    v.InPreExposure=f.pre_exposure;v.InExposureScale=f.exposure_scale;
    v.InFrameTimeDeltaInMsec=f.frame_ms;
    return NGX_D3D12_EVALUATE_DLSS_EXT(list,h,p,&v);
  }
  NVSDK_NGX_Result Release(NVSDK_NGX_Handle* h) noexcept override {return NVSDK_NGX_D3D12_ReleaseFeature(h);}
  NVSDK_NGX_Result Destroy(NVSDK_NGX_Parameter* p) noexcept override {return sdk_.Destroy(p);}
  NVSDK_NGX_Result Shutdown(ID3D12Device* d) noexcept override {
    if(runtime_)return runtime_->Return(d)?NVSDK_NGX_Result_Success:NVSDK_NGX_Result_Fail;
    return sdk_.Shutdown(d);
  }
 private:SdkBackend sdk_;
};
enum class Phase {closed,ready,recorded,submitted,failed,cleanup_failed};
struct Result {
  Phase phase=Phase::closed;
  NVSDK_NGX_Result init=NVSDK_NGX_Result_Fail,parameters=NVSDK_NGX_Result_Fail;
  NVSDK_NGX_Result create=NVSDK_NGX_Result_Fail,evaluate=NVSDK_NGX_Result_Fail;
  NVSDK_NGX_Result release=NVSDK_NGX_Result_Fail,destroy=NVSDK_NGX_Result_Fail,shutdown=NVSDK_NGX_Result_Fail;
  uint64_t recorded_evaluations=0,completed_evaluations=0;
};
class Session {
 public:
  explicit Session(EvaluationBackend& b):backend_(b){}
  Session(const Session&)=delete;Session& operator=(const Session&)=delete;
  bool Open(ID3D12Device* d,uint64_t direct_queue,const wchar_t* cache,const wchar_t* features,const Config& c) {
    if(result_.phase!=Phase::closed || !d || !direct_queue || !cache || !*cache || !features || !*features || !c.Valid())return false;
    result_={};config_=c;device_=d;queue_=direct_queue;
    result_.init=backend_.Init(d,cache,features);
    if(!NVSDK_NGX_SUCCEED(result_.init)){device_=nullptr;queue_=0;return false;}
    initialized_=true;result_.phase=Phase::failed;
    result_.parameters=backend_.Parameters(&parameters_);
    int available=0,driver=1;
    if(!NVSDK_NGX_SUCCEED(result_.parameters) || !parameters_ ||
      !NVSDK_NGX_SUCCEED(parameters_->Get(NVSDK_NGX_Parameter_SuperSampling_Available,&available)) || available!=1 ||
      !NVSDK_NGX_SUCCEED(parameters_->Get(NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver,&driver)) || driver!=0)return false;
    result_.phase=Phase::ready;return true;
  }
  bool Record(ID3D12GraphicsCommandList* private_list,uint64_t recording_generation,const Frame& frame) {
    if(result_.phase!=Phase::ready || !private_list || !recording_generation || !frame.Valid())return false;
    // A failed SDK call may already have recorded GPU work: completion is still
    // required before releasing its feature/map/device or caller-owned resources.
    list_=private_list;generation_=recording_generation;result_.phase=Phase::recorded;batch_succeeded_=false;
    if(!feature_) {
      result_.create=backend_.Create(list_,parameters_,config_,&feature_);
      if(!NVSDK_NGX_SUCCEED(result_.create) || !feature_) {failed_=true;return false;}
    }
    result_.evaluate=backend_.Evaluate(list_,feature_,parameters_,config_,frame,first_ || frame.reset);
    batch_succeeded_=NVSDK_NGX_SUCCEED(result_.evaluate);
    if(batch_succeeded_)++result_.recorded_evaluations;else failed_=true;
    return batch_succeeded_;
  }
  // Only for owners retaining each slot through its own real fence receipt.
  // Advancing the recording cursor does not complete prior submissions.
  bool RecordOrdered(ID3D12GraphicsCommandList* list,uint64_t generation,const Frame& frame,
                     uint64_t queue,uint64_t fence) {
    if(queue!=queue_||!fence||!generation||generation!=fence_value_+1||
       (fence_&&fence_!=fence)||!list||!frame.Valid())return false;
    if(result_.phase==Phase::submitted) {
      if(!batch_succeeded_||failed_||generation_!=fence_value_||list_==list)return false;
      first_=false;
      result_.phase=Phase::ready;
    }
    return Record(list,generation,frame);
  }
  bool Submitted(ID3D12GraphicsCommandList* list,uint64_t generation,uint64_t queue,uint64_t fence,uint64_t value) {
    if(result_.phase!=Phase::recorded || list!=list_ || generation!=generation_ || queue!=queue_ || !fence || !value ||
      value==std::numeric_limits<uint64_t>::max() || (fence_ && (fence!=fence_ || value<=fence_value_)))return false;
    // Only after ExecuteCommandLists and a successful Signal on that same queue.
    fence_=fence;fence_value_=value;result_.phase=Phase::submitted;return true;
  }
  bool Complete(uint64_t fence,uint64_t completed) {
    if(result_.phase!=Phase::submitted || fence!=fence_ || completed==std::numeric_limits<uint64_t>::max() || completed<fence_value_)return false;
    result_.completed_evaluations=result_.recorded_evaluations;
    if(batch_succeeded_)first_=false;
    list_=nullptr;generation_=0;result_.phase=failed_?Phase::failed:Phase::ready;return true;
  }
  bool Close() {
    if(result_.phase==Phase::recorded || result_.phase==Phase::submitted || result_.phase==Phase::cleanup_failed)return false;
    if(feature_) {
      result_.release=backend_.Release(feature_);
      if(!NVSDK_NGX_SUCCEED(result_.release)){result_.phase=Phase::cleanup_failed;return false;}
      feature_=nullptr;
    }
    if(parameters_) {
      result_.destroy=backend_.Destroy(parameters_);
      if(!NVSDK_NGX_SUCCEED(result_.destroy)){result_.phase=Phase::cleanup_failed;return false;}
      parameters_=nullptr;
    }
    if(initialized_) {
      result_.shutdown=backend_.Shutdown(device_);
      if(!NVSDK_NGX_SUCCEED(result_.shutdown)){result_.phase=Phase::cleanup_failed;return false;}
    }
    initialized_=false;device_=nullptr;queue_=0;fence_=0;fence_value_=0;failed_=false;first_=true;
    result_.phase=Phase::closed;return true;
  }
  const Result& Status() const {return result_;}
 private:
  EvaluationBackend& backend_;Result result_;Config config_;
  ID3D12Device* device_=nullptr;NVSDK_NGX_Parameter* parameters_=nullptr;NVSDK_NGX_Handle* feature_=nullptr;
  ID3D12GraphicsCommandList* list_=nullptr;
  uint64_t queue_=0,generation_=0,fence_=0,fence_value_=0;
  bool initialized_=false,failed_=false,first_=true,batch_succeeded_=false;
};

class SessionRecordAdapter final:public NgxRecordBackend {
 public:
  explicit SessionRecordAdapter(Session& session):session_(session){}
  bool Record(ID3D12GraphicsCommandList* list,uint64_t generation,const EvaluationFrame& input) noexcept override {
    if(!input.Valid())return false;
    Frame frame;
    frame.color=input.color;frame.depth=input.depth;frame.motion=input.motion;frame.output=input.output;
    frame.jitter_x=input.jitter_x;frame.jitter_y=input.jitter_y;
    frame.pre_exposure=input.pre_exposure;frame.exposure_scale=input.exposure_scale;frame.frame_ms=input.frame_ms;
    frame.reset=input.reset;frame.jitter_proven=input.jitter_proven;
    return session_.Record(list,generation,frame);
  }
 private:
  Session& session_;
};
} // namespace bl3::ngx::private_output
