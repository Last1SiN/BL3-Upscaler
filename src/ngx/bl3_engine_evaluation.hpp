#pragma once
#include "bl3_engine_publish.hpp"
#include "private_output/conversion_pipeline_native.hpp"
#include "runtime_client.hpp"
#include "private_output/session.hpp"
#include "private_output/frame_scalars.hpp"
#include "bl3_fsr.hpp"
#include <atomic>
#include <string>
#include <wrl/client.h>

namespace bl3::ngx {

namespace private_output {
// The pinned game plugin owns one SDK initialization for its D3D12 device.
// A mode change still retires all GPU work, the feature and its parameter map.
// Never call SDK shutdown from static destruction or under the loader lock.
class DeviceRuntime final:public RuntimeLease {
  enum class State { cold, loading, ready, borrowed, failed };
  std::atomic<State> state_{State::cold};
  Microsoft::WRL::ComPtr<ID3D12Device> device_;
  std::wstring cache_,features_;
  SdkBackend sdk_;
  static void CALLBACK Load(PTP_CALLBACK_INSTANCE,void* context) noexcept {
    auto& r=*static_cast<DeviceRuntime*>(context);
    const auto result=r.sdk_.Init(r.device_.Get(),r.cache_.c_str(),r.features_.c_str());
    bool available=false;
    if(NVSDK_NGX_SUCCEED(result)){
      NVSDK_NGX_Parameter* params=nullptr;
      int supported=0,update=1;
      available=NVSDK_NGX_SUCCEED(r.sdk_.Capabilities(&params))&&params&&
        NVSDK_NGX_SUCCEED(params->Get(NVSDK_NGX_Parameter_SuperSampling_Available,&supported))&&supported==1&&
        NVSDK_NGX_SUCCEED(params->Get(NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver,&update))&&update==0;
      if(params&&!NVSDK_NGX_SUCCEED(r.sdk_.Destroy(params)))available=false;
      if(!available)r.sdk_.Shutdown(r.device_.Get());
    }
    r.state_.store(available?State::ready:State::failed);
  }
 public:
  DeviceRuntime(const wchar_t* cache,const wchar_t* features):cache_(cache),features_(features){}
  bool Cold()const noexcept{return state_.load()==State::cold;}
  bool Loading()const noexcept{return state_.load()==State::loading;}
  bool Active()const noexcept{
    const auto state=state_.load();
    return state==State::ready||state==State::borrowed;
  }
  bool Ready()const noexcept{return state_.load()==State::ready;}
  bool Failed()const noexcept{return state_.load()==State::failed;}
  bool Compatible(ID3D12Device* device)const noexcept{
    return Cold()||device_.Get()==device;
  }
  // Owner outlives the callback. No scene, command list or session is captured.
  bool Start(ID3D12Device* device)noexcept{
    State cold=State::cold;
    if(!device||!state_.compare_exchange_strong(cold,State::loading))return false;
    device_=device;
    if(TrySubmitThreadpoolCallback(Load,this,nullptr))return true;
    device_.Reset();state_=State::failed;return false;
  }
  bool Borrow(ID3D12Device* device,const wchar_t* cache,const wchar_t* features)noexcept override{
    State ready=State::ready;
    return Ready()&&device==device_.Get()&&cache&&features&&cache_==cache&&features_==features&&
      state_.compare_exchange_strong(ready,State::borrowed);
  }
  bool Return(ID3D12Device* device)noexcept override{
    State borrowed=State::borrowed;
    return device==device_.Get()&&state_.compare_exchange_strong(borrowed,State::ready);
  }
  // For explicit teardown by a finite host, after the last borrow is returned.
  bool Close()noexcept{
    State ready=State::ready;
    if(!state_.compare_exchange_strong(ready,State::failed))return false;
    if(!NVSDK_NGX_SUCCEED(sdk_.Shutdown(device_.Get())))return false;
    device_.Reset();state_=State::cold;return true;
  }
};
}

// Runtime-observed NGX feature config, mirrored for the report. Records exactly
// what EngineStream::Open handed to the SDK so the actual Create params are
// auditable from the log rather than inferred from the scale alone.
inline std::atomic<uint32_t> ngx_feature_width{},ngx_feature_height{};
inline std::atomic<uint32_t> ngx_feature_outw{},ngx_feature_outh{};
inline std::atomic<uint32_t> ngx_feature_quality{},ngx_feature_hdr{},ngx_feature_autoexp{};

// One feature and queue timeline for all slots. Only the RHI submitter
// accesses the session. A failed recording or signal blocks further reuse.
class EngineStream final {
  private_output::SdkEvaluationBackend backend_;
  FsrStream fsr_{nullptr};
  private_output::Session session_{backend_};
  ID3D12CommandQueue* queue_=nullptr;
  RuntimeConfig config_{};
  uint64_t last_=0;
  static uint64_t Id(const void* p){return reinterpret_cast<uintptr_t>(p);}
 public:
  EngineStream()=default;
  explicit EngineStream(private_output::ModelHint hint,private_output::DeviceRuntime* runtime=nullptr,
                        FsrApi* fsr=nullptr,FsrModel model=FsrModel::automatic):backend_(hint,runtime),fsr_(fsr,model){}
  const char* Provider()const{return fsr_.provider;}
  unsigned TensorPasses()const{return fsr_.TensorPasses();}
  Microsoft::WRL::ComPtr<ID3D12Fence> fence;
  bool Open(ID3D12Device* device,ID3D12CommandQueue* queue,const wchar_t* cache,
            const wchar_t* features,const RuntimeConfig& config) {
    if(queue_)return queue_==queue&&config==config_;
    if(FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence))))return false;
    if(fsr_.Enabled()){
      if(!fsr_.Open(device,config))return false;
    }else if(!session_.Open(device,Id(queue),cache,features,{config.width,config.height,
          config.output_width,config.output_height,
          static_cast<NVSDK_NGX_PerfQuality_Value>(config.quality),true,true}))return false;
    ngx_feature_width.store(config.width);
    ngx_feature_height.store(config.height);
    ngx_feature_outw.store(config.output_width);
    ngx_feature_outh.store(config.output_height);
    ngx_feature_quality.store(uint32_t(config.quality));
    ngx_feature_hdr.store(1);
    ngx_feature_autoexp.store(1);
    queue_=queue;
    config_=config;
    return true;
  }
  uint64_t Next()const {return last_+1;}
  bool Record(ID3D12GraphicsCommandList* list,uint64_t n,const RuntimeFrame& f,FsrCamera camera={}) {
    if(fsr_.Enabled())return n==Next()&&fsr_.Record(list,config_,f,camera);
    return n==Next()&&session_.RecordOrdered(list,n,{f.color,f.depth,f.motion,f.output,
      f.jitter_x,f.jitter_y,f.pre_exposure,f.exposure_scale,f.frame_ms,f.reset!=0,f.jitter_proven!=0},
      Id(queue_),Id(fence.Get()));
  }
  bool Submitted(ID3D12GraphicsCommandList* list,uint64_t n) {
    if(n!=Next()||!(fsr_.Enabled()?fsr_.Submitted(list):session_.Submitted(list,n,Id(queue_),Id(fence.Get()),n)))return false;
    last_=n;
    return true;
  }
  bool Complete(uint64_t n,uint64_t done) {
    return n<=last_&&done>=n&&done!=UINT64_MAX&&
      (fsr_.Enabled()?fsr_.Complete(n):(n<last_||session_.Complete(Id(fence.Get()),done)));
  }
  bool Close(){return fsr_.Enabled()?fsr_.Close(last_):session_.Close();}
};

