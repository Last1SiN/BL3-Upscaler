#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <d3d12.h>
#include <d3d11.h>
#include <dxgi1_5.h>
#include <wrl/client.h>
static HWND host;
static int key;
#define GetForegroundWindow() host
#define GetAsyncKeyState(k) ((k)==::key ? 0x8000:0)
static POINT fakePos;
#define GetCursorPos(p) (*(p)=fakePos,TRUE)
#define ScreenToClient(a,b) TRUE
#define GetCursorInfo(p) FALSE
#include "bl3_overlay.cpp"
#include "bl3_panel.hpp"

namespace bl3::ngx {
struct PanelSmoke {
 static int menu(Bl3Panel& p){return p.menu_;}
 static POINT selector(Bl3Panel& p){return {p.x_+300,p.y_+125};}
};}
using namespace bl3::ngx;
using Microsoft::WRL::ComPtr;
#define TEST(x) do{auto hr_=(x);if(FAILED(hr_)){printf("line %d %08x\n",__LINE__,unsigned(hr_));return 1;}}while(0)
int main(int argc,char** argv){
 const bool legacy=argc>1&&argv[1][0]=='0';
 host=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"",WS_POPUP,-12000,0,1920,1080,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
 if(!host||!overlay::Install(stderr))return 2;
 if(overlay::HasD3D12Output())return 36;
 ComPtr<IDXGIFactory4> factory;if(legacy){
   ComPtr<IDXGIFactory> original;
   TEST(CreateDXGIFactory(IID_PPV_ARGS(&original)));
   TEST(original.As(&factory));
 }else if(argc>1){TEST(CreateDXGIFactory2(0,IID_PPV_ARGS(&factory)));}
 else {TEST(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));}
 ComPtr<ID3D12Device> d;ComPtr<ID3D12CommandQueue> q;
 ComPtr<ID3D11Device> d11;
 ComPtr<IDXGISwapChain3> sc;
 if(!legacy){
  TEST(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d)));
  D3D12_COMMAND_QUEUE_DESC qd{};TEST(d->CreateCommandQueue(&qd,IID_PPV_ARGS(&q)));
  DXGI_SWAP_CHAIN_DESC1 desc{};desc.Width=1920;desc.Height=1080;desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.SampleDesc.Count=1;
  desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;desc.BufferCount=3;desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
  ComPtr<IDXGISwapChain1> chain;TEST(factory->CreateSwapChainForHwnd(q.Get(),host,&desc,nullptr,nullptr,&chain));TEST(chain.As(&sc));
 }else{
  TEST(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&d11,nullptr,nullptr));
  DXGI_SWAP_CHAIN_DESC desc{};desc.BufferDesc.Width=1920;desc.BufferDesc.Height=1080;desc.BufferDesc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.SampleDesc.Count=1;
  desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;desc.BufferCount=2;desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;desc.OutputWindow=host;desc.Windowed=TRUE;
  ComPtr<IDXGISwapChain> chain;TEST(factory->CreateSwapChain(d11.Get(),&desc,&chain));TEST(chain.As(&sc));
 }
 if(overlay::HasD3D12Output()==legacy)return 37;
 WritePrivateProfileStringW(L"Overlay",L"AlwaysFPS",L"0",L".\\ui-check.ini");
 UINT frame=0;Bl3Panel panel(stderr,L".\\ui-check.ini",&frame);
 panel.Renderer(legacy?11:12);panel.Adapter(L"Test GPU");panel.Hardware(true,false,true);panel.Support(true,false);
 auto poll=[&](int k){key=k;frame++;panel.Poll({},L"Off",L"Auto",true);};
 poll(0);poll(VK_F9);poll(0);
 DXGI_PRESENT_PARAMETERS params{};
 for(int i=0;i<55;i++){
  if(!legacy&&i==8){
    const auto prior=overlay::OutputStatus();
    auto aux=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"",WS_POPUP,-12000,0,640,360,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    DXGI_SWAP_CHAIN_DESC1 desc{};TEST(sc->GetDesc1(&desc));desc.Width=640;desc.Height=360;
    ComPtr<IDXGISwapChain1> other;TEST(factory->CreateSwapChainForHwnd(q.Get(),aux,&desc,nullptr,nullptr,&other));
    TEST(other->ResizeBuffers(0,800,450,DXGI_FORMAT_UNKNOWN,0));TEST(other->Present(0,0));
    const auto after=overlay::OutputStatus();
    other.Reset();DestroyWindow(aux);
    if(overlay::OutputWindow()!=host||overlay::OutputSize()!=((1080ull<<32)|1920)||
       after.presents!=prior.presents||after.changes!=prior.changes||after.color!=prior.color)return 34;
    puts("Secondary output ignored OK");
  }
  if(!legacy&&(i==5||i==9||i==13)){
    DXGI_FORMAT fmt=i==5?DXGI_FORMAT_R10G10B10A2_UNORM:i==9?DXGI_FORMAT_R16G16B16A16_FLOAT:DXGI_FORMAT_B8G8R8A8_UNORM;
    TEST(sc->ResizeBuffers(0,1920,1080,fmt,0));
    if(overlay::OutputStatus().format!=unsigned(fmt))return 20;
    printf("format=%u OK\n",unsigned(fmt));
  }
  if(!legacy&&(i==6||i==7)){
    auto color=i==6?DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020:DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    auto old=overlay::OutputStatus();
    auto result=sc->SetColorSpace1(color);
    auto now=overlay::OutputStatus();
    printf("color=%u hr=%08x observed=%u fmt=%u changes=%u\n",unsigned(color),unsigned(result),now.color,now.format,now.changes);
#ifdef BL3_DIAGNOSTICS
    if(now.format!=24||!overlay::setColor)return 32;
    if(SUCCEEDED(result)?(now.color!=unsigned(color)||old.changes==now.changes):(now.color!=old.color))return 33;
#else
    if(now.color!=UINT_MAX||now.presents||now.changes!=old.changes)return 35;
#endif
  }
  if(i==20||i==40){
   int w=i==20?3440:1920,h=i==20?1440:1080;
   TEST(sc->ResizeBuffers(0,w,h,DXGI_FORMAT_UNKNOWN,0));
   SetWindowPos(host,nullptr,-12000,0,w,h,SWP_NOACTIVATE|SWP_NOZORDER);
  }
  if(i==15||i==17||i==35||i==38){poll(VK_F9);poll(0);}
  poll(0);
  auto idx=sc->GetCurrentBackBufferIndex();
  if(i%2)TEST(sc->Present1(0,0,&params));else TEST(sc->Present(0,0));
  if(i==0||i==25||i==41){
   if(overlay::OutputSize()!=(i==25?((1440ull<<32)|3440):((1080ull<<32)|1920)))return 10;
  }
  if(i==1&&!legacy){
    fakePos=PanelSmoke::selector(panel);
    poll(VK_LBUTTON);
    if(PanelSmoke::menu(panel)!=-1)return 11;
    auto send=[](UINT id){
      MSG msg{};msg.hwnd=host;msg.message=id;
      overlay::Messages(HC_ACTION,PM_REMOVE,LPARAM(&msg));return msg.message;
    };
    if(send(WM_LBUTTONDOWN)!=WM_NULL)return 12;
    poll(VK_LBUTTON);poll(VK_LBUTTON);poll(0);
    if(PanelSmoke::menu(panel)!=11)return 13;
    send(WM_LBUTTONUP);send(WM_LBUTTONDBLCLK);poll(0);
    if(PanelSmoke::menu(panel)!=-1)return 14;
    poll(VK_F9);
    if(overlay::inputHook||overlay::interactiveUntil.load()||send(WM_LBUTTONDOWN)!=WM_LBUTTONDOWN)return 15;
    poll(0);poll(VK_F9);poll(0);
    puts("Delayed press, held button, second click, immediate game input OK");
  }
  if(!i||i==25){
   auto st=overlay::Status();printf("chains=%u draws=%u api=%u hr=%08x\n",st.chains,st.draws,st.api,unsigned(st.error));
   if(!st.draws||st.error||st.api!=(legacy?11:12))return 3;
   if(!legacy){
    ComPtr<ID3D12Resource> target;TEST(sc->GetBuffer(idx,IID_PPV_ARGS(&target)));
    auto td=target->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT place{};UINT64 size=0;d->GetCopyableFootprints(&td,0,1,0,&place,nullptr,nullptr,&size);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC buffer{D3D12_RESOURCE_DIMENSION_BUFFER,0,size,1,1,1,DXGI_FORMAT_UNKNOWN,{1,0},D3D12_TEXTURE_LAYOUT_ROW_MAJOR,D3D12_RESOURCE_FLAG_NONE};
    ComPtr<ID3D12Resource> read;TEST(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&read)));
    ComPtr<ID3D12CommandAllocator> a;TEST(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&a)));
    ComPtr<ID3D12GraphicsCommandList> list;TEST(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,a.Get(),nullptr,IID_PPV_ARGS(&list)));
    D3D12_RESOURCE_BARRIER b{};b.Transition={target.Get(),0,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_SOURCE};list->ResourceBarrier(1,&b);
    D3D12_TEXTURE_COPY_LOCATION src{},dst{};src.pResource=target.Get();dst.pResource=read.Get();dst.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;dst.PlacedFootprint=place;
    list->CopyTextureRegion(&dst,0,0,0,&src,nullptr);std::swap(b.Transition.StateBefore,b.Transition.StateAfter);list->ResourceBarrier(1,&b);
    TEST(list->Close());ID3D12CommandList* batch[]={list.Get()};q->ExecuteCommandLists(1,batch);ComPtr<ID3D12Fence> fence;
    TEST(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));TEST(q->Signal(fence.Get(),1));TEST(fence->SetEventOnCompletion(1,nullptr));TEST(d->GetDeviceRemovedReason());
    unsigned char* bytes{};TEST(read->Map(0,nullptr,(void**)&bytes));int matches=0,light=0;
    for(UINT y=0;y<td.Height;y++)for(UINT x=0;x<td.Width;x++){
      auto px=*(UINT*)(bytes+place.Footprint.RowPitch*y+4*x);
      if((px&0xffffff)==0x3563a0)matches++;
      if(x<120&&y<42&&(px&255)>150)light++;
    }
    printf("width=%llu titlePixels=%d fpsPixels=%d\n",td.Width,matches,light);
    if(matches<5000||light<10)return 4;
    read->Unmap(0,nullptr);
   }
  }
  Sleep(4);
 }
 if(!legacy){
  poll(VK_F9);poll(0);
  auto before=overlay::Status().draws;
  TEST(sc->Present(0,0));if(overlay::Status().draws!=before)return 6;
  poll(VK_F6);poll(0);
  if(!overlay::latest.layers[0].image||overlay::latest.layers[1].image||overlay::latest.menu)return 7;
  TEST(sc->Present(0,0));if(overlay::Status().draws!=before+1)return 8;
  poll(VK_F6);poll(0);
  TEST(sc->Present(0,0));if(overlay::Status().draws!=before+1)return 9;
  puts("F6 counter only / off OK");
 }
 auto st=overlay::Status();printf("draws=%u hr=%08x\n",st.draws,unsigned(st.error));
 overlay::Hide();DestroyWindow(host);
 return st.draws>=45&&st.draws<=51&&!st.error?0:5;
}
