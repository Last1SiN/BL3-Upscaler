#pragma once
#include "bl3_d3d12_dispatch_boundary.hpp"

namespace bl3::ngx {
// BL3 has two state stores. An empty recording has no local entries. Only
// after the primary manager drains its pending array can the queue-global
// state be used for a private list, before the next RHI packet executes.
struct Bl3SceneQueue {
  using States=std::array<uint32_t,3>;
  static bool Pointer(uintptr_t p) {return p>=65536&&p<0x00007fffffff0000ULL&&!(p&7);}
  template<class Read>
  static std::optional<uint32_t> PlaneZero(uintptr_t object,uintptr_t native,Read read) {
    if(!Pointer(object)||!Pointer(native)||read(object+0x18)!=native)return {};
    const auto mode=read(object+0xb4),count=read(object+0x7e),header=read(object+0x80);
    if(!mode||uint8_t(*mode)!=1||!count||!uint16_t(*count)||!header)return {};
    uint32_t state=uint32_t(*header);
    if(state&0x80000000u)state&=0x7fffffffu;
    else {
      const auto external=read(object+0x98);
      if(!external||(*external&&!Pointer(*external)))return {};
      const auto value=read(*external?*external:object+0x88);
      if(!value)return {};
      state=uint32_t(*value);
    }
    if(state>=0x7fffffffu)return {};
    return state;
  }
  struct Position {uintptr_t queue,successor;bool flushed;};
  template<class Read,class Flush>
  static std::optional<Position> Drain(uintptr_t base,uintptr_t c,Read read,Flush flush,unsigned* progress=nullptr,bool do_flush=true) {
    if(progress)*progress=1;
    using Rhi=Bl3D3D12DispatchBoundary;
    const auto at=[&](uintptr_t p,uintptr_t offset){return Pointer(p)?read(p+offset).value_or(0):0;};
    const auto engine_device=at(c,0x1b8),manager=at(engine_device,0x30),queue=at(manager,0x18);
    const auto root=at(engine_device,0x5d8),fence=at(manager,0xd8);
    if(!Pointer(base)||!Pointer(c)||!Pointer(engine_device)||!Pointer(manager)||!Pointer(queue)||!Pointer(fence)||
       at(c,0)!=base+Rhi::kContextTable||at(base+Rhi::kContextTable,16*8)!=base+Rhi::kFlush||
       uint8_t(read(c+0x1a9).value_or(1))||at(root,0)!=c||at(manager,0)!=base+0x04daa740||
       uint32_t(read(manager+0xe0).value_or(1))!=0)return {};
    if(progress)*progress=2;
    const auto current=[&](){
      const auto h=at(c,0x468);
      return Pointer(h)&&at(h,0x10)==manager&&at(h,0x18)==c&&Pointer(at(h,0x38))&&
        at(h,0x38)==at(c,0x470)&&uint8_t(read(h+0x50).value_or(1))==0&&
        Pointer(at(h,0x28))?h:uintptr_t{};
    };
    const auto h=current();
    if(!h)return {};
    if(progress)*progress=3;
    const auto before=at(h,0x28);
    const auto serial=read(fence+0x30),pending=read(engine_device+0x28);
    if(!serial||*serial==UINT64_MAX||!pending||uint32_t(*pending)>64||
       uint32_t(*pending)>uint32_t(*pending>>32))return {};
    if(progress)*progress=4;
    // No forced list break: return the current list's successor as the batch
    // insertion anchor. The SubmitPacket insert orders NGX after the marker.
    if(!do_flush)return Position{queue,before,false};
    const auto empty=[&](){
      for(uintptr_t offset=0x2c44;offset<=0x2c54;offset+=8)if(read(c+offset)!=0)return false;
      return uint32_t(read(engine_device+0x28).value_or(UINT64_MAX))==0;
    };
    const bool drain=!empty();
    if(drain)flush(c);
    if(progress)*progress=5;
    const auto next=current();
    if(!next||!empty()||at(manager,0x18)!=queue||at(manager,0xd8)!=fence||
       at(engine_device,0x30)!=manager||at(root,0)!=c||at(c,0x1b8)!=engine_device||
       read(fence+0x30)!=*serial+unsigned(drain)||
       (drain&&(next==h||at(next,0x28)==before)))return {};
    if(progress)*progress=6;
    // No deferred, inline or pending transition may straddle our list.
    for(uintptr_t offset:{0xa0u,0xb0u,0x100u})
      if(uint32_t(read(next+offset).value_or(UINT64_MAX)))return {};
    if(progress)*progress=7;
    return Position{queue,at(next,0x28),drain};
  }
};
}