// A retained NGX feature per sequence, one owned list per fenced slot.
// Never recycle descriptors, conversions or uploads before fence completion.
class EngineEvaluation final {
  template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
  using Pipeline=private_output::D3D12ConversionPipeline;
 public:
  using Textures=std::array<Ptr<ID3D12Resource>,3>;
  explicit EngineEvaluation(RuntimeExports exports,EngineStream* stream=nullptr):runtime_(exports),stream_(stream){}

  bool Prepare(ID3D12CommandQueue* queue,const Textures& inputs,const FrameUploads& data,
      std::span<const uint8_t> shader,const wchar_t* cache,const wchar_t* features,bool reset=true,bool profile=true) noexcept {
    if(!data.frame.Valid())return false;
    return PrepareInputs(queue,inputs,data,shader,cache,features,reset,profile);
  }

  struct SceneInputs {
    FsrCamera camera{};
    Bl3SceneFrame frame;
    std::array<uint8_t,2448> view;
  };
  // Only for the private output. The caller must establish texture state and
  // ordering before submitting. No graph reference survives in the upload.
  bool PrepareSceneInputs(ID3D12CommandQueue* queue,const Textures& inputs,const SceneInputs& data,
      std::span<const uint8_t> shader,const wchar_t* cache,const wchar_t* features,bool reset) noexcept {
    return PrepareAfterDrain(queue,inputs,data,shader,cache,features,reset,
      {D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
       D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE});
  }

