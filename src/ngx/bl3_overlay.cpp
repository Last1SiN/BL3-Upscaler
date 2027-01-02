#include "bl3_overlay.hpp"
#include "bl3_live_session.hpp"
#include <MinHook.h>
#include <dxgi1_5.h>
#include <d3d12.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <cstring>
#include "bl3_ui_vs.h"
#include "bl3_ui_ps.h"

namespace bl3::ngx::overlay {
namespace {
using Microsoft::WRL::ComPtr;
std::atomic<unsigned> chains{},draws{},api{};
std::atomic<HRESULT> error{};
std::mutex publishLock;
Frame latest;
std::atomic<HWND> active{};
std::atomic<ULONGLONG> interactiveUntil{};
std::atomic<int> dx{},dy{};
std::atomic<uint64_t> outputSize{};
std::atomic<unsigned> changes{},outputFormat{},presents{},syncInterval{};
std::atomic<HRESULT> lastResize{};
std::atomic<HWND> outputWindow{}, dx12Window{};
std::atomic<unsigned> colorSpace{UINT_MAX};
std::atomic<IDXGISwapChain*> lastOutput{};
#ifdef BL3_DIAGNOSTICS
constexpr GUID colorKey{0xd24fc5ec,0xf521,0x4443,{0x8e,0x47,0x61,0xbc,0xd1,0xc0,0x92,0x30}};
using ColorFn=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain3*,DXGI_COLOR_SPACE_TYPE);
ColorFn setColor{};
HRESULT STDMETHODCALLTYPE OnColor(IDXGISwapChain3* sc,DXGI_COLOR_SPACE_TYPE color){
  const HRESULT hr=setColor(sc,color);
  if(SUCCEEDED(hr)){
    sc->SetPrivateData(colorKey,sizeof(color),&color);
    if(sc==lastOutput.load()&&colorSpace.exchange(unsigned(color))!=unsigned(color))++changes;
  }
  return hr;
}
#endif
constexpr GUID queueKey{0x7135cabc,0xba52,0x4ab4,{0x87,0x1a,0xd3,0x4c,0x5c,0x25,0x83,0x2a}};
void TrackOutput(IDXGISwapChain* sc){
  DXGI_SWAP_CHAIN_DESC desc{};
  if(SUCCEEDED(sc->GetDesc(&desc))&&desc.OutputWindow&&desc.BufferDesc.Width>=320&&desc.BufferDesc.Height>=180){
    // A tool or video window can present and resize independently of the game.
    const HWND current=outputWindow.load();
    if(current&&desc.OutputWindow!=current&&IsWindow(current)&&
       (GetForegroundWindow()!=desc.OutputWindow||GetAncestor(desc.OutputWindow,GA_ROOT)!=desc.OutputWindow))return;
    DWORD process=0;
    GetWindowThreadProcessId(desc.OutputWindow,&process);
    if(process!=GetCurrentProcessId()||GetAncestor(desc.OutputWindow,GA_ROOT)!=desc.OutputWindow)return;
    ComPtr<ID3D12CommandQueue> queue;
    UINT bytes=sizeof(void*);
    const bool directQueue=SUCCEEDED(sc->GetPrivateData(queueKey,&bytes,queue.GetAddressOf()))&&queue;
    outputSize=uint64_t(desc.BufferDesc.Height)<<32|desc.BufferDesc.Width;
    outputFormat=unsigned(desc.BufferDesc.Format);
    outputWindow=desc.OutputWindow;
#ifdef BL3_DIAGNOSTICS
    unsigned color=UINT_MAX;
    UINT colorBytes=sizeof color;
    if(FAILED(sc->GetPrivateData(colorKey,&colorBytes,&color)))color=UINT_MAX;
    colorSpace=color;
#endif
    lastOutput=sc;
    ++changes;
    dx12Window.store(directQueue?desc.OutputWindow:nullptr);
  }
}
void Presented(IDXGISwapChain* sc,UINT sync,UINT flags){
  if(flags&DXGI_PRESENT_TEST)return;
  // A secondary chain may have been resized most recently. Prefer the presenting window.
  if(sc!=lastOutput.load()){
    TrackOutput(sc);
    if(sc!=lastOutput.load())return;
  }
#ifdef BL3_DIAGNOSTICS
  syncInterval.store(sync,std::memory_order_relaxed);
  presents.fetch_add(1,std::memory_order_relaxed);
#else
  (void)sync;
#endif
}
std::atomic<unsigned> presses{};
std::atomic<bool> rawButtons{};
bool RawButtonsOnly(){
  RAWINPUTDEVICE devices[32]{};
  UINT count=32;
  const auto n=GetRegisteredRawInputDevices(devices,&count,sizeof(RAWINPUTDEVICE));
  if(n>32)return false;
  for(UINT i=0;i<n;++i)
    if(devices[i].usUsagePage==1&&devices[i].usUsage==2)
      return (devices[i].dwFlags&RIDEV_NOLEGACY)==RIDEV_NOLEGACY;
  return false;
}
HWND inputHost{};
HHOOK inputHook{};
POINT virtualPos{};
bool wasDown{},virtualMode{};

// Observe the game thread only. Leave its WndProc, cursor confinement and
// keyboard bindings alone. Consume pointer input only for a visible menu.
LRESULT CALLBACK Messages(int code,WPARAM mode,LPARAM address){
  if(code==HC_ACTION&&mode==PM_REMOVE&&GetTickCount64()<interactiveUntil.load()){
    auto& msg=*reinterpret_cast<MSG*>(address);
    if(msg.hwnd&&msg.hwnd==active.load()&&GetForegroundWindow()==msg.hwnd){
      if(msg.message==WM_INPUT){
        RAWINPUT raw{};UINT size=sizeof raw;
        if(GetRawInputData(reinterpret_cast<HRAWINPUT>(msg.lParam),RID_INPUT,&raw,&size,sizeof(RAWINPUTHEADER))==sizeof raw&&
           raw.header.dwType==RIM_TYPEMOUSE){
          if(rawButtons.load()&&(raw.data.mouse.usButtonFlags&RI_MOUSE_LEFT_BUTTON_DOWN))++presses;
          if(!(raw.data.mouse.usFlags&MOUSE_MOVE_ABSOLUTE)){
            dx+=raw.data.mouse.lLastX;dy+=raw.data.mouse.lLastY;
          }
          if(GET_RAWINPUT_CODE_WPARAM(msg.wParam)==RIM_INPUT)
            DefWindowProcW(msg.hwnd,msg.message,msg.wParam,msg.lParam);
          msg.message=WM_NULL;
        }
      }else if(msg.message>=WM_MOUSEFIRST&&msg.message<=WM_MOUSELAST){
        if(!rawButtons.load()&&(msg.message==WM_LBUTTONDOWN||msg.message==WM_LBUTTONDBLCLK))++presses;
        msg.message=WM_NULL;
      }
    }
  }
  return CallNextHookEx(nullptr,code,mode,address);
}
void Unbind(){
  interactiveUntil=0;
  if(inputHook)UnhookWindowsHookEx(inputHook);
  inputHook=nullptr;inputHost=nullptr;presses=0;virtualMode=false;
}
constexpr UINT slots=4;
struct Layer12 { Image image; ComPtr<ID3D12Resource> buffer; };
struct Slot {
  ComPtr<ID3D12CommandAllocator> allocator;
  ComPtr<ID3D12GraphicsCommandList> list;
  std::array<ComPtr<ID3D12Resource>,3> referenced;
  UINT64 serial{};
};
struct UI12 {
  ComPtr<ID3D12CommandQueue> queue;
  ComPtr<ID3D12Device> device;
  ComPtr<ID3D12RootSignature> root;
  ComPtr<ID3D12PipelineState> pipeline;
  ComPtr<ID3D12DescriptorHeap> rtvs;
  ComPtr<ID3D12Fence> fence;
  Slot frames[slots];
  Layer12 layers[3];
  UINT64 serial{};
  DXGI_FORMAT format{};
  HRESULT Init(ID3D12CommandQueue* q,DXGI_FORMAT fmt){
    format=fmt;queue=q;
#define CHECK_UI(expr) do{const HRESULT result=(expr);if(FAILED(result))return result;}while(false)
    CHECK_UI(q->GetDevice(IID_PPV_ARGS(&device)));
    D3D12_ROOT_PARAMETER params[2]{};
    params[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_SRV;
    params[0].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    params[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    params[1].Constants.Num32BitValues=2;
    params[1].ShaderVisibility=D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC desc{2,params,0,nullptr,D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ComPtr<ID3DBlob> blob;
    CHECK_UI(D3D12SerializeRootSignature(&desc,D3D_ROOT_SIGNATURE_VERSION_1,&blob,nullptr));
    CHECK_UI(device->CreateRootSignature(0,blob->GetBufferPointer(),blob->GetBufferSize(),IID_PPV_ARGS(&root)));
    D3D12_GRAPHICS_PIPELINE_STATE_DESC p{};
    p.pRootSignature=root.Get();p.VS={bl3_vs,sizeof bl3_vs};p.PS={bl3_ps,sizeof bl3_ps};
    p.RasterizerState.FillMode=D3D12_FILL_MODE_SOLID;
    p.RasterizerState.CullMode=D3D12_CULL_MODE_NONE;p.RasterizerState.DepthClipEnable=TRUE;
    p.BlendState.RenderTarget[0]={TRUE,FALSE,D3D12_BLEND_SRC_ALPHA,D3D12_BLEND_INV_SRC_ALPHA,D3D12_BLEND_OP_ADD,
      D3D12_BLEND_ONE,D3D12_BLEND_INV_SRC_ALPHA,D3D12_BLEND_OP_ADD,D3D12_LOGIC_OP_NOOP,D3D12_COLOR_WRITE_ENABLE_ALL};
    p.SampleMask=UINT_MAX;p.SampleDesc.Count=1;p.NumRenderTargets=1;p.RTVFormats[0]=fmt;
    p.PrimitiveTopologyType=D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    CHECK_UI(device->CreateGraphicsPipelineState(&p,IID_PPV_ARGS(&pipeline)));
    D3D12_DESCRIPTOR_HEAP_DESC heap{D3D12_DESCRIPTOR_HEAP_TYPE_RTV,slots,D3D12_DESCRIPTOR_HEAP_FLAG_NONE,0};
    CHECK_UI(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&rtvs)));
    CHECK_UI(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
    for(auto& f:frames){
      CHECK_UI(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&f.allocator)));
      CHECK_UI(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,f.allocator.Get(),nullptr,IID_PPV_ARGS(&f.list)));
      CHECK_UI(f.list->Close());
    }
    return S_OK;
  }
  HRESULT Upload(unsigned i,const Image& img){
    auto& cached=layers[i];
    if(cached.image==img)return S_OK;
    const auto bytes=img->bgra.size()*sizeof(uint32_t);
    D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_UPLOAD;heap.CreationNodeMask=heap.VisibleNodeMask=1;
    D3D12_RESOURCE_DESC d{D3D12_RESOURCE_DIMENSION_BUFFER,0,bytes,1,1,1,DXGI_FORMAT_UNKNOWN,{1,0},
      D3D12_TEXTURE_LAYOUT_ROW_MAJOR,D3D12_RESOURCE_FLAG_NONE};
    ComPtr<ID3D12Resource> buffer;
    CHECK_UI(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&d,D3D12_RESOURCE_STATE_GENERIC_READ,
      nullptr,IID_PPV_ARGS(&buffer)));
    void* dst{};const D3D12_RANGE empty{};
    CHECK_UI(buffer->Map(0,&empty,&dst));
    std::memcpy(dst,img->bgra.data(),bytes);buffer->Unmap(0,nullptr);
    cached={img,buffer};
    return S_OK;
  }
  HRESULT Draw(ID3D12Resource* target,const Frame& frame){
    const auto index=serial%slots;
    auto& f=frames[index];
    const auto done=fence->GetCompletedValue();
    if(done==UINT64_MAX)return DXGI_ERROR_DEVICE_REMOVED;
    if(done<f.serial)return S_FALSE;
    f.referenced={};
    for(unsigned i=0;i<3;i++){
      const auto& img=frame.layers[i].image;
      if(!img){layers[i]={};continue;}
      CHECK_UI(Upload(i,img));
      f.referenced[i]=layers[i].buffer;
    }
    CHECK_UI(f.allocator->Reset());
    auto* list=f.list.Get();
    CHECK_UI(list->Reset(f.allocator.Get(),pipeline.Get()));
    auto rtv=rtvs->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr+=index*device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    device->CreateRenderTargetView(target,nullptr,rtv);
    D3D12_RESOURCE_BARRIER b{};
    b.Transition={target,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_RENDER_TARGET};
    list->ResourceBarrier(1,&b);
    list->OMSetRenderTargets(1,&rtv,FALSE,nullptr);
    list->SetGraphicsRootSignature(root.Get());
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    auto desc=target->GetDesc();
    const float sx=float(desc.Width)/frame.width,sy=float(desc.Height)/frame.height;
    const D3D12_RECT clip{0,0,LONG(desc.Width),LONG(desc.Height)};
    list->RSSetScissorRects(1,&clip);
    for(unsigned i=0;i<3;i++){
      const auto& lay=frame.layers[i];
      if(!lay.image)continue;
      int size[]={lay.image->w,lay.image->h};
      D3D12_VIEWPORT vp{lay.x*sx,lay.y*sy,size[0]*sx,size[1]*sy,0,1};
      list->RSSetViewports(1,&vp);
      list->SetGraphicsRootShaderResourceView(0,f.referenced[i]->GetGPUVirtualAddress());
      list->SetGraphicsRoot32BitConstants(1,2,size,0);
      list->DrawInstanced(3,1,0,0);
    }
    std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
    list->ResourceBarrier(1,&b);
    CHECK_UI(list->Close());
    ID3D12CommandList* batch[]={list};
    queue->ExecuteCommandLists(1,batch);
    f.serial=++serial;
    return queue->Signal(fence.Get(),serial);
  }
  bool Drain(){
    if(!serial)return true;
    const auto completed=fence->GetCompletedValue();
    if(completed==UINT64_MAX)return false;
    if(completed>=serial)return true;
    HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    if(!event)return false;
    bool ok=SUCCEEDED(fence->SetEventOnCompletion(serial,event))&&WaitForSingleObject(event,2000)==WAIT_OBJECT_0;
    CloseHandle(event);
    return ok&&fence->GetCompletedValue()!=UINT64_MAX;
  }
};
// DX11 uses an isolated deferred context to display the DX12 requirement.
struct UI11 {
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> deferred;
  ComPtr<ID3D11VertexShader> vs;
  ComPtr<ID3D11PixelShader> ps;
  ComPtr<ID3D11RasterizerState> raster;
  ComPtr<ID3D11Buffer> constants;
  ComPtr<ID3D11ShaderResourceView> pixels;
  Image cached;
  HRESULT Init(ID3D11Device* d){
    device=d;
    CHECK_UI(d->CreateDeferredContext(0,&deferred));
    CHECK_UI(d->CreateVertexShader(bl3_vs,sizeof bl3_vs,nullptr,&vs));
    CHECK_UI(d->CreatePixelShader(bl3_ps,sizeof bl3_ps,nullptr,&ps));
    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode=D3D11_FILL_SOLID;rs.CullMode=D3D11_CULL_NONE;rs.DepthClipEnable=TRUE;
    return d->CreateRasterizerState(&rs,&raster);
  }
  HRESULT Draw(ID3D11Texture2D* target,const Frame& frame){
    const auto& layer=frame.layers[1];
    const auto& img=layer.image;
    if(!img)return S_FALSE;
    if(cached!=img){
      D3D11_BUFFER_DESC b{UINT(img->bgra.size()*4),D3D11_USAGE_IMMUTABLE,D3D11_BIND_SHADER_RESOURCE,0,
                          D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS,0};
      D3D11_SUBRESOURCE_DATA data{img->bgra.data(),0,0};
      ComPtr<ID3D11Buffer> buf;
      CHECK_UI(device->CreateBuffer(&b,&data,&buf));
      D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
      srv.Format=DXGI_FORMAT_R32_TYPELESS;srv.ViewDimension=D3D11_SRV_DIMENSION_BUFFEREX;
      srv.BufferEx={0,UINT(img->bgra.size()),D3D11_BUFFEREX_SRV_FLAG_RAW};
      CHECK_UI(device->CreateShaderResourceView(buf.Get(),&srv,pixels.ReleaseAndGetAddressOf()));
      int size[]={img->w,img->h,0,0};data.pSysMem=size;
      b={16,D3D11_USAGE_IMMUTABLE,D3D11_BIND_CONSTANT_BUFFER,0,0,0};
      CHECK_UI(device->CreateBuffer(&b,&data,constants.ReleaseAndGetAddressOf()));
      cached=img;
    }
    ComPtr<ID3D11RenderTargetView> view;
    CHECK_UI(device->CreateRenderTargetView(target,nullptr,&view));
    D3D11_TEXTURE2D_DESC desc{};target->GetDesc(&desc);
    const float sx=float(desc.Width)/frame.width,sy=float(desc.Height)/frame.height;
    D3D11_VIEWPORT vp{layer.x*sx,layer.y*sy,img->w*sx,img->h*sy,0,1};
    deferred->RSSetState(raster.Get());deferred->RSSetViewports(1,&vp);
    deferred->OMSetRenderTargets(1,view.GetAddressOf(),nullptr);
    deferred->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    deferred->VSSetShader(vs.Get(),nullptr,0);deferred->PSSetShader(ps.Get(),nullptr,0);
    deferred->PSSetShaderResources(0,1,pixels.GetAddressOf());
    deferred->PSSetConstantBuffers(0,1,constants.GetAddressOf());
    deferred->Draw(3,0);
    ComPtr<ID3D11CommandList> cmds;
    CHECK_UI(deferred->FinishCommandList(FALSE,&cmds));
    ComPtr<ID3D11DeviceContext> immediate;device->GetImmediateContext(&immediate);
    immediate->ExecuteCommandList(cmds.Get(),TRUE);
    return S_OK;
  }
};
struct Renderer {
  std::mutex lock;
  UI12 dx12;
  UI11 dx11;
  HRESULT Render(IDXGISwapChain* chain,const Frame& frame);
};
// Keep rendering resources alive until process exit, never issue driver
// calls from DLL_PROCESS_DETACH. No retained reference to any backbuffer.
Renderer* renderer{};

