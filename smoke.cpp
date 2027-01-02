#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <x3daudio.h>
#include <dxgi1_4.h>
#include <filesystem>
#include <wrl/client.h>
#include <cstdio>
#include "bl3_panel.hpp"
#include "bl3_scene_frame.hpp"
#include "bl3_no_aa_graph.hpp"
namespace fs=std::filesystem;
static HMODULE image;
#define __ImageBase (*reinterpret_cast<IMAGE_DOS_HEADER*>(image))
#include "bl3_embedded_runtime.hpp"

namespace bl3::ngx {
struct PanelSmoke {
  static bool Test(const std::wstring& ini){
    constexpr uint64_t hd=(720ull<<32)|1280,full=(1080ull<<32)|1920;
    static_assert(Bl3LiveSession::Allocation(hd,full)==full);
    static_assert(Bl3LiveSession::Allocation(full,hd)==full);
    static_assert(Bl3LiveSession::Allocation(0,full)==0);
    static_assert(Bl3LiveSession::Matches(2,hd,full));
    constexpr auto wide=(1440ull<<32)|3440,quality=(960ull<<32)|2293;
    static_assert(Bl3LiveSession::Matches(2,quality,wide)&&Bl3LiveSession::Matches(2,quality+1,wide));
    static_assert(!Bl3LiveSession::Matches(2,quality+2,wide)&&!Bl3LiveSession::Matches(1,wide-1,wide));
    Bl3SceneFrame scene{};
    scene.display={3440,1440};scene.active={2293,960};
    if(!scene.Upscaling()||!scene.Supersampling())return false;
    scene.active={2300,960};if(scene.Supersampling())return false;
    Bl3NoAaGraph::SceneStart start;
    start.Begin(1);
    const auto stale=start.state.load();
    if(!start.CancelEmpty(1)||start.Claim(stale))return false;
    start.Begin(2);
    const auto next=start.state.load();
    if(start.Claim(stale)||!start.Claim(next)||start.CancelEmpty(2)||
       !start.Claim(start.state.load()))return false;
    Bl3Panel p(nullptr,ini,nullptr);
    constexpr uintptr_t base=0x140000000,object=0x12340000;
    uintptr_t table=0,getter=0;
    auto read=[&](uintptr_t address)->std::optional<uintptr_t>{
      if(address==base+0x6ab6358)return object;
      if(address==object)return table;
      if(address==table+32)return getter;
      return {};
    };
    if(Bl3NoAaGraph::Renderer(base,read)!=0)return false;
    table=base+0x4da1250;getter=base+0x1a30290;
    if(Bl3NoAaGraph::Renderer(base,read)!=11)return false;
    table=base+0x4daa7b8;
    if(Bl3NoAaGraph::Renderer(base,read)!=0)return false;
    getter=base+0x1a73370;
    if(Bl3NoAaGraph::Renderer(base,read)!=12)return false;
    constexpr auto aux=(270ull<<32)|345;
    if(!Bl3NoAaGraph::MainGeometry(hd,full,full)||!Bl3NoAaGraph::MainGeometry(quality,wide,wide)||
        Bl3NoAaGraph::MainGeometry(aux,full,full)||Bl3NoAaGraph::MainGeometry(aux,aux,full)||
        Bl3NoAaGraph::MainGeometry(0,full,full))return false;
    constexpr uintptr_t viewPtr=0x45678000;
    unsigned views=1,aa=0,capture=0;
    uintptr_t state=0x50000000;
    auto motion=[&](uintptr_t address)->std::optional<uintptr_t>{
      if(address==object+0xc0)return viewPtr;
      if(address==object+0xc8)return views;
      if(address==viewPtr+0x1ab0)return state;
      if(address==viewPtr+0x1a10)return aa;
      if(address==viewPtr+0x11f4)return capture;
      if(address==viewPtr+0x370)return full;
      if(address==viewPtr+0x1aa0||address==viewPtr+0x368)return 0;
      return {};
    };
    if(!Bl3NoAaGraph::MotionView(object,motion))return false;
    views=2;if(Bl3NoAaGraph::MotionView(object,motion))return false;
    views=1;aa=2;if(Bl3NoAaGraph::MotionView(object,motion))return false;
    aa=0;capture=1;if(Bl3NoAaGraph::MotionView(object,motion))return false;
    capture=0;state=0;if(Bl3NoAaGraph::MotionView(object,motion))return false;
    for(unsigned api:{11u,12u}){
      p.Renderer(api);
      p.Change(1);
      if(!p.open_)return false;
      for(int width:{380,1280,1920,2560,3440,3840}){
        p.client_w_=width;p.client_h_=width==3440?1440:(std::max)(420,width*9/16);
        p.dpi_=(std::min)({width>=3200?165:width>=2200?130:100,width*100/460,p.client_h_*100/420});
        p.w_=p.D(510);p.h_=p.D(415);p.Fit();
        for(int tab:{0,1,2}){
          p.tab_=tab;
          auto bmp=p.Raster(p.w_,api==12?p.h_:p.D(110),false);
          if(!bmp||bmp->bgra.size()!=size_t(bmp->w)*bmp->h||bmp->bgra[0]!=0xff3563a0u)return false;
        }
        auto counter=p.Raster(p.D(110),p.D(32),true);
        if(!counter||counter->bgra[0]!=0xe8202022u)return false;
      }
      p.Mouse(WM_LBUTTONDOWN,p.w_-6,8);
      if(p.open_)return false;
    }
    p.tab_=0;p.editable_=true;p.Change(1);
    p.Mouse(WM_LBUTTONDOWN,p.D(300),p.D(155));
    if(p.menu_!=2)return false;
    p.Mouse(WM_LBUTTONDOWN,p.D(300),p.D(174+3*27+10));
    if(p.mode_!=3||p.pending_!=Bl3Panel::Action::mode)return false;
    p.Change(1);p.Change(0);
    return !p.open_&&p.pending_==Bl3Panel::Action::toggle;
  }
};
}
#include "bl3_gpu_samples.hpp"
int wmain(){
  bl3::ngx::GpuSamples samples;
  samples.Rotate(true);
  const auto firstEpoch=samples.epoch.load();
  samples.Add(firstEpoch,{10,20,30});
  if(samples.Rotate(true).count!=1)return 83;
  samples.Add(firstEpoch,{40,50,60});
  samples.Add(samples.epoch.load(),{1,2,3});
  const auto second=samples.Rotate(false);
  if(second.count!=1||second.ns[1]!=2||samples.epoch.load())return 84;
  if(GetModuleHandleW(L"d3d12.dll"))return 9;
  BYTE test[20]{},ref[20]{};
  X3DAudioInitialize(3,343.5f,test);
  wchar_t pathbuf[MAX_PATH]{};
  GetSystemDirectoryW(pathbuf,MAX_PATH);
  wcscat_s(pathbuf,L"\\X3DAudio1_7.dll");
  auto sys=LoadLibraryW(pathbuf);
  if(!sys)return 10;
  reinterpret_cast<decltype(&X3DAudioInitialize)>(GetProcAddress(sys,"X3DAudioInitialize"))(3,343.5f,ref);
  if(memcmp(test,ref,20))return 11;
  X3DAUDIO_LISTENER listener{};
  listener.OrientFront.z=listener.OrientTop.y=1;
  X3DAUDIO_EMITTER emitter{};
  emitter.OrientFront.z=emitter.OrientTop.y=1;
  emitter.Position.z=2;
  emitter.ChannelCount=1;
  emitter.CurveDistanceScaler=emitter.DopplerScaler=1;
  X3DAUDIO_DSP_SETTINGS settings{};
  settings.SrcChannelCount=1;
  settings.DstChannelCount=2;
  float left[2]{},right[2]{};
  settings.pMatrixCoefficients=left;
  X3DAudioCalculate(test,&listener,&emitter,X3DAUDIO_CALCULATE_MATRIX,&settings);
  settings.pMatrixCoefficients=right;
  reinterpret_cast<decltype(&X3DAudioCalculate)>(GetProcAddress(sys,"X3DAudioCalculate"))(
    ref,&listener,&emitter,X3DAUDIO_CALCULATE_MATRIX,&settings);
  if(memcmp(left,right,sizeof left)||!left[0])return 12;
  image=GetModuleHandleW(L"X3DAudio1_7.dll");
  wchar_t file[MAX_PATH]{};
  if(!image||!GetModuleFileNameW(image,file,MAX_PATH)||!fs::equivalent(file,L"X3DAudio1_7.dll"))return 1;
  Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
  if(FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))))return 2;
  Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
  if(FAILED(factory->EnumAdapters1(0,&adapter)))return 3;
  DXGI_ADAPTER_DESC1 desc{};
  if(FAILED(adapter->GetDesc1(&desc)))return 4;
  wprintf(L"DXGI adapter %ls\n",desc.Description);
  const auto d=LoadLibraryW(L"d3d12.dll");
  if(!d)return 13;
  auto create=reinterpret_cast<decltype(&D3D12CreateDevice)>(GetProcAddress(d,"D3D12CreateDevice"));
  if(!create)return 14;
  Microsoft::WRL::ComPtr<ID3D12Device> device;
  auto hr=create(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&device));
  wprintf(L"device hr=%08x\n",unsigned(hr));
  if(FAILED(hr))return 8;
  const auto dir=fs::path(L"test-runtime-"+std::to_wstring(GetCurrentProcessId()));
  if(!fs::create_directory(dir)||!ExtractProvider(dir,Provider::dlss))return 5;
  if(fs::exists(dir/"amd_fidelityfx_upscaler_dx12.dll"))return 81;
  if(!ExtractProvider(dir,Provider::fsr))return 82;
  auto path=dir/"nvngx_dlss.dll";
  auto before=fs::last_write_time(path);
  if(!ExtractProvider(dir,Provider::dlss)||before!=fs::last_write_time(path))return 6;
  fs::resize_file(path,100);
  if(!ExtractProvider(dir,Provider::dlss)||fs::file_size(path)<=100)return 7;
  const auto ini=fs::absolute(dir/"settings.ini").wstring();
  if(!WritePrivateProfileStringW(L"Upscaling",L"FSR",L"2",ini.c_str()))return 15;
  if(!WritePrivateProfileStringW(L"Overlay",L"Height",L"579",ini.c_str())||
     !WritePrivateProfileStringW(L"Overlay",L"TabHeight",L"684",ini.c_str()))return 17;
  for(bool expected:{false,true,false}){
    bl3::ngx::Bl3Panel panel(stderr,ini,nullptr);
    if(panel.SavedEnabled()!=expected||!panel.Int8())return 16;
    if(GetPrivateProfileIntW(L"Overlay",L"Height",0,ini.c_str())!=684||
       GetPrivateProfileIntW(L"Overlay",L"TabHeight",0,ini.c_str())!=0)return 18;
    panel.SaveEnabled(!expected);
  }
  if(!bl3::ngx::PanelSmoke::Test(ini))return 19;
  auto log=bl3::ngx::Bl3LiveSession::OpenLog(dir);
  if(!log)return 20;
  std::fclose(log);
  fs::remove(dir/"BL3Upscaler.log");
  fs::remove(ini);
  fs::remove(path);
  fs::remove(dir/"amd_fidelityfx_upscaler_dx12.dll");
  fs::remove(dir);
  return 0;
}
