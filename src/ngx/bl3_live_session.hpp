#pragma once
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <memory>
#include <cstring>
#include <io.h>
#include <cwchar>
#include <share.h>
#include <filesystem>
#include <windows.h>

namespace bl3::ngx {

// The controller samples atomics, never graph pointers or GPU objects.
// Running snapshots may span adjacent frames. Only a quiescent final
// report can establish ownership balance and permit another activation.
struct Bl3LiveSession {
  // Keep the last session even when the launcher briefly starts two processes.
  static FILE* OpenLog(const std::filesystem::path& root,
                       const std::filesystem::path& temp={}) {
    SYSTEMTIME t{};GetLocalTime(&t);
    const auto pid=GetCurrentProcessId();
    wchar_t alternate[100]{};
    swprintf_s(alternate,L"BL3Upscaler-%04u%02u%02u-%02u%02u%02u-%lu.log",
      unsigned(t.wYear),unsigned(t.wMonth),unsigned(t.wDay),unsigned(t.wHour),
      unsigned(t.wMinute),unsigned(t.wSecond),pid);
    for(int location=0;location<3;++location){
      if(location==2&&temp.empty())break;
      const auto path=(location==2?temp:root)/(location?alternate:L"BL3Upscaler.log");
      FILE* f=_wfsopen(path.c_str(),L"a+b",_SH_DENYWR);
      if(!f)continue;
      if(!std::setvbuf(f,nullptr,_IONBF,0)&&!std::fseek(f,0,SEEK_END)&&
         Log(f,"BL3 Upscaler 0.9.5-test2 | session started | local time | PID %lu | log=%s\n",
             pid,location==0?"main":location==1?"alternate":"temp")>0)return f;
      std::fclose(f);
    }
    OutputDebugStringW(L"BL3 Upscaler: cannot write logs in Win64 or TEMP\n");
    return nullptr;
  }
  // One unbuffered write per event. No per-frame output or disk flush.
  static constexpr long LogLimit=256*1024;
  template<class... Args>
  static int Log(std::FILE* out,const char* fmt,Args... args) noexcept {
    if(!out)return -1;
    const std::lock_guard<std::mutex> guard(log_mutex);
    SYSTEMTIME t{};
    GetLocalTime(&t);
    char line[2048];
    const int prefix=std::snprintf(line,sizeof line,"[%04u-%02u-%02u %02u:%02u:%02u.%03u] ",
      unsigned(t.wYear),unsigned(t.wMonth),unsigned(t.wDay),unsigned(t.wHour),
      unsigned(t.wMinute),unsigned(t.wSecond),unsigned(t.wMilliseconds));
    if(prefix<=0||size_t(prefix)>=sizeof line)return -1;
    const int n=std::snprintf(line+prefix,sizeof line-prefix,fmt,args...);
    if(n<0||size_t(n)>=sizeof line-prefix)return -1;
    size_t length=size_t(prefix)+n;
    if(line[length-1]!='\n')line[length++]='\n';
    const long end=std::ftell(out);
    if(end<0)return -1;
    if(size_t(end)+length>LogLimit){
      // Drop the oldest complete records only, retaining the newest 128 KiB.
      constexpr long half=LogLimit/2;
      std::unique_ptr<char[]> tail(new(std::nothrow) char[half]);
      if(!tail||std::fseek(out,end-half,SEEK_SET)!=0||
         std::fread(tail.get(),1,half,out)!=half)return -1;
      const auto split=static_cast<char*>(std::memchr(tail.get(),'\n',half));
      if(std::fseek(out,0,SEEK_SET)!=0||_chsize_s(_fileno(out),0)!=0)return -1;
      if(split){
        const auto count=size_t(tail.get()+half-(split+1));
        if(std::fwrite(split+1,1,count,out)!=count)return -1;
      }
    }
    return std::fwrite(line,1,length,out)==length?n:-1;
  }
  inline static std::mutex log_mutex;
  static bool PluginPath(const wchar_t* host,size_t n,const wchar_t* path,size_t m) noexcept {
    constexpr wchar_t game[]=L"\\Borderlands3.exe";
#ifdef BL3_STANDALONE
    constexpr wchar_t plugin[]=L"\\X3DAudio1_7.dll";
#else
    constexpr wchar_t plugin[]=L"\\Plugins\\BL3Upscaler.dll";
#endif
    constexpr size_t a=sizeof(game)/sizeof(wchar_t)-1,b=sizeof(plugin)/sizeof(wchar_t)-1;
    return host&&path&&n>=a+2&&m>=b+2&&n-a==m-b&&host[1]==L':'&&
      ((host[0]>=L'A'&&host[0]<=L'Z')||(host[0]>=L'a'&&host[0]<=L'z'))&&
      !_wcsicmp(host+n-a,game)&&!_wcsicmp(path+m-b,plugin)&&!_wcsnicmp(host,path,n-a);
  }
  // Rational ratios preserve equal X/Y scale at common 16:9 sizes.
  static constexpr unsigned Units(unsigned mode) noexcept {
    constexpr unsigned ratios[]={0,12,8,7,6,4};
    return mode<6?ratios[mode]:0;
  }
  static constexpr float Fraction(float stock,unsigned mode,bool viewport) noexcept {
    return viewport&&Units(mode)&&stock>=0.25f&&stock<=2.f?float(Units(mode))/12.f:stock;
  }
  static constexpr bool Matches(unsigned mode,uint64_t active,uint64_t display) noexcept {
    if(!mode)return true;
    if(!Units(mode)||!uint32_t(active)||!(active>>32))return false;
    // Viewport sizes are integral even when the requested scale is not.
    auto fits=[mode](uint64_t a,uint64_t d){
      const auto scaled=d*Units(mode);
      return a==scaled/12||a==(scaled+11)/12;
    };
    return fits(uint32_t(active),uint32_t(display))&&
           fits(active>>32,display>>32);
  }
  static constexpr uint64_t Allocation(uint64_t requested,uint64_t display) noexcept {
    const auto width=uint32_t(requested),height=uint32_t(requested>>32);
    if(!width||!height||width>16384||height>16384||
       uint32_t(display)>16384||(display>>32)>16384)return requested;
    return uint64_t((std::max)(width,uint32_t(display)))|
      (uint64_t((std::max)(height,uint32_t(display>>32)))<<32);
  }
  struct Rate {
    uint64_t start{};
    uint32_t last{};
    int fps=-1;
    void Sample(uint64_t ms,uint32_t frame)noexcept{
      const auto elapsed=ms-start;
      if(start&&elapsed<500)return;
      const uint32_t delta=frame-last;
      fps=start&&elapsed<=2000&&delta<20000?int((uint64_t(delta)*1000+elapsed/2)/elapsed):-1;
      start=ms;last=frame;
    }
  };
  struct Snapshot {
    unsigned width,height,outw,outh,quality;
    unsigned builds,shifted,submitted,completed,published,routed,resets;
    unsigned retained,released,busy,full,order,replays,unmatched;
    unsigned closed,failed,pool;
    bool retired,detached;
    unsigned skipped{}; // Collected destination markers that never entered GPU preparation.

