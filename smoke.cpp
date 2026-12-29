#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <x3daudio.h>
#include <dxgi1_4.h>
#include <filesystem>
#include <wrl/client.h>
#include <cstdio>
#include "bl3_panel.hpp"
namespace fs=std::filesystem;
static HMODULE image;
#define __ImageBase (*reinterpret_cast<IMAGE_DOS_HEADER*>(image))
#include "bl3_embedded_runtime.hpp"

int wmain(){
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
  if(!fs::create_directory(dir)||!PrepareRuntime(dir))return 5;
  auto path=dir/"nvngx_dlss.dll";
  auto before=fs::last_write_time(path);
  if(!PrepareRuntime(dir)||before!=fs::last_write_time(path))return 6;
  fs::resize_file(path,100);
  if(!PrepareRuntime(dir)||fs::file_size(path)<=100)return 7;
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
  fs::remove(ini);
  fs::remove(path);
  fs::remove(dir/"amd_fidelityfx_upscaler_dx12.dll");
  fs::remove(dir);
  return 0;
}
