// Included inside the engine namespace. Owns the panel and provider selection.
// Both preload and live activation run on the control thread.
bool StartDlss(ID3D12Device* device,[[maybe_unused]] const fs::path& root,[[maybe_unused]] FILE* out){
#ifdef BL3_STANDALONE
  if(!ExtractProvider(root/L"BL3Upscaler-runtime",Provider::dlss)){
    Bl3LiveSession::Log(out,"DLSS extraction failed error=%lu\n",GetLastError());
    return false;
  }
#endif
  return runtime_device->Start(device);
}
RuntimeConfig WarmSize(unsigned mode,uint64_t input,uint64_t output){
  const auto units=Live::Units(mode);
  const auto w=uint32_t(output),h=uint32_t(output>>32);
  return {units?w*units/12:uint32_t(input),units?h*units/12:uint32_t(input>>32),w,h};
}

bool PrepareEngine(const fs::path& root,FILE* out){
  cache_path=(root/L"BL3Upscaler-cache").wstring();
  feature_path=(root/L"BL3Upscaler-runtime").wstring();
  if(!ReadShader(101,root/L"BL3Upscaler-runtime"/L"convert_compute_taau.cso",shader.data(),3532,
     "8bc808a83f649c3a1f0fc5edec83c70ea29a8bbb17d4b032aa1f501783a1dc48")) {
    Bl3LiveSession::Log(out,"%s","shader-refused\n");return false;
  }
  if(!ReadShader(102,root/L"BL3Upscaler-runtime"/L"scene_recovery.cso",recovery_shader.data(),1676,
     "bc46b14e93f409f574ebfbe42244e9a70d6594a28fb49529a13604ce2f0f3156")){
    Bl3LiveSession::Log(out,"%s","recovery-shader-refused\n");return false;
  }
  fsr_warm=new FsrWarmup;
  runtime_device=new private_output::DeviceRuntime(cache_path.c_str(),feature_path.c_str());
  output_pool=new ScenePool;
  CreateDirectoryW(cache_path.c_str(),nullptr);
  return true;
}

struct Controls {
  std::wstring settings;
  Bl3Panel panel;
  Model model=Model::automatic;
  bool reopen{},refused{},cancelled{};
  ULONGLONG requested_at{};

  ULONGLONG movie_start{};
  unsigned movie_builds{},movie_sent{},movie_routed{},movie_shifts{};
  bool Movie(FILE* out,unsigned cycle) {
    const bool playing=PlayingMovie();
    if(playing==movie_observed.load())return playing;
    const auto now=GetTickCount64();
    const auto s=Snapshot();
    if(playing){
      movie_start=now;movie_builds=s.builds;movie_sent=s.submitted;
      movie_routed=s.routed;movie_shifts=s.shifted;
      movie_observed=true;
      if(armed.load())stock_scene=true;
      panel.Suspend();
      Bl3LiveSession::Log(out,"movie-start cycle=%u builds=%u submitted=%u routed=%u queue=private\n",
        cycle,s.builds,s.submitted,s.routed);
    }else{
      movie_observed=false;
      Bl3LiveSession::Log(out,"movie-end cycle=%u ms=%llu builds=%u shifted=%u submitted=%u routed=%u\n",
        cycle,now-movie_start,s.builds-movie_builds,s.shifted-movie_shifts,s.submitted-movie_sent,
        s.routed-movie_routed);
    }
    return playing;
  }