    bool Progress(unsigned frames)const noexcept {
      return routed>=frames&&completed>=frames&&published>=frames&&resets&&
        !failed&&!closed&&!busy&&!order&&!replays&&!unmatched;
    }
    bool CanRestart()const noexcept {
      return retired&&detached&&closed&&!failed&&pool==4&&
        submitted&&submitted==completed&&retained==released&&retained>=submitted&&retained-submitted==skipped&&
        published==routed&&!busy&&!order&&!replays&&!unmatched;
    }
  };

  unsigned cycle;
  uint64_t start;
  bool Write(std::FILE* out,uint64_t now,const Snapshot& s,const char* event) noexcept {
    if(!s.failed&&!s.busy&&!s.order&&!s.replays&&!s.unmatched&&
       (!s.detached||s.CanRestart()||(!s.submitted&&s.retired)))
      return Log(out,"%s | cycle=%u elapsed=%llu ms frames=%u completed=%u\n",
        event,cycle,static_cast<unsigned long long>(now-start),s.routed,s.completed)>0;
    if(Log(out,"%s cycle=%u ms=%llu feature=%ux%u->%ux%u quality=%u builds=%u shifted=%u "
        "submitted=%u completed=%u published=%u routed=%u resets=%u retained=%u released=%u "
        "busy=%u full=%u order=%u replays=%u unmatched=%u closed=%u failed=%u pool=%u "
        "retired=%u detached=%u restart_candidate=%u skipped=%u\n",
        event,cycle,static_cast<unsigned long long>(now-start),s.width,s.height,s.outw,s.outh,
        s.quality,s.builds,s.shifted,s.submitted,s.completed,s.published,s.routed,s.resets,
        s.retained,s.released,s.busy,s.full,s.order,s.replays,s.unmatched,s.closed,s.failed,
        s.pool,unsigned(s.retired),unsigned(s.detached),unsigned(s.CanRestart()),s.skipped)<0)return false;
    return true;
  }
};
} // namespace bl3::ngx