HRESULT Renderer::Render(IDXGISwapChain* chain,const Frame& frame){
  DXGI_SWAP_CHAIN_DESC desc{};
  CHECK_UI(chain->GetDesc(&desc));
  if(desc.OutputWindow!=frame.host||desc.SampleDesc.Count!=1)return S_FALSE;
  ComPtr<ID3D12CommandQueue> queue;
  UINT bytes=sizeof(void*);
  if(SUCCEEDED(chain->GetPrivateData(queueKey,&bytes,queue.GetAddressOf()))&&queue){
    ComPtr<IDXGISwapChain3> sc;
    CHECK_UI(chain->QueryInterface(IID_PPV_ARGS(&sc)));
    ComPtr<ID3D12Resource> target;
    CHECK_UI(sc->GetBuffer(sc->GetCurrentBackBufferIndex(),IID_PPV_ARGS(&target)));
    auto fmt=target->GetDesc().Format;
    if(dx12.queue.Get()!=queue.Get()||dx12.format!=fmt||!dx12.pipeline){
      if(!dx12.Drain())return DXGI_ERROR_WAS_STILL_DRAWING;
      UI12 fresh;
      CHECK_UI(fresh.Init(queue.Get(),fmt));
      dx12=std::move(fresh);
    }
    api=12;
    return dx12.Draw(target.Get(),frame);
  }
  ComPtr<ID3D11Device> device;
  CHECK_UI(chain->GetDevice(IID_PPV_ARGS(&device)));
  if(dx11.device.Get()!=device.Get()){
    UI11 fresh;
    CHECK_UI(fresh.Init(device.Get()));
    dx11=std::move(fresh);
  }
  ComPtr<ID3D11Texture2D> target;
  CHECK_UI(chain->GetBuffer(0,IID_PPV_ARGS(&target)));
  api=11;
  return dx11.Draw(target.Get(),frame);
}
#undef CHECK_UI
using Present=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*,UINT,UINT);
using Present1=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*,UINT,UINT,const DXGI_PRESENT_PARAMETERS*);
using Resize=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*,UINT,UINT,UINT,DXGI_FORMAT,UINT);
using Resize1=HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain3*,UINT,UINT,UINT,DXGI_FORMAT,UINT,const UINT*,IUnknown*const*);
using Create=HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory*,IUnknown*,DXGI_SWAP_CHAIN_DESC*,IDXGISwapChain**);
using CreateHwnd=HRESULT(STDMETHODCALLTYPE*)(IDXGIFactory2*,IUnknown*,HWND,const DXGI_SWAP_CHAIN_DESC1*,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*,IDXGIOutput*,IDXGISwapChain1**);
Present present{};
Present1 present1{};
Resize resize{};
Resize1 resize1{};
Create create{};
CreateHwnd createHwnd{};
thread_local bool inside{};
void Before(IDXGISwapChain* chain,UINT flags){
  if(!active.load()||(flags&(DXGI_PRESENT_TEST|DXGI_PRESENT_DO_NOT_WAIT)))return;
  Frame frame;
  {std::lock_guard guard(publishLock);frame=latest;}
  if(!frame.host||frame.host!=GetForegroundWindow())return;
  std::unique_lock guard(renderer->lock,std::try_to_lock);
  if(!guard)return;
  static ULONGLONG retry{};
  if(GetTickCount64()<retry)return;
  const auto hr=renderer->Render(chain,frame);
  if(hr==S_OK){
    ++draws;
    if(frame.menu){
      std::lock_guard lock(publishLock);
      if(latest.menu&&latest.host==frame.host)interactiveUntil=GetTickCount64()+350;
    }
  }else if(FAILED(hr)){
    error=hr;retry=GetTickCount64()+3000;
  }
}
HRESULT STDMETHODCALLTYPE OnPresent(IDXGISwapChain* chain,UINT sync,UINT flags){
  if(inside)return present(chain,sync,flags);
  inside=true;Before(chain,flags);
  const auto result=present(chain,sync,flags);
  if(result==S_OK)Presented(chain,sync,flags);
  inside=false;return result;
}
HRESULT STDMETHODCALLTYPE OnPresent1(IDXGISwapChain1* chain,UINT sync,UINT flags,const DXGI_PRESENT_PARAMETERS* params){
  if(inside)return present1(chain,sync,flags,params);
  inside=true;Before(chain,flags);
  const auto result=present1(chain,sync,flags,params);
  if(result==S_OK)Presented(chain,sync,flags);
  inside=false;return result;
}
void Drain(){
  std::lock_guard guard(renderer->lock);
  if(!renderer->dx12.Drain())error=DXGI_ERROR_WAS_STILL_DRAWING;
}
HRESULT STDMETHODCALLTYPE OnResize(IDXGISwapChain* sc,UINT count,UINT w,UINT h,DXGI_FORMAT fmt,UINT flags){
  Drain();
  auto result=resize(sc,count,w,h,fmt,flags);
  if(sc==lastOutput.load())lastResize=result;
  if(SUCCEEDED(result))TrackOutput(sc);
  return result;
}
HRESULT STDMETHODCALLTYPE OnResize1(IDXGISwapChain3* sc,UINT count,UINT w,UINT h,DXGI_FORMAT fmt,UINT flags,const UINT* nodes,IUnknown*const* queues){
  Drain();
  auto result=resize1(sc,count,w,h,fmt,flags,nodes,queues);
  if(sc==lastOutput.load())lastResize=result;
  if(SUCCEEDED(result)&&queues&&count){
    ComPtr<ID3D12CommandQueue> q;
    bool same=queues[0]&&SUCCEEDED(queues[0]->QueryInterface(IID_PPV_ARGS(&q)));
    for(UINT i=1;i<count;i++)same=same&&queues[i]==queues[0];
    sc->SetPrivateDataInterface(queueKey,same?q.Get():nullptr);
  }
  if(SUCCEEDED(result))TrackOutput(sc);
  return result;
}
template<class T> bool HookTarget(void* target,T fn,T& original){
  if(original)return true;
  if(!target)return false;
  void* next{};
  if(MH_CreateHook(target,reinterpret_cast<void*>(fn),&next)!=MH_OK)return false;
  original=reinterpret_cast<T>(next);
  if(MH_EnableHook(target)==MH_OK)return true;
  original=nullptr;MH_RemoveHook(target);return false;
}
template<class T> bool Hook(void* obj,int slot,T fn,T& original){
  return HookTarget((*reinterpret_cast<void***>(obj))[slot],fn,original);
}
std::mutex hookLock;
void Attach(IUnknown* owner,IDXGISwapChain* sc){
  if(!owner||!sc)return;
  DXGI_SWAP_CHAIN_DESC desc{};
  if(FAILED(sc->GetDesc(&desc))||!desc.OutputWindow)return;
  ComPtr<ID3D12CommandQueue> q;
  if(SUCCEEDED(owner->QueryInterface(IID_PPV_ARGS(&q)))){
    if(q->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT||
       FAILED(sc->SetPrivateDataInterface(queueKey,q.Get())))return;
  }else{
    ComPtr<ID3D11Device> d;
    if(FAILED(owner->QueryInterface(IID_PPV_ARGS(&d))))return;
  }
  std::lock_guard guard(hookLock);
  ComPtr<IDXGISwapChain3> sc3;
  if(!Hook(sc,13,OnResize,resize)||!Hook(sc,8,OnPresent,present)){error=E_FAIL;return;}
  if(SUCCEEDED(sc->QueryInterface(IID_PPV_ARGS(&sc3)))){
#ifdef BL3_DIAGNOSTICS
    Hook(sc3.Get(),38,OnColor,setColor);
#endif
    Hook(sc3.Get(),39,OnResize1,resize1);
    Hook(sc3.Get(),22,OnPresent1,present1);
  }
  TrackOutput(sc);
  ++chains;
}
HRESULT STDMETHODCALLTYPE OnCreate(IDXGIFactory* self,IUnknown* owner,DXGI_SWAP_CHAIN_DESC* desc,IDXGISwapChain** out){
  const auto hr=create(self,owner,desc,out);
  if(SUCCEEDED(hr)&&out)Attach(owner,*out);
  return hr;
}
HRESULT STDMETHODCALLTYPE OnCreateHwnd(IDXGIFactory2* self,IUnknown* owner,HWND h,const DXGI_SWAP_CHAIN_DESC1* desc,
    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* full,IDXGIOutput* output,IDXGISwapChain1** out){
  const auto hr=createHwnd(self,owner,h,desc,full,output,out);
  if(SUCCEEDED(hr)&&out)Attach(owner,*out);
  return hr;
}
// Observe the game's factory without initializing DXGI on our worker thread.
decltype(&CreateDXGIFactory) factory0{};
decltype(&CreateDXGIFactory1) factory1{};
decltype(&CreateDXGIFactory2) factory2{};
HRESULT ObserveFactory(HRESULT hr,void** out){
  if(SUCCEEDED(hr)&&out&&*out){
    ComPtr<IDXGIFactory2> factory;
    if(SUCCEEDED(static_cast<IUnknown*>(*out)->QueryInterface(IID_PPV_ARGS(&factory)))){
      std::lock_guard guard(hookLock);
      if(!Hook(factory.Get(),10,OnCreate,create)||!Hook(factory.Get(),15,OnCreateHwnd,createHwnd))
        error=E_FAIL;
    }
  }
  return hr;
}
HRESULT WINAPI OnFactory0(REFIID id,void** out){return ObserveFactory(factory0(id,out),out);}
HRESULT WINAPI OnFactory1(REFIID id,void** out){return ObserveFactory(factory1(id,out),out);}
HRESULT WINAPI OnFactory2(UINT flags,REFIID id,void** out){return ObserveFactory(factory2(flags,id,out),out);}
} // namespace
bool Install(FILE* log) noexcept {
  static Renderer* storage=new Renderer;
  renderer=storage;
  const auto status=MH_Initialize();
  if(status!=MH_OK&&status!=MH_ERROR_ALREADY_INITIALIZED)return false;
  // Keep the module containing the hook targets resident for the process lifetime.
  static const auto dxgi=LoadLibraryExW(L"dxgi.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
  if(!dxgi)return false;
  auto address=[](const char* name){return reinterpret_cast<void*>(GetProcAddress(dxgi,name));};
  auto* a=address("CreateDXGIFactory");
  auto* b=address("CreateDXGIFactory1");
  auto* c=address("CreateDXGIFactory2");
  const bool ok=HookTarget(a,OnFactory0,factory0)&&HookTarget(b,OnFactory1,factory1)&&
    HookTarget(c,OnFactory2,factory2);
  if(!ok){
    if(factory1)MH_DisableHook(b);
    if(factory0)MH_DisableHook(a);
  }
  Bl3LiveSession::Log(log,"In-game UI | DXGI factory hooks=%u\n",unsigned(ok));
  return ok;
}
HWND OutputWindow() noexcept {return outputWindow.load();}
bool HasD3D12Output() noexcept {
  const auto window=dx12Window.load();
  return window&&IsWindow(window);
}
OutputInfo OutputStatus() noexcept {
  return {changes.load(),outputFormat.load(),presents.load(),syncInterval.load(),colorSpace.load(),lastResize.load()};
}
uint64_t OutputSize() noexcept {return outputSize.load();}
void Publish(Frame frame) noexcept {
  const bool release=!frame.menu&&inputHost;
  if(release)Unbind();
  if(!frame.layers[0].image&&!frame.layers[1].image)frame.host=nullptr;
  std::lock_guard guard(publishLock);
  latest=std::move(frame);active=latest.host;
  if(!latest.menu)interactiveUntil=0;
}
void Hide() noexcept {
  if(active.load()||inputHost)Publish({});
}
Pointer ReadPointer(HWND host,int w,int h) noexcept {
  if(inputHost!=host){
    Unbind();
    inputHost=host;rawButtons=RawButtonsOnly();dx=0;dy=0;
    wasDown=(GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0;
    DWORD pid=0;const DWORD tid=GetWindowThreadProcessId(host,&pid);
    if(tid&&pid==GetCurrentProcessId())
      inputHook=SetWindowsHookExW(WH_GETMESSAGE,Messages,nullptr,tid);
    if(!inputHook)error=HRESULT_FROM_WIN32(GetLastError());
  }
  POINT pos{};GetCursorPos(&pos);ScreenToClient(host,&pos);
  CURSORINFO ci{};ci.cbSize=sizeof ci;
  const auto mx=dx.exchange(0),my=dy.exchange(0);
  bool hidden=GetCursorInfo(&ci)&&!(ci.flags&CURSOR_SHOWING);
  if(hidden){
    if(!virtualMode)virtualPos={w/2,h/2};
    virtualPos.x=std::clamp<LONG>(virtualPos.x+mx,0,w-1);
    virtualPos.y=std::clamp<LONG>(virtualPos.y+my,0,h-1);
    pos=virtualPos;
  }
  virtualMode=hidden;
  const bool down=(GetAsyncKeyState(VK_LBUTTON)&0x8000)!=0;
  // Poll only for drag state. A delayed WM_LBUTTONDOWN is the same physical press.
  const bool press=inputHook?presses.load()!=0:down&&!wasDown;
  if(inputHook&&press)--presses;
  wasDown=down;
  return {pos,down,press&&GetTickCount64()<interactiveUntil.load(),hidden};
}
Stats Status() noexcept {return {chains.load(),draws.load(),api.load(),error.load()};}
}