  explicit Controls(const fs::path& root,FILE* log):settings(SettingsPath(root,log)),
    panel(log,settings,reinterpret_cast<const uint32_t*>(image_base+Graph::kRenderFrame)){
    wchar_t value[32]{};
    GetPrivateProfileStringW(L"DLSS",L"Model",L"Auto",value,32,settings.c_str());
    if(!_wcsicmp(value,L"M"))model=Model::m;
    if(!_wcsicmp(value,L"L"))model=Model::l;
    if(!_wcsicmp(value,L"K"))model=Model::k;
  }
  const wchar_t* Name()const noexcept {
    return model==Model::automatic?L"Auto":model==Model::m?L"M":model==Model::l?L"L":L"K";
  }
  void Next(FILE* out) noexcept {
    const int choice=panel.TakeChoice();
    constexpr Model order[]={Model::automatic,Model::m,Model::l,Model::k};
    if(choice>=0&&unsigned(choice)<std::size(order))model=order[choice];
    else model=order[(unsigned(model)+1)%std::size(order)];
    const auto saved=WritePrivateProfileStringW(L"DLSS",L"Model",Name(),settings.c_str());
    Bl3LiveSession::Log(out,"model-request=%ls saved=%u\n",Name(),unsigned(saved!=0));
  }
  Microsoft::WRL::ComPtr<ID3D12Device> preload_device;
  RuntimeConfig preload_config{};
  ULONGLONG preload_at{},warm_at{};
  bool watch_ngx{},watch_fsr{},preload_int8{};
  FsrModel warming{};
  FsrModel SelectedModel()const{
    if(!panel.Int8())return FsrModel::automatic;
    // The full provider can dispatch without optimized tensor kernels.
    return FsrModel::full_navi2;
  }
  void Preload(ID3D12Device* device,const fs::path& root,FILE* out){
    warm_at=preload_at=GetTickCount64();
    Bl3LiveSession::Log(out,"stage=adapter\n");
    const auto policy=Identify(device,out,&panel);
    panel.Hardware(policy.nvidia,policy.legacy_rtx,policy.allow_int8);
    Bl3LiveSession::Log(out,"stage=ngx-init\n");
    const bool ngx=!panel.Fsr()&&policy.nvidia&&StartDlss(device,root,out);
    const bool int8=policy.allow_int8;
    preload_int8=int8;
    const auto config=WarmSize(panel.Mode(),startup_view.active,startup_view.display);
    // Avoid loading a second GPU provider on a DLSS-only launch.
    Bl3LiveSession::Log(out,"stage=fsr-selection\n");
    const bool fsr=panel.Fsr()&&LoadFsr(root);
    panel.Support(runtime_device->Active(),fsr);
    watch_ngx=ngx;watch_fsr=fsr;warming=FsrModel::automatic;
    if(panel.Int8()&&int8)warming=FsrModel::full_navi2;
    preload_device=device;preload_config=config;
    if(fsr)fsr_warm->Start(device,fsr_api,config,warming);
    Bl3LiveSession::Log(out,"stage=conversion-cache\n");
    PrimeConversion(device,out);
    Bl3LiveSession::Log(out,"startup ngx=%u fsr=%u int8=%u config=%ux%u->%ux%u\n",
      unsigned(ngx),unsigned(fsr),unsigned(int8),config.width,config.height,config.output_width,config.output_height);
  }
  void CheckPreload(FILE* out,bool activate){
    if(runtime_device->Failed()&&watch_ngx)panel.Hardware(false,false,preload_int8);
    panel.Support(runtime_device->Active(),watch_fsr&&preload_device!=nullptr);
    panel.Preparation(watch_fsr&&fsr_warm->Running(),warming!=FsrModel::automatic,GetTickCount64()-warm_at);
    if(!preload_device)return;
    const auto elapsed=GetTickCount64()-preload_at;
    if(watch_ngx&&!runtime_device->Loading()){
      watch_ngx=false;
      Bl3LiveSession::Log(out,"startup ngx_ready=%u elapsed_ms=%llu\n",unsigned(runtime_device->Ready()),elapsed);
    }
    if(watch_fsr&&!fsr_warm->Running()){
      watch_fsr=false;
      if(warming==FsrModel::automatic){
        panel.AutoProvider(fsr_warm->Provider());
        Bl3LiveSession::Log(out,"startup fsr_auto=%s\n",fsr_warm->Provider()?fsr_warm->Provider():"unavailable");
      }
      Bl3LiveSession::Log(out,"startup fsr_ready=%u model=%u elapsed_ms=%llu create_ms=%llu record_ms=%llu\n",
        unsigned(fsr_warm->Ready()),unsigned(warming),elapsed,fsr_warm->create_ms,fsr_warm->record_ms);
      if(warming!=FsrModel::automatic&&!activate){
        warming=FsrModel::automatic;
        warm_at=GetTickCount64();
        fsr_warm->Start(preload_device.Get(),fsr_api,preload_config,warming);
        watch_fsr=true;
      }
    }
    if(activate||(!watch_fsr&&!watch_ngx))preload_device.Reset();
  }
  void WaitForOutput(FILE* out){
    constexpr ULONGLONG outputGraceMs=10000;
    unsigned previous=0;
    ULONGLONG deadline=0;
    bool stock=false;
    for(;;){
      const auto api=Graph::Renderer(image_base,ReadWord);
      if(api!=previous){
        previous=api;
        panel.Renderer(api);
        deadline=api==12?GetTickCount64()+outputGraceMs:0;
        stock=false;
        Bl3LiveSession::Log(out,"renderer=DX%u options=%s\n",api,api==12?"pending output":"locked");
      }
      if(api==12&&overlay::HasD3D12Output()){
        Bl3LiveSession::Log(out,"DX12 output ready late=%u\n",unsigned(stock));
        return;
      }
      if(api==12&&!stock&&GetTickCount64()>=deadline){
        stock=true;
        const auto status=overlay::Status();
        Bl3LiveSession::Log(out,"DX12 output unavailable, staying stock chains=%u hr=%08x\n",
          status.chains,unsigned(status.error));
      }
      if(PlayingMovie())panel.MovieSuspend();
      else panel.Poll({},api!=12?L"Off":stock?L"Off - DX12 output unavailable":L"Waiting for DX12 output",
        Name(),false);
      // A chain created later can restore normal startup from stock mode.
      if(stock)Sleep(100);
      else panel.WaitInput();
    }
  }
  [[noreturn]] void Unavailable(FILE* out){
    panel.BlockActivation();
    panel.Toast();
    for(;;){
      if(!Movie(out,0))panel.Poll({},L"Unavailable - restart game",Name(),false);
      panel.WaitInput();
    }
  }
  bool Wait(FILE* out,const fs::path* root=nullptr) {
    // Only the first wait restores user intent. A rejected start must not loop.
    bool restore=root&&panel.SavedEnabled();
    bool pending=false;
    if(root&&!restore){
      Bl3LiveSession::Log(out,"idle | UI only until first enable\n");
      panel.Deferred(true);
      while(!pending){
        if(!Movie(out,0)){
          const auto action=panel.Poll({},L"Off",Name(),true);
          if(action==Bl3Panel::Action::toggle){pending=true;requested_at=GetTickCount64();}
          else if(action==Bl3Panel::Action::preset)Next(out);
        }
        if(!pending)panel.WaitInput();
      }
      panel.Deferred(false);
    }
    if(root&&!PrepareEngine(*root,out))return false;
    auto logViewport=[&]{
      const auto size=overlay::OutputSize(),seen=startup_view.lastView.load();
#ifdef BL3_DIAGNOSTICS
      const auto window=overlay::OutputWindow();
      const auto first=startup_view.firstView.load();
      RECT area{};
      if(window&&GetClientRect(window,&area))
        Bl3LiveSession::Log(out,"window=%ldx%ld dpi=%u output=%ux%u first_view=%ux%u\n",area.right,area.bottom,
          GetDpiForWindow(window),unsigned(size),unsigned(size>>32),unsigned(first),unsigned(first>>32));
#endif
      Bl3LiveSession::Log(out,"viewport=%ux%u last_view=%ux%u\n",unsigned(size),unsigned(size>>32),unsigned(seen),unsigned(seen>>32));
    };
    auto nextCheck=GetTickCount64()+5000;
    auto* builder=reinterpret_cast<void*>(image_base+Graph::kBuilder);
    if(root){
      const auto status=MH_Initialize();
      if((status!=MH_OK&&status!=MH_ERROR_ALREADY_INITIALIZED)||
         !Prepare(Graph::kNeedsMotion,NeedsSceneMotion,motion_query)||
         !Prepare(Graph::kBuilder,OnBuild,build)||MH_ApplyQueued()!=MH_OK){
        Bl3LiveSession::Log(out,"%s","startup device detection failed\n");
        return false;
      }
      startup_view.requested=true;
    }
    for(;;){
      if(Movie(out,0)){panel.WaitInput();continue;}
      // Use the device owning an actual game texture, independent of the
      // API configured for the next launch or DLLs loaded by other overlays.
      if(root&&startup_view.device.load()){
        startup_view.requested=false;
        if(MH_DisableHook(builder)!=MH_OK||
           MH_DisableHook(reinterpret_cast<void*>(image_base+Graph::kNeedsMotion))!=MH_OK)return false;
        Bl3LiveSession::Log(out,"startup motion requests=%u\n",motion_requests.load());
        while(startup_view.reading.test())Sleep(1);
        auto* device=startup_view.device.exchange(nullptr);
        logViewport();
        Preload(device,*root,out);
        device->Release();
        Bl3LiveSession::Log(out,"%s","renderer=DX12 verified=1\n");
      }
      const bool checking=root&&startup_view.requested.load();
      if(checking&&GetTickCount64()>=nextCheck){
        Bl3LiveSession::Log(out,"startup wait views=%u missing_motion=%u motion_requests=%u\n",
          startup_view.views.load(),startup_view.missing_motion.load(),motion_requests.load());
        logViewport();
        nextCheck=GetTickCount64()+15000;
      }
      const auto state=checking&&(pending||restore)?(native_aa_seen.load()?L"Turn off in-game anti-aliasing":L"Waiting for DX12 scene"):refused?L"OFF - mode unavailable":L"Off";
      const auto action=panel.Poll({},state,Name(),true);
      if(root)CheckPreload(out,false);
      if(action==Bl3Panel::Action::toggle){
        if(restore||pending){
          if(restore)panel.SaveEnabled(false);
          restore=pending=false;
        }else{
          pending=true;requested_at=GetTickCount64();
        }
      }
      if(!checking&&(pending||restore)&&Bl3Panel::Foreground()){
        if(pending)panel.SaveEnabled(true);
        if(restore){
          requested_at=GetTickCount64();
          Bl3LiveSession::Log(out,"%s","startup restore Enabled=1\n");
        }
        return true;
      }
      if(action==Bl3Panel::Action::preset)Next(out);
      panel.WaitInput();
    }
  }
};
