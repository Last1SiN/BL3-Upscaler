#pragma once
#include "private_output/conversion_math.hpp"
#include <cstdint>
#include <bit>
#include <algorithm>
#include <cstring>

namespace bl3::ngx {

// The primary scene View supplies geometry and reprojection independently
// of postprocessing. Keep the unscaled rectangle separate from allocation.
struct Bl3SceneFrame {
  using Size=std::array<uint32_t,2>;
  Size active{},backing{},display{};
  private_output::Float2 jitter{};
  uint32_t number{};
  bool cut{};
  struct Shift {
    std::array<float,2> pixels,clip;
    bool Matches(uint64_t px,uint64_t matrix,const Bl3SceneFrame& f) const noexcept {
      return px==std::bit_cast<uint64_t>(pixels)&&matrix==std::bit_cast<uint64_t>(clip)&&
        std::abs(f.jitter.x-pixels[0])<0.00001f&&std::abs(f.jitter.y-pixels[1])<0.00001f;
    }
  };
  static Shift Sample(unsigned index,Size size) noexcept {
    // Eight centered, stratified subpixel samples in render pixels.
    constexpr int xy[][2]={{1,-3},{-1,3},{5,1},{-3,-5},{-5,5},{-7,-1},{3,7},{7,-7}};
    const auto& p=xy[index%8];
    const float x=p[0]/16.f,y=p[1]/16.f;
    return {{x,y},{2.f*x/size[0],-2.f*y/size[1]}};
  }
  static Shift FsrSample(unsigned index,Size size,unsigned output_width) noexcept {
    const auto halton=[](unsigned n,unsigned base){
      float value=0,weight=1;
      while(n){weight/=float(base);value+=weight*float(n%base);n/=base;}
      return value-.5f;
    };
    const float ratio=float(output_width)/float(size[0]);
    const unsigned phases=unsigned(8.f*ratio*ratio);
    const auto n=index%(phases?phases:1)+1;
    const float x=halton(n,2),y=halton(n,3);
    return {{x,y},{2.f*x/size[0],-2.f*y/size[1]}};
  }
  struct alignas(16) Matrices {float data[0x570/4];};
  template<class Invert,class Update>
  static bool Apply(Matrices& scratch,Shift shift,Invert inverse,Update update) {
    auto* a=scratch.data;
    if(a[0x560/4]!=0||a[0x564/4]!=0||!std::isfinite(a[0])||a[0]==0||
       !std::isfinite(a[5])||a[5]==0||a[11]!=1||a[15]!=0||
       std::memcmp(a,a+16,64)!=0)return false;
    alignas(16) float inv[16]{};
    for(unsigned i=0;i<2;++i)a[0x560/4+i]=shift.clip[i];
    for(unsigned off:{0u,0xc0u}){
      auto* m=a+off/4;
      m[8]+=shift.clip[0];m[9]+=shift.clip[1];
      if(inverse(inv,m)!=inv)return false;
      for(float x:inv)if(!std::isfinite(x))return false;
      std::memcpy(a+(off?0x100:0x80)/4,inv,64);
    }
    update(a);
    return std::memcmp(a+0x560/4,shift.clip.data(),8)==0;
  }
  // Select a single uninterrupted sequence. Never pool timings across
  // fallback, camera cuts, state changes or missing render frames.
  struct Coverage {
    unsigned length{},best{},end{};
    uint32_t previous{};
    uintptr_t state{};
    void Push(unsigned index,bool accepted,uint32_t number,uintptr_t view,bool cut) {
      if(!accepted||!view){length=0;return;}
      length=length&&!cut&&state==view&&previous+1u==number?length+1:1;
      previous=number;state=view;
      if(length>best){best=length;end=index;}
    }
  };
  static bool NativeMatch(uint64_t expected,uint64_t active,uint64_t display,
                          uint64_t origin,uint64_t display_origin,uint32_t aa) noexcept {
    return uint32_t(expected)&&(expected>>32)&&expected==active&&expected==display&&
           !origin&&!display_origin&&!aa;
  }
  bool SameAspect() const noexcept {
    const auto x=uint64_t(display[0])*active[1],y=uint64_t(display[1])*active[0];
    return (x>y?x-y:y-x)<(std::max)(display[0],display[1]);
  }
  bool Upscaling() const noexcept {
    return active[0]&&active[1]&&display[0]>active[0]&&display[1]>active[1]&&
      SameAspect();
  }
  // Includes DLAA (active==display): a same-resolution supersampling pass still
  // needs the NGX temporal path and its jitter/exposure inputs, so it must not
  // be rejected by the strict "display > active" upscale check.
  bool Supersampling() const noexcept {
    return active[0]&&active[1]&&display[0]>=active[0]&&display[1]>=active[1]&&
      SameAspect();
  }
  static std::optional<Bl3SceneFrame> Decode(std::span<const uint8_t> view,
      Size render,Size allocation,Size unscaled) noexcept {
    using namespace private_output;
    if(view.size()!=2448)return {};
    for(unsigned i=0;i<2;++i)
      if(!render[i]||render[i]>allocation[i]||allocation[i]>16384||
         unscaled[i]<render[i]||unscaled[i]>16384)return {};
    const auto origin=LoadFloat4(view,138),a=LoadFloat4(view,139),b=LoadFloat4(view,140);
    const auto matches=[](Float4 row,Size size) {
      return row.x==float(size[0])&&row.y==float(size[1])&&
        std::abs(row.x*row.z-1.f)<1e-5f&&std::abs(row.y*row.w-1.f)<1e-5f;
    };
    if(!origin||origin->x!=0||origin->y!=0||!a||!b||!matches(*a,render)||!matches(*b,allocation))return {};
    for(unsigned first:{127u,131u}) {
      bool denominator=false;
      for(unsigned j=0;j<4;++j) {
        const auto row=LoadFloat4(view,first+j);
        if(!row)return {};
        denominator|=row->w!=0;
      }
      if(!denominator)return {};
    }
    const auto shift=LoadFloat4(view,30);
    if(!shift)return {};
    Bl3SceneFrame out{render,allocation,unscaled,{shift->x*a->x*.5f,-shift->y*a->y*.5f}};
    if(std::abs(out.jitter.x)>1.f||std::abs(out.jitter.y)>1.f)return {};
    uint32_t state;
    float camera;
    std::memcpy(&out.number,view.data()+0x978,4);
    std::memcpy(&state,view.data()+0x97c,4);
    std::memcpy(&camera,view.data()+0x980,4);
    if(state>=8||(camera!=0&&camera!=1))return {};
    out.cut=camera!=0;
    return out;
  }
};
}