  using SceneStates=std::array<uint32_t,3>;
  static bool SupportedSceneStates(SceneStates states) noexcept {
    for(size_t i=0;i<3;++i) {
      const auto s=states[i];
      if(!s)return false;
      if(i==1) {
        if(s!=D3D12_RESOURCE_STATE_DEPTH_WRITE&&(s&~0xe0u))return false;
      }else if(s!=D3D12_RESOURCE_STATE_RENDER_TARGET&&s!=D3D12_RESOURCE_STATE_UNORDERED_ACCESS&&
               (s&~0xc0u))return false;
    }
    return true;
  }
  bool PrepareAfterDrain(ID3D12CommandQueue* queue,const Textures& inputs,const SceneInputs& data,
      std::span<const uint8_t> shader,const wchar_t* cache,const wchar_t* features,bool reset,
      SceneStates states,bool routed=false,bool profile=false) noexcept {
    if(!SupportedSceneStates(states)||prepared_||sealed_||executed_)return false;
    for(size_t i=0;i<3;++i) {
      if(!inputs[i])return false;
      const auto flags=inputs[i]->GetDesc().Flags;
      if((states[i]==4&&!(flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET))||
         (states[i]==8&&!(flags&D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS))||
         ((states[i]&0x30)&&!(flags&D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)))return false;
    }
    scene_states_=states;
    const auto& f=data.frame;
    const auto decoded=Bl3SceneFrame::Decode(data.view,f.active,f.backing,f.display);
    if(!stream_||!decoded||!decoded->Supersampling()||decoded->jitter.x!=f.jitter.x||
       decoded->jitter.y!=f.jitter.y||decoded->number!=f.number||decoded->cut!=f.cut)return false;
    return PrepareInputs(queue,inputs,data,shader,cache,features,reset,profile,routed);
  }

