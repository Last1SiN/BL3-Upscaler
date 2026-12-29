#pragma once
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <memory>
#include <cstring>
#include <io.h>
#include <cwchar>

namespace bl3::ngx {

// The controller samples atomics, never graph pointers or GPU objects.
// Running snapshots may span adjacent frames. Only a quiescent final
// report can establish ownership balance and permit another activation.
struct Bl3LiveSession {
  // Serialize only diagnostic writes. On rollover keep the startup lines and
  // the latest half of the session, starting at a complete record.
  static constexpr long LogLimit=1024*1024;
  template<class... Args>
  static int Log(std::FILE* out,const char* fmt,Args... args) noexcept {
    char line[2048];
    const int n=std::snprintf(line,sizeof(line),fmt,args...);
    if(n<0||size_t(n)>=sizeof(line))return -1;
    const std::lock_guard<std::mutex> guard(log_mutex);
    const long end=std::ftell(out);
    if(end<0)return -1;
    if(end>LogLimit-n){
      constexpr long half=LogLimit/2;
      std::unique_ptr<char[]> tail(new(std::nothrow) char[half]);
      if(!tail||std::fseek(out,end-half,SEEK_SET)!=0)return -1;
      const auto count=std::fread(tail.get(),1,half,out);
      if(count!=half||std::fseek(out,0,SEEK_SET)!=0)return -1;
      long header=0;
      for(long i=1;i<=4096;++i)if(std::fgetc(out)=='\n')header=i;
      if(std::fseek(out,header,SEEK_SET)!=0||_chsize_s(_fileno(out),header)!=0)return -1;
      if(std::fputs("--- older events omitted ---\n",out)<0)return -1;
      const auto split=static_cast<char*>(std::memchr(tail.get(),'\n',half));
      if(split){
        const auto bytes=size_t(tail.get()+half-(split+1));
        if(std::fwrite(split+1,1,bytes,out)!=bytes)return -1;
      }
    }
    return std::fwrite(line,1,size_t(n),out)==size_t(n)?n:-1;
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
    return uint64_t(uint32_t(active))*12==uint64_t(uint32_t(display))*Units(mode)&&
           (active>>32)*12==(display>>32)*Units(mode);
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
    unsigned closed,failed,pool,hooks;
    bool retired,detached;
    unsigned skipped{}; // Collected destination markers that never entered GPU preparation.

    bool Progress(unsigned frames)const noexcept {
      return routed>=frames&&completed>=frames&&published>=frames&&resets&&
        !failed&&!closed&&!busy&&!order&&!replays&&!unmatched;
    }
    bool CanRestart()const noexcept {
      return retired&&detached&&closed&&!failed&&pool==4&&!hooks&&
        submitted&&submitted==completed&&retained==released&&retained>=submitted&&retained-submitted==skipped&&
        published==routed&&!busy&&!order&&!replays&&!unmatched;
    }
  };

  unsigned cycle;
  uint64_t start;
  uint64_t previous{};
  bool first_route{},sustained{};

  bool Due(uint64_t now,const Snapshot& s)const noexcept {
    return (!first_route&&s.routed&&s.completed)||
      (!sustained&&s.routed>4096&&s.completed>4096)||
      (now-(previous?previous:start)>=(previous?10000u:2000u));
  }

  bool Write(std::FILE* out,uint64_t now,const Snapshot& s,const char* event) noexcept {
    if(Log(out,"%s cycle=%u ms=%llu feature=%ux%u->%ux%u quality=%u builds=%u shifted=%u "
        "submitted=%u completed=%u published=%u routed=%u resets=%u retained=%u released=%u "
        "busy=%u full=%u order=%u replays=%u unmatched=%u closed=%u failed=%u pool=%u "
        "hooks=%u retired=%u detached=%u restart_candidate=%u skipped=%u\n",
        event,cycle,static_cast<unsigned long long>(now-start),s.width,s.height,s.outw,s.outh,
        s.quality,s.builds,s.shifted,s.submitted,s.completed,s.published,s.routed,s.resets,
        s.retained,s.released,s.busy,s.full,s.order,s.replays,s.unmatched,s.closed,s.failed,
        s.pool,s.hooks,unsigned(s.retired),unsigned(s.detached),unsigned(s.CanRestart()),s.skipped)<0||
        std::fflush(out)!=0)return false;
    previous=now;
    first_route|=s.routed&&s.completed;
    sustained|=s.routed>4096&&s.completed>4096;
    return true;
  }
};
} // namespace bl3::ngx
