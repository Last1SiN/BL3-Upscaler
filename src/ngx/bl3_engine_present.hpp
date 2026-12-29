#pragma once
#include <windows.h>
#include <dxgi.h>
#include <evntrace.h>
#include <evntcons.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <memory>
#pragma comment(lib,"advapi32.lib")

namespace bl3::ngx {
// Real-time, PID-filtered DXGI events. No swap-chain patch, ETL file or
// per-frame work on the game's presentation thread. Only successful calls
// are counted. Scanout and dropped frames require separate display evidence.
class EnginePresent final {
  static constexpr GUID dxgi{0xca11c036,0x0102,0x4a2d,{0xa6,0xad,0xf0,0x3c,0xfe,0xd5,0xd3,0xc9}};
  struct Properties {EVENT_TRACE_PROPERTIES p{}; wchar_t name[128]{};} props;
  struct Call {LONGLONG time; UINT64 chain;};
  struct Pending {DWORD tid; Call call; ULONG flags;};
  std::array<Pending,16> pending{};
  std::array<Call,65536> calls{};
  size_t used=0;
  struct Window {LARGE_INTEGER begin{},end{};};
  Window windows[4]{};
  TRACEHANDLE session=0,consumer=INVALID_PROCESSTRACE_HANDLE;
  HANDLE thread=nullptr;
  ULONG error=0,processed=ERROR_INVALID_FUNCTION;
  unsigned rejected=0,invalid=0;
  DWORD pid=GetCurrentProcessId();
  static void WINAPI Receive(EVENT_RECORD* e) noexcept {
    auto& self=*static_cast<EnginePresent*>(e->UserContext);
    const auto& h=e->EventHeader;
    const auto id=h.EventDescriptor.Id;
    if(h.ProcessId!=self.pid||!IsEqualGUID(h.ProviderId,dxgi)||(id!=42&&id!=43))return;
    if(h.EventDescriptor.Version||!e->UserData||(h.Flags&EVENT_HEADER_FLAG_32_BIT_HEADER)){
      ++self.invalid;return;
    }
    Pending* slot=nullptr;
    for(auto& p:self.pending)if(p.tid==h.ThreadId){slot=&p;break;}
    if(id==42) {
      if(e->UserDataLength<12||slot){++self.invalid;return;}
      for(auto& p:self.pending)if(!p.tid){
        auto* data=static_cast<const unsigned char*>(e->UserData);
        p.tid=h.ThreadId;
        p.call.time=h.TimeStamp.QuadPart;
        std::memcpy(&p.call.chain,data,8);
        std::memcpy(&p.flags,data+8,4);
        return;
      }
      ++self.invalid;
    } else if(slot) {
      slot->tid=0;
      if(e->UserDataLength<4){++self.invalid;return;}
      ULONG result=0;
      std::memcpy(&result,e->UserData,4);
      if(slot->flags&DXGI_PRESENT_TEST)return;
      if(result!=S_OK){++self.rejected;return;}
      if(!slot->call.chain||self.used==self.calls.size()){++self.invalid;return;}
      self.calls[self.used++]=slot->call;
    }
  }
  static DWORD WINAPI Pump(void* arg) noexcept {
    auto& self=*static_cast<EnginePresent*>(arg);
    self.processed=ProcessTrace(&self.consumer,1,nullptr,nullptr);
    return 0;
  }
 public:
  EnginePresent()=default;
  EnginePresent(const EnginePresent&)=delete;
  ~EnginePresent(){Stop();}
  bool Start() noexcept {
    auto& p=props.p;
    p.Wnode.BufferSize=sizeof(props);
    p.Wnode.Flags=WNODE_FLAG_TRACED_GUID;
    p.Wnode.ClientContext=1;
    p.LogFileMode=EVENT_TRACE_REAL_TIME_MODE;
    p.FlushTimer=1;
    p.LoggerNameOffset=sizeof(p);
    wchar_t name[96]{};
    swprintf_s(name,L"BL3Upscaler-Present-%lu-%llu",pid,GetTickCount64());
    TRACEHANDLE handle=0;
    error=StartTraceW(&handle,name,&p);
    if(error)return false;
    session=handle;
    EVENT_TRACE_LOGFILEW log{};
    log.LoggerName=name;
    log.ProcessTraceMode=PROCESS_TRACE_MODE_REAL_TIME|PROCESS_TRACE_MODE_EVENT_RECORD|PROCESS_TRACE_MODE_RAW_TIMESTAMP;
    log.Context=this;
    log.EventRecordCallback=Receive;
    consumer=OpenTraceW(&log);
    if(consumer==INVALID_PROCESSTRACE_HANDLE){error=GetLastError();Stop();return false;}
    struct Ids {BOOLEAN include; UCHAR reserved; USHORT count; USHORT ids[2];};
    static_assert(offsetof(Ids,ids)==offsetof(EVENT_FILTER_EVENT_ID,Events));
    Ids ids{TRUE,0,2,{42,43}};
    EVENT_FILTER_DESCRIPTOR filters[]{
      {reinterpret_cast<ULONGLONG>(&pid),sizeof(pid),EVENT_FILTER_TYPE_PID},
      {reinterpret_cast<ULONGLONG>(&ids),sizeof(ids),EVENT_FILTER_TYPE_EVENT_ID}
    };
    ENABLE_TRACE_PARAMETERS options{};
    options.Version=ENABLE_TRACE_PARAMETERS_VERSION_2;
    options.EnableFilterDesc=filters;
    options.FilterDescCount=2;
    error=EnableTraceEx2(session,&dxgi,EVENT_CONTROL_CODE_ENABLE_PROVIDER,TRACE_LEVEL_VERBOSE,2,0,1000,&options);
    if(error){Stop();return false;}
    thread=CreateThread(nullptr,0,Pump,this,0,nullptr);
    if(!thread){error=GetLastError();Stop();return false;}
    return true;
  }
  bool SetCoverage(const std::array<LARGE_INTEGER,4>& edges) noexcept {
    for(unsigned i=1;i<=3;++i)
      if(edges[i-1].QuadPart<=0||edges[i].QuadPart<=edges[i-1].QuadPart)return false;
    for(unsigned i=1;i<=3;++i)windows[i]={edges[i-1],edges[i]};
    return true;
  }
  void Begin(unsigned i) noexcept {QueryPerformanceCounter(&windows[i].begin);}
  void End(unsigned i) noexcept {QueryPerformanceCounter(&windows[i].end);}
  void Stop() noexcept {
    if(!session)return;
    const auto rc=ControlTraceW(session,nullptr,&props.p,EVENT_TRACE_CONTROL_STOP);
    if(rc)error=rc;
    session=0;
    if(thread&&WaitForSingleObject(thread,rc?0:3000)!=WAIT_OBJECT_0){
      CloseTrace(consumer);
      consumer=INVALID_PROCESSTRACE_HANDLE;
      WaitForSingleObject(thread,INFINITE);
      if(!error)error=ERROR_TIMEOUT;
    }
    if(thread)CloseHandle(thread);
    thread=nullptr;
    if(consumer!=INVALID_PROCESSTRACE_HANDLE)CloseTrace(consumer);
  }
  bool Report(FILE* out) noexcept {
    Stop();
    LARGE_INTEGER hz{};
    QueryPerformanceFrequency(&hz);
    const auto lost=props.p.EventsLost+props.p.RealTimeBuffersLost;
    std::fprintf(out,"dxgi error=%lu pump=%lu lost=%lu malformed=%u rejected=%u accepted=%zu\n",
      error,processed,lost,invalid,rejected,used);
    if(error||processed||lost||invalid||!hz.QuadPart)return false;
    auto gaps=std::unique_ptr<LONGLONG[]>(new(std::nothrow) LONGLONG[used]);
    if(!gaps)return false;
    UINT64 chain=0;
    bool ok=true;
    for(unsigned i=1;i<=3;++i) {
      const auto a=windows[i].begin.QuadPart,b=windows[i].end.QuadPart;
      LONGLONG last=0;
      size_t n=0;
      unsigned conflicts=0;
      for(size_t j=0;j<used;++j){
        const auto& c=calls[j];
        if(c.time<a||c.time>=b)continue;
        if(!chain)chain=c.chain;
        if(chain!=c.chain||c.time<=last){++conflicts;continue;}
        if(n)gaps[n-1]=c.time-last;
        last=c.time;
        ++n;
      }
      if(conflicts||n<2||b<=a){
        std::fprintf(out,"present=%u invalid count=%zu conflicts=%u\n",i,n,conflicts);
        ok=false;continue;
      }
      std::sort(gaps.get(),gaps.get()+n-1);
      const auto ms=[&](size_t p){return double(gaps[((n-1)*p+99)/100-1])*1000.0/double(hz.QuadPart);};
      std::fprintf(out,"present=%u count=%zu fps=%.3f p50_ms=%.3f p95_ms=%.3f p99_ms=%.3f\n",
        i,n,double(n)*double(hz.QuadPart)/double(b-a),ms(50),ms(95),ms(99));
    }
    return ok;
  }
};
}