 private:
  template<class Data>
  bool PrepareInputs(ID3D12CommandQueue* queue,const Textures& inputs,const Data& data,
      std::span<const uint8_t> shader,const wchar_t* cache,const wchar_t* features,bool reset,bool profile,bool routed=false) noexcept {
    constexpr bool direct=std::is_same_v<Data,SceneInputs>;
    const auto& f=data.frame;
    if(!queue||queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT)return false;
    const bool half=stream_&&uint64_t(f.active[0])*2==f.display[0]&&uint64_t(f.active[1])*2==f.display[1];
    // Map the actual render scale to the closest NGX quality preset instead of
    // labelling every non-50% scale "Balanced" (audit P2: 75% was 1.72x-labelled).
    RuntimeQuality quality=half?RuntimeQuality::max_performance:RuntimeQuality::balanced;
    if(!half&&f.display[0]&&f.display[1]) {
      const uint64_t pct=(uint64_t(f.active[0])*100u)/uint64_t(f.display[0]);
      if(pct<=42)quality=RuntimeQuality::ultra_performance;
      else if(pct<=54)quality=RuntimeQuality::max_performance;
      else if(pct<=63)quality=RuntimeQuality::balanced;
      // UltraQuality (77%) is rejected by the installed nvngx_dlss.dll with
      // 0xBAD00010 (UnsupportedParameter) РІР‚вЂќ audit810. 72..<100% falls back to
      // "Quality" (67%), the closest supported preset.
      else if(f.active[0]==f.display[0]&&f.active[1]==f.display[1])quality=RuntimeQuality::dlaa;
      else quality=RuntimeQuality::max_quality;
    }
    const RuntimeConfig config{f.active[0],f.active[1],f.display[0],f.display[1],quality,1};
    // Scene decode proved zero origin. Only exact-size RGBA16F views can
    // bypass the crop. Keep the same allocation layout across slot reuse.
    const bool borrow=direct&&routed&&f.active==f.backing&&inputs[0]&&
      inputs[0]->GetDesc().Format==DXGI_FORMAT_R16G16B16A16_FLOAT;
    const bool reuse=started_;
    if(reuse) {
      if(!completed_||executed_||direct!=direct_||routed!=routed_||(!direct&&(!gate_||!scene_ready_))||(!stream_&&!runtime_.Ready())||queue_.Get()!=queue||
         config_!=config||generation_==UINT64_MAX)return false;
      completed_=submitted_=scene_ready_=false;
      scene_.Reset();route_.Reset();gate_=nullptr;
      if(FAILED(allocator_->Reset())||FAILED(list_->Reset(allocator_.Get(),nullptr)))return false;
      ++generation_;
    } else {
      borrow_color_=borrow;started_=true;direct_=direct;routed_=routed;
      if(FAILED(queue->GetDevice(IID_PPV_ARGS(&device_))))return false;
      queue_=queue;
      config_=config;
    }
    if(borrow_color_!=borrow){
      borrow_color_=borrow;
      bindings_valid_=false;
    }
    output_size_=f.display;
    // Reuse only after Finish and while all original COM references are held.
    // The slot owns its upload buffer, targets and heap. View contents still change.
    bool repeat=false;
    if constexpr(direct)repeat=routed&&reuse&&bindings_valid_&&bound_backing_==f.backing&&
      inputs_[0].Get()==inputs[0].Get()&&inputs_[1].Get()==inputs[1].Get()&&inputs_[2].Get()==inputs[2].Get();
    bindings_valid_=false;
    if(!repeat)inputs_=inputs;
    if constexpr(direct) {
      if(!reuse) {
        const D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_UPLOAD,D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
          D3D12_MEMORY_POOL_UNKNOWN,1,1};
        const D3D12_RESOURCE_DESC desc{D3D12_RESOURCE_DIMENSION_BUFFER,0,2560,1,1,1,DXGI_FORMAT_UNKNOWN,
          {1,0},D3D12_TEXTURE_LAYOUT_ROW_MAJOR,D3D12_RESOURCE_FLAG_NONE};
        if(FAILED(device_->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
            D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&buffers_[1]))))return false;
        const D3D12_RANGE empty{};
        if(FAILED(buffers_[1]->Map(0,&empty,&mapped_view_))||!mapped_view_)return false;
      }
      // This owner's fence has completed before reuse. No CPU readback.
      std::memcpy(mapped_view_,data.view.data(),data.view.size());
    }else buffers_=data.buffers;
    if(!repeat){
      const std::array all{inputs[0].Get(),inputs[1].Get(),inputs[2].Get(),buffers_[1].Get(),buffers_[0].Get()};
      for(auto* r:std::span(all).first(direct?4:5)) {
        Ptr<ID3D12Device> owner;
        if(!r||FAILED(r->GetDevice(IID_PPV_ARGS(&owner)))||owner.Get()!=device_.Get())return false;
      }
      for(const auto& input:inputs) {
        D3D12_HEAP_PROPERTIES heap_properties{};
        D3D12_HEAP_FLAGS flags{};
        if(FAILED(input->GetHeapProperties(&heap_properties,&flags))||heap_properties.Type!=D3D12_HEAP_TYPE_DEFAULT||
           (flags&(D3D12_HEAP_FLAG_SHARED|D3D12_HEAP_FLAG_SHARED_CROSS_ADAPTER))||
           (input->GetDesc().Flags&(D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS|
            D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER)))return false;
      }
    }
    if(!reuse&&(!pipeline_.Open(device_.Get(),shader,direct?Pipeline::InputLayout::scene_view:Pipeline::InputLayout::compute_taau)||
       FAILED(device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator_)))||
       (!stream_&&FAILED(device_->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence_))))))return false;
    if(!reuse&&FAILED(device_->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocator_.Get(),nullptr,
       IID_PPV_ARGS(&list_))))return false;
    // Sample one in 32 ordered submissions. No extra queue submit or wait.
    if(profile&&stream_&&!timer_attempted_){timer_attempted_=true;OpenTimer();}
    timed_=profile&&timer_ready_&&((stream_->Next()-1)%32==0);
    Stamp(0);
    constexpr std::array formats{DXGI_FORMAT_R16G16B16A16_FLOAT,DXGI_FORMAT_R32_FLOAT,
      DXGI_FORMAT_R16G16_FLOAT,DXGI_FORMAT_R16G16B16A16_FLOAT};
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    heap.CreationNodeMask=heap.VisibleNodeMask=1;
    if(reuse) {
      if(!borrow&&!targets_[0]){
        const D3D12_RESOURCE_DESC color{D3D12_RESOURCE_DIMENSION_TEXTURE2D,0,f.active[0],f.active[1],1,1,
          formats[0],{1,0},D3D12_TEXTURE_LAYOUT_UNKNOWN,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS};
        if(FAILED(device_->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&color,
            D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,nullptr,IID_PPV_ARGS(&targets_[0]))))return false;
      }
      TransitionBatch(direct?3:4,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      if constexpr(direct)if(!routed)Transition(3,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COMMON);
    }
    else for(size_t i=borrow?1:0;i<(routed?3:targets_.size());++i) {
      const auto size=i==3?f.display:f.active;
      const D3D12_RESOURCE_DESC desc{D3D12_RESOURCE_DIMENSION_TEXTURE2D,0,size[0],size[1],1,1,
        formats[i],{1,0},D3D12_TEXTURE_LAYOUT_UNKNOWN,D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS};
      if(FAILED(device_->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
          D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&targets_[i]))))return false;
    }
    Pipeline::Resources resources{inputs[0].Get(),inputs[1].Get(),inputs[2].Get(),buffers_[0].Get(),
      buffers_[1].Get(),targets_[0].Get(),targets_[1].Get(),targets_[2].Get()};
    if constexpr(direct) {
      SceneBarriers(false);
      if(repeat){
        if(!pipeline_.RepeatScene(list_.Get(),f.active))return false;
      }else if(!pipeline_.RecordScene(list_.Get(),0,resources,0,f,borrow))return false;
      bound_backing_=f.backing;
      bindings_valid_=routed;
      if(!borrow)SceneBarriers(true);
    }else if(!pipeline_.RecordDirectTaau(list_.Get(),0,resources,{data.ranges[0].offset,data.ranges[1].offset},f))return false;
    TransitionBatch(3,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    if(stream_) {
      if(!stream_->Open(device_.Get(),queue,cache,features,config))return false;
      fence_=stream_->fence;
      ticket_=stream_->Next();
    } else if(!reuse&&!runtime_.Open(device_.Get(),Id(queue),cache,features,config))return false;
    if constexpr(direct)camera_=data.camera;
    input_={borrow?inputs_[0].Get():targets_[0].Get(),targets_[1].Get(),targets_[2].Get(),targets_[3].Get()};
    input_.jitter_x=f.jitter.x;
    input_.jitter_y=f.jitter.y;
    input_.jitter_proven=1;
    // The full 2448-byte view (including CameraCut) is also checked by the
    // publication guard. Never carry history across an unknown cut value.
    const auto identity=private_output::ReadEngineViewTemporalIdentity(data.view);
    camera_reset_=stream_&&(!identity.valid||identity.camera_cut);
    input_.reset=((stream_?ticket_==1:!reuse)||reset||camera_reset_)?1u:0u;
    prepared_=true;
    return true;
  }

 public:
  // The destination is allocated here. This cannot bind a game UAV.
  bool PrepareScene(const FrameUploads& frame,std::span<const uint8_t> shader,
      std::span<const uint8_t> compare) {
    if(direct_||!prepared_||scene_||buffers_!=frame.buffers)return false;
    const auto desc=targets_[3]->GetDesc();
    const D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_DEFAULT,D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
      D3D12_MEMORY_POOL_UNKNOWN,1,1};
    if(FAILED(device_->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
       D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&scene_))))return false;
    scene_ready_=publish_.Open(device_.Get(),frame,targets_[3].Get(),inputs_[2].Get(),scene_.Get(),shader,compare,generation_>1);
    return scene_ready_;
  }
  // The graph retains its original FP16 texture, history alpha and downstream
  // post/UI chain. The stock list is always forwarded, including on refusal.
  bool PrepareReplacement(const FrameUploads& frame,std::span<const uint8_t> shader,
      std::span<const uint8_t> compare,ID3D12Resource* output,EngineStockGate& gate) noexcept {
    if(direct_||!prepared_||scene_||!output||buffers_!=frame.buffers)return false;
    for(const auto& r:inputs_)if(r.Get()==output)return false;
    D3D12_HEAP_PROPERTIES heap{};
    D3D12_HEAP_FLAGS flags{};
    const auto d=output->GetDesc();
    if(FAILED(output->GetHeapProperties(&heap,&flags))||heap.Type!=D3D12_HEAP_TYPE_DEFAULT||
       (flags&(D3D12_HEAP_FLAG_SHARED|D3D12_HEAP_FLAG_SHARED_CROSS_ADAPTER))||
       (d.Flags&(D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS|D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER|
         D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE)))return false;
    scene_=output;
    gate_=&gate;
    scene_ready_=publish_.Open(device_.Get(),frame,targets_[3].Get(),inputs_[2].Get(),output,shader,compare,generation_>1);
    return scene_ready_;
  }
  ID3D12Resource* Scene()const noexcept{return scene_ready_?scene_.Get():nullptr;}
  ID3D12Resource* Rgb()const noexcept{return route_?route_.Get():targets_[3].Get();}

  // Record while the engine is still executing this view's RHI packet.
  // Never record NGX on a replayable BL3 list. The queue only accepts the
  // closed list after the engine has built and verified all input barriers.
  bool RecordPacket(ID3D12CommandList* stock) noexcept {
    if(!std::exchange(prepared_,false)||sealed_||!stock||stock==list_.Get()||
       (gate_&&!gate_->Matches(stock)))return false;
    if(routed_&&!route_)return false;
    if(route_) {
      RouteBarrier(route_state_,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      input_.output=route_.Get();
    }
    Stamp(1);
    if(!(stream_?stream_->Record(list_.Get(),ticket_,input_,camera_):runtime_.Record(list_.Get(),generation_,input_)))return false;
    Stamp(2);
    // inputs_ holds the scene reference until this slot's fence retires.
    // Restore only after the SDK's last color read on this very list.
    if(borrow_color_)SceneBarriers(true);
    list_->SetPredication(nullptr,0,D3D12_PREDICATION_OP_EQUAL_ZERO);
    if(scene_) {
      Transition(3,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
      D3D12_RESOURCE_BARRIER order{};
      order.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;
      order.UAV.pResource=scene_.Get();
      if(gate_)list_->ResourceBarrier(1,&order);
      if(!scene_ready_||!publish_.Record(list_.Get(),buffers_[0].Get(),buffers_[1].Get(),gate_))return false;
      if(gate_)list_->ResourceBarrier(1,&order);
    } else if(!routed_)Transition(3,D3D12_RESOURCE_STATE_COMMON);
    if(route_)RouteBarrier(D3D12_RESOURCE_STATE_UNORDERED_ACCESS,route_state_);
    Stamp(3);
    if(timed_)list_->ResolveQueryData(timer_.Get(),D3D12_QUERY_TYPE_TIMESTAMP,0,4,times_.Get(),0);
    if(FAILED(list_->Close()))return false;
    packet_stock_=stock;
    sealed_=true;
    return true;
  }

  // Caller must hold an exclusive pool lease across all downstream reads.
  // This method owns the D3D12 reference through the evaluation fence only.
  // Accept a state-verified target, never a live scene input or private scratch.
  bool BindSceneOutput(ID3D12Resource* target,D3D12_RESOURCE_STATES state=D3D12_RESOURCE_STATE_COMMON) noexcept {
    if(state!=D3D12_RESOURCE_STATE_COMMON&&state!=D3D12_RESOURCE_STATE_RENDER_TARGET&&
       state!=D3D12_RESOURCE_STATE_UNORDERED_ACCESS&&state!=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE&&
       state!=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE&&
       state!=(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE))return false;
    if(!prepared_||!direct_||!stream_||scene_||route_||!target)return false;
    for(const auto& r:inputs_)if(r.Get()==target)return false;
    for(const auto& r:targets_)if(r.Get()==target)return false;
    Ptr<ID3D12Device> owner;
    D3D12_HEAP_PROPERTIES heap{};
    D3D12_HEAP_FLAGS flags{};
    const auto d=target->GetDesc();
    if(d.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||d.Width!=output_size_[0]||
       d.Height!=output_size_[1]||d.Format!=DXGI_FORMAT_R16G16B16A16_FLOAT||d.SampleDesc.Count!=1||
       d.SampleDesc.Quality||d.DepthOrArraySize!=1||d.MipLevels!=1||
       d.Layout!=D3D12_TEXTURE_LAYOUT_UNKNOWN||!(d.Flags&D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)||
       (d.Flags&(D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE|D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS))||
       FAILED(target->GetDevice(IID_PPV_ARGS(&owner)))||owner.Get()!=device_.Get()||
       FAILED(target->GetHeapProperties(&heap,&flags))||heap.Type!=D3D12_HEAP_TYPE_DEFAULT)return false;
    route_state_=state;route_=target;
    return true;
  }

  // Private-only evaluation after the RHI drained all earlier scene work.
  // Never send NGX through a replayable game command list.
  bool SubmitPrivate(ID3D12CommandQueue* queue,ID3D12CommandList* successor) noexcept {
    if(!direct_||!stream_||scene_||!queue||queue!=queue_.Get()||!RecordPacket(successor))return false;
    sealed_=false;
    ID3D12CommandList* batch[]{list_.Get()};
    executed_=true;
    queue->ExecuteCommandLists(1,batch);
    submitted_=SUCCEEDED(queue->Signal(fence_.Get(),ticket_))&&stream_->Submitted(list_.Get(),ticket_);
    return submitted_;
  }

  // Consume the seal on first attempt, even on a mismatched batch.
  template<class Execute>
  bool SubmitPacket(ID3D12CommandQueue* queue,std::span<ID3D12CommandList* const> original,
      size_t index,Execute native) noexcept {
    if(!std::exchange(sealed_,false)||queue!=queue_.Get()||index>=original.size()||
       original.size()>256)return false;
    for(size_t i=0;i<original.size();++i) {
      if(!original[i]||original[i]==list_.Get()||(i!=index&&original[i]==packet_stock_))return false;
      lists_[i+(i>=index)]=original[i];
    }
    if(packet_stock_!=original[index])return false;
    lists_[index]=list_.Get();
    executed_=true;
    native(queue,static_cast<UINT>(original.size()+1),lists_.data());
    submitted_=stream_?(SUCCEEDED(queue->Signal(fence_.Get(),ticket_))&&stream_->Submitted(list_.Get(),ticket_)):
      SUCCEEDED(queue->Signal(fence_.Get(),generation_))&&
      runtime_.Submitted(list_.Get(),generation_,Id(queue),Id(fence_.Get()),generation_);
    return true;
  }

  // Legacy offline callers without a separate packet phase.
  template<class Execute>
  bool Insert(ID3D12CommandQueue* queue,std::span<ID3D12CommandList* const> original,
      size_t index,Execute native) noexcept {
    if(queue!=queue_.Get()||index<2||index>=original.size()||original.size()>256)return false;
    for(auto* item:original)if(!item||item==list_.Get())return false;
    return RecordPacket(original[index])&&SubmitPacket(queue,original,index,native);
  }

  bool Selected() const noexcept {return completed_&&scene_ready_&&publish_.Selected();}
  bool Completed() const noexcept {return completed_;}

  bool Executed()const noexcept {return executed_;}
  bool Submitted()const noexcept{return submitted_&&executed_;}
  bool CameraReset()const noexcept{return camera_reset_;}
  bool ResetRequested()const noexcept{return input_.reset!=0;}
  uint64_t Generation()const noexcept{return generation_;}
  EngineStockGate* CompletedGate()const noexcept {return completed_?gate_:nullptr;}
  uint64_t StockInvocations()const noexcept {
    return completed_&&gate_?gate_->NativeInvocationsAfterFence():UINT64_MAX;
  }
  bool Finish() noexcept {
    if(executed_) {
      if(!submitted_)return false;
      const auto done=fence_->GetCompletedValue();
      if(stream_?!stream_->Complete(ticket_,done):(done<generation_||done==UINT64_MAX||!runtime_.Complete(Id(fence_.Get()),done)))return false;
      executed_=false;
      completed_=true;
    }
    return completed_;
  }
  bool GpuNanoseconds(std::array<uint64_t,3>& result)const noexcept {
    if(!completed_||!timed_)return false;
    std::array<uint64_t,4> ticks{};
    const D3D12_RANGE read{0,sizeof ticks},none{};
    void* memory=nullptr;
    if(FAILED(times_->Map(0,&read,&memory)))return false;
    if(memory)std::memcpy(ticks.data(),memory,sizeof ticks);
    times_->Unmap(0,&none);
    if(!memory||ticks.back()<=ticks.front())return false;
    for(size_t i=0;i<3;++i) {
      if(ticks[i+1]<ticks[i])return false;
      const auto delta=ticks[i+1]-ticks[i];
      if(delta>UINT64_MAX/1000000000ull)return false;
      result[i]=delta*1000000000ull/frequency_;
    }
    return true;
  }
  bool Retire() noexcept {
    if(sealed_||(executed_&&!Finish()))return false;
    if(mapped_view_){buffers_[1]->Unmap(0,nullptr);mapped_view_=nullptr;}
    prepared_=false;
    return runtime_.Close()&&pipeline_.Close(true);
  }

 private:
  static uint64_t Id(const void* ptr) noexcept {return reinterpret_cast<uintptr_t>(ptr);}
  void* mapped_view_=nullptr;
  bool borrow_color_=false;
  SceneStates scene_states_{};
  void SceneBarriers(bool restore) noexcept {
    D3D12_RESOURCE_BARRIER barriers[3]{};
    UINT count=0;
    for(size_t i=0;i<3;++i) {
      const auto before=static_cast<D3D12_RESOURCE_STATES>(scene_states_[i]);
      constexpr auto read=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
      if(before&read)continue;
      auto& b=barriers[count++];
      b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      // Only plane zero is sampled, including on D32S8.
      b.Transition={inputs_[i].Get(),0,restore?read:before,restore?before:read};
    }
    if(count)list_->ResourceBarrier(count,barriers);
  }
  void TransitionBatch(UINT count,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) noexcept {
    D3D12_RESOURCE_BARRIER barriers[4]{};
    for(UINT i=borrow_color_?1u:0u;i<count;++i) {
      barriers[i].Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      barriers[i].Transition={targets_[i].Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,before,after};
    }
    const UINT first=borrow_color_?1u:0u;
    list_->ResourceBarrier(count-first,barriers+first);
  }
  void Transition(size_t i,D3D12_RESOURCE_STATES state,
      D3D12_RESOURCE_STATES before=D3D12_RESOURCE_STATE_UNORDERED_ACCESS) noexcept {
    D3D12_RESOURCE_BARRIER b{};
    b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition={targets_[i].Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
      before,state};
    list_->ResourceBarrier(1,&b);
  }
  Ptr<ID3D12QueryHeap> timer_;
  Ptr<ID3D12Resource> times_;
  UINT64 frequency_=0;
  bool camera_reset_=false;
  bool timed_=false,timer_ready_=false,timer_attempted_=false;
  void Stamp(UINT index) {
    if(timed_)list_->EndQuery(timer_.Get(),D3D12_QUERY_TYPE_TIMESTAMP,index);
  }
  void OpenTimer() {
    const D3D12_QUERY_HEAP_DESC query{D3D12_QUERY_HEAP_TYPE_TIMESTAMP,4,0};
    const D3D12_HEAP_PROPERTIES heap{D3D12_HEAP_TYPE_READBACK,D3D12_CPU_PAGE_PROPERTY_UNKNOWN,
      D3D12_MEMORY_POOL_UNKNOWN,1,1};
    const D3D12_RESOURCE_DESC desc{D3D12_RESOURCE_DIMENSION_BUFFER,0,32,1,1,1,DXGI_FORMAT_UNKNOWN,
      {1,0},D3D12_TEXTURE_LAYOUT_ROW_MAJOR,D3D12_RESOURCE_FLAG_NONE};
    timer_ready_=SUCCEEDED(queue_->GetTimestampFrequency(&frequency_))&&frequency_&&
      SUCCEEDED(device_->CreateQueryHeap(&query,IID_PPV_ARGS(&timer_)))&&
      SUCCEEDED(device_->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
        D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&times_)));
  }
  EngineStockGate* gate_=nullptr;
  EnginePublish publish_;
  RuntimeConfig config_{};
  uint64_t generation_=1;
  void RouteBarrier(D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) noexcept {
    D3D12_RESOURCE_BARRIER b{};
    b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    if(before==after){
      b.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV;
      b.UAV.pResource=route_.Get();
    }else b.Transition={route_.Get(),0,before,after};
    list_->ResourceBarrier(1,&b);
  }
  D3D12_RESOURCE_STATES route_state_{};
  Ptr<ID3D12Resource> route_;
  Ptr<ID3D12Resource> scene_;
  bool scene_ready_=false;
  RuntimeClient runtime_;
  EngineStream* stream_=nullptr;
  uint64_t ticket_=0;
  RuntimeFrame input_{};
  FsrCamera camera_{};
  Pipeline pipeline_;
  Ptr<ID3D12Device> device_;
  Ptr<ID3D12CommandQueue> queue_;
  Ptr<ID3D12CommandAllocator> allocator_;
  Ptr<ID3D12GraphicsCommandList> list_;
  Ptr<ID3D12Fence> fence_;
  Textures inputs_;
  Bl3SceneFrame::Size bound_backing_{};
  bool bindings_valid_{};
  std::array<Ptr<ID3D12Resource>,2> buffers_;
  std::array<Ptr<ID3D12Resource>,4> targets_;
  std::array<ID3D12CommandList*,257> lists_{};
  ID3D12CommandList* packet_stock_=nullptr;
  std::array<uint32_t,2> output_size_{};
  bool direct_=false,routed_=false;
  bool sealed_=false;
  bool completed_=false,started_=false,prepared_=false,executed_=false,submitted_=false;
};

} // namespace bl3::ngx
