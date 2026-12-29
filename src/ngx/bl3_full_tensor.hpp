#pragma once
#include "runtime_api.hpp"
#include <memory>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstring>
#include <wrl/client.h>
#include <d3d12.h>

namespace bl3::ngx {
// Private RTX experiment. Only the pinned Navi2 SDK and preverified machine
// code are eligible. No CUDA context or cross-queue synchronization in BL3.
class FullTensor {
 public:
  using Load = bool(*)(LUID,unsigned,unsigned char*,unsigned&);
 private:
  using List=ID3D12GraphicsCommandList;
  using Resource=ID3D12Resource;
  using State=ID3D12PipelineState;
  using Launch=int(*)(List*,void*,UINT,UINT,UINT,const void*,UINT);
  using Destroy=int(*)(ID3D12Device*,void*);
  using Create=int(*)(ID3D12Device*,const void*,UINT,UINT,UINT,UINT,const char*,void**);
  using Dispatch=void(STDMETHODCALLTYPE*)(List*,UINT,UINT,UINT);
  using Set=void(STDMETHODCALLTYPE*)(List*,State*);
  using Barrier=void(STDMETHODCALLTYPE*)(List*,UINT,const D3D12_RESOURCE_BARRIER*);
  Microsoft::WRL::ComPtr<ID3D12Device> device_;
  Launch launch_{};
  Destroy destroy_{};
  void* shader_[12]{};
  bool small_{},ready_{},learned_{};
  State* pipeline_[28]{};
  Microsoft::WRL::ComPtr<Resource> weights_,scratch_;
  // This guard only exists around ffxDispatch on our own exclusive list.
  // Learn the complete graph on an unmodified evaluation before substituting
  // any commands. A mismatch permanently reverts this context to stock.
  struct Recording {
    FullTensor& owner;
    List* list;
    void** original;
    std::array<void*,86> methods;
    static inline thread_local Recording* current=nullptr;
    unsigned stage=0,issued=0;
    State* state=nullptr;
    Resource *weights=nullptr,*scratch=nullptr;
    bool ordered=false,failed=false;
    Recording(FullTensor& t,List* l):owner(t),list(l),original(*reinterpret_cast<void***>(l)){
      // The pinned SDK transitions its immutable initializer only on first use.
      weights=t.weights_.Get();
      std::copy_n(original,methods.size(),methods.begin());
      methods[14]=std::bit_cast<void*>(&Run);
      methods[25]=std::bit_cast<void*>(&Bind);
      methods[26]=std::bit_cast<void*>(&Order);
      current=this;
      *reinterpret_cast<void***>(l)=methods.data();
    }
    ~Recording(){
      *reinterpret_cast<void***>(list)=original;
      current=nullptr;
    }
    static void STDMETHODCALLTYPE Bind(List* l,State* p){
      current->state=p;
      std::bit_cast<Set>(current->original[25])(l,p);
    }
    static void STDMETHODCALLTYPE Order(List* l,UINT count,const D3D12_RESOURCE_BARRIER* barriers){
      auto& c=*current;
      for(UINT i=0;i<count;++i){
        const auto& b=barriers[i];
        if(b.Type==D3D12_RESOURCE_BARRIER_TYPE_UAV&&c.stage>=3&&c.stage<=25&&(c.stage&1)){
          auto r=b.UAV.pResource;
          if(!r||(c.scratch&&r!=c.scratch)){c.owner.ready_=false;continue;}
          if(!c.scratch){
            auto desc=r->GetDesc();
            if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_BUFFER||
               desc.Width!=(c.owner.small_?20880256u:83232256u))c.owner.ready_=false;
            c.scratch=r;
          }
          c.ordered=true;
        }
        if(b.Type==D3D12_RESOURCE_BARRIER_TYPE_TRANSITION&&c.stage<4&&
           b.Transition.StateAfter==D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE){
          auto r=b.Transition.pResource;
          if(r){auto desc=r->GetDesc();
            if(desc.Dimension==D3D12_RESOURCE_DIMENSION_BUFFER&&desc.Width==131072){
              if(c.weights&&c.weights!=r)c.owner.ready_=false;
              c.weights=r;
            }
          }
        }
      }
      std::bit_cast<Barrier>(c.original[26])(l,count,barriers);
    }
    bool Grid(UINT x,UINT y,UINT z)const{
      constexpr UINT cols[]={40,240,188,30,188,30,188,15,94,15,94,15,94,8,47,8,47,8,47,8,94,15,94,120,188,30,188,120};
      constexpr UINT rows[]={23,135,1,1080,1,1080,1,540,1,540,1,540,1,270,1,270,1,270,1,270,1,540,1,135,1,1080,1,68};
      if(stage>28||!state||z!=1)return false;
      auto div=owner.small_?2u:1u;
      return x==(cols[stage-1]+div-1)/div&&y==(rows[stage-1]+div-1)/div;
    }
    static void STDMETHODCALLTYPE Run(List* l,UINT x,UINT y,UINT z){
      auto& c=*current;
      auto& t=c.owner;
      const unsigned n=++c.stage;
      if(!c.Grid(x,y,z))t.ready_=false;
      if(t.ready_){
        if(!t.learned_)t.pipeline_[n-1]=c.state;
        else if(t.pipeline_[n-1]!=c.state)t.ready_=false;
      }
      if(t.ready_&&n>=4&&n<=26&&!(n&1)){
        if(!c.ordered||!c.weights||!c.scratch)t.ready_=false;
        else if(!t.learned_){t.weights_=c.weights;t.scratch_=c.scratch;}
        else if(t.weights_.Get()!=c.weights||t.scratch_.Get()!=c.scratch)t.ready_=false;
        else{
          const UINT64 args[]={c.scratch->GetGPUVirtualAddress(),c.weights->GetGPUVirtualAddress()};
          const UINT blocks=n==4||n==6||n==26?32400:n>=14&&n<=20?2025:8100;
          c.ordered=false;
          if(t.launch_(l,t.shader_[n/2-2],t.small_?(blocks+3)/4:blocks,1,1,args,sizeof(args))){
            // Do not retry an uncertain recording or submit this list.
            t.ready_=false;c.failed=true;
          }else ++c.issued;
          return;
        }
      }
      c.ordered=false;
      std::bit_cast<Dispatch>(c.original[14])(l,x,y,z);
    }
  };
 public:
  std::atomic<unsigned> last{0};
  FullTensor()=default;
  FullTensor(const FullTensor&)=delete;
  FullTensor& operator=(const FullTensor&)=delete;
  void Close(){
    ready_=learned_=false;
    for(auto& h:shader_)if(h){destroy_(device_.Get(),h);h=nullptr;}
    weights_.Reset();scratch_.Reset();device_.Reset();
  }
  void Open(ID3D12Device* device,const RuntimeConfig& cfg,Load load){
    if(!load||device_||!((cfg.output_width==1920&&cfg.output_height==1080&&cfg.width==1280&&cfg.height==720)||
       (cfg.output_width==3840&&cfg.output_height==2160&&cfg.width==2560&&cfg.height==1440)))return;
    small_=cfg.output_height==1080;
    unsigned size=small_?194448:195728;
    std::unique_ptr<unsigned char[]> data(new(std::nothrow) unsigned char[size]);
    if(!data||!load(device->GetAdapterLuid(),cfg.output_height,data.get(),size))return;
    static const HMODULE module=LoadLibraryExW(L"nvapi64.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!module)return;
    const auto query=std::bit_cast<void*(*)(UINT)>(GetProcAddress(module,"nvapi_QueryInterface"));
    if(!query)return;
    static const bool initialized=[](auto q){auto init=std::bit_cast<int(*)()>(q(0x0150e828));return init&&init()==0;}(query);
    if(!initialized)return;
    const auto create=std::bit_cast<Create>(query(0x1dc7261f));
    launch_=std::bit_cast<Launch>(query(0x5c52bb86));
    destroy_=std::bit_cast<Destroy>(query(0x7fb785ba));
    if(!create||!launch_||!destroy_)return;
    device_=device;
    unsigned cursor=0;
    for(auto& h:shader_){
      if(size-cursor<4){Close();return;}
      UINT bytes=0;std::memcpy(&bytes,data.get()+cursor,4);cursor+=4;
      if(!bytes||bytes>size-cursor||create(device,data.get()+cursor,bytes,128,1,1,"test",&h)||!h){Close();return;}
      cursor+=bytes;
    }
    ready_=cursor==size;
  }
  template<class F> bool Record(List* list,F dispatch){
    if(!ready_||Recording::current){last.store(0,std::memory_order_relaxed);return dispatch();}
    Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList10> supported;
    if(FAILED(list->QueryInterface(IID_PPV_ARGS(&supported)))||supported.Get()!=list){
      ready_=false;last=0;return dispatch();
    }
    Recording record(*this,list);
    const bool ok=dispatch();
    if(record.stage!=28||!ok)ready_=false;
    learned_=ready_;
    last.store(record.issued,std::memory_order_relaxed);
    return ok&&!record.failed;
  }
};
} // namespace bl3::ngx
