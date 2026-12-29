#pragma once

#include "bl3_taau_engine_profile.hpp"
#include "private_output/texture_state.hpp"

namespace bl3::ngx {

// Invoke only at the selected stock packet on its serialized RHI context,
// before the original dispatcher binds state and records Dispatch.
class Bl3TaauEngineRotation final {
 public:
  using Recording=private_output::TextureRecording;
  using CloseAndRetain=void (*)(uintptr_t context,uintptr_t pending);
  using Reopen=void (*)(uintptr_t context);
  using StockDispatch=void (*)(uintptr_t packet,uintptr_t stream);
  struct Methods { CloseAndRetain close_and_retain; Reopen reopen; };
  struct SelectedPacket { uintptr_t packet,stream,table; uint64_t epoch; };

  static constexpr uint32_t kCloseAndRetain=0x01a55040,kReopen=0x01a58a90;
  static constexpr std::array kSignatures{
    Bl3D3D12DispatchBoundary::Signature{0x01a8ed64,0x1c,"c3f4e513f9ddee0676e60d72bf000a4c2c5a075c8ac0301750800188b16043d0"},
    Bl3D3D12DispatchBoundary::Signature{0x00a6f250,5,"85c6d406a2744a18dcbe3267fe98569c0232097f55c324d669e5120955289415"},
    Bl3D3D12DispatchBoundary::Signature{0x01a501d0,0x1d3,"4c9d5a3143060690c8579bb547e81d20906b233313937e9caf50a0b882e97aee"},
    Bl3D3D12DispatchBoundary::Signature{0x01a52700,0xcb,"72927bf9ff608cc5dc9d542c32bf95bedb3324c8df1668225e068d7a69398658"},
    Bl3D3D12DispatchBoundary::Signature{0x01a5d1b0,0xb0,"95190480911cc24bba9e3460c949a93b099d96b0af9b56c8df4a2554a4606bf4"},
    Bl3D3D12DispatchBoundary::Signature{0x01a77090,0x350,"4ef0298c29b143869d4c83772d233a739ced832104b9e31af112c9aec10255a7"},
    Bl3D3D12DispatchBoundary::Signature{0x01a5d850,0xb1,"1bf05db099c87dfe49d447f21e385f81c929e9b40c58af9864ff236de88eae90"},
    Bl3D3D12DispatchBoundary::Signature{0x01a658f0,0x150,"045ea260bcb6950c954ba1912ae058c198cf3c6b23b902499fa7ae5bfe1b515d"},
    Bl3D3D12DispatchBoundary::Signature{0x01a52670,0x8b,"ef8ff2430202406f0b826eedb6eebd12a4489c7707efaa8b12f9440570d56740"},
    Bl3D3D12DispatchBoundary::Signature{kCloseAndRetain,0x102,"4be89c3f3c0e4124dd30c45684e3054b1acfb284c24f5e2aa6c61915d91124b2"},
    Bl3D3D12DispatchBoundary::kSignatures[2], // Normal pending-batch drain.
    Bl3D3D12DispatchBoundary::kSignatures[3], // Reopen.
    Bl3D3D12DispatchBoundary::Signature{0x01a60b10,0x1a4,"a43a8a743676e940ae9091d61041abb275c124c42fbe5a91eabb8e302a590ff7"},
    Bl3D3D12DispatchBoundary::Signature{0x01a75810,0x1a8,"4678d89115aef6b93f6c8d5453589e857fa338123faf9345018327beeb1d5596"},
    Bl3D3D12DispatchBoundary::Signature{0x01a706d0,0x144,"6596ddfbdae27bde2cc8296df3f3add9d5a8691ef01b691b4dd6ab516f9d89ec"},
    Bl3D3D12DispatchBoundary::Signature{0x01a61980,0x30f,"599e78ae2250dc30dff3e2c0af494ac5b10fd5fc95217ab4042a9f4dd5993065"},
    Bl3D3D12DispatchBoundary::Signature{0x01a48490,0x20a,"1f44a013772e6c56b55d41b9da9ad571b0b0bf0e6249294bf0d42ad43e29edad"},
  };

  struct Split {
    Recording prefix;
    Recording successor;
    uintptr_t context;
    uintptr_t prefix_handle;
    uintptr_t successor_handle;

    // At the engine's first Execute, admit this recording pair only once the
    // exact native successor generation and both list identities are known.
    bool Matches(std::span<const Recording> batch) const noexcept {
      if(!prefix.Valid()||!successor.Valid()||successor.device!=prefix.device||successor.command==prefix.command)return false;
      const auto before=std::find(batch.begin(),batch.end(),prefix);
      const auto after=std::find(batch.begin(),batch.end(),successor);
      if(before==batch.end()||after==batch.end()||before>=after)return false;
      return std::count_if(batch.begin(),batch.end(),[&](Recording item){return item.command==prefix.command;})==1&&
        std::count_if(batch.begin(),batch.end(),[&](Recording item){return item.command==successor.command;})==1;
    }
  };

  template<class ReadWord,class MatchesDigest>
  static std::optional<Bl3TaauEngineRotation> Resolve(uintptr_t base,uint32_t size,uint32_t stamp,
      ReadWord&& read,MatchesDigest&& matches) {
    if(!Bl3TaauEngineProfile::Resolve(base,size,stamp,read,matches))return {};
    for(const auto& site:kSignatures)
      if(!matches(base+site.rva,site.size,site.sha256))return {};
    return Bl3TaauEngineRotation(base);
  }

  Methods NativeMethods() const noexcept {
    return {reinterpret_cast<CloseAndRetain>(base_+kCloseAndRetain),reinterpret_cast<Reopen>(base_+kReopen)};
  }

  // The original packet always runs on the current context. A fresh exact
  // recording pair is required even if reopening itself succeeded.
  template<class ReadWord,class FindRecording,class Around=std::nullptr_t>
  std::optional<Split> ForwardPacket(const Bl3TaauGraphBoundary& graph,Methods engine,StockDispatch original,
      uintptr_t caller,uintptr_t packet,uintptr_t stream,SelectedPacket selected,Recording prefix,
      ReadWord&& read,FindRecording&& recording_for,Around around=nullptr) const {
    std::optional<Split> split;
    if(packet==selected.packet&&stream==selected.stream&&
       graph.MatchesTaggedDispatch(caller,packet,selected.table,selected.epoch,read)) {
      const auto context=Word(read,stream,Bl3TaauGraphBoundary::kPacketContext).value_or(0);
      split=Rotate(engine,context,prefix,read,recording_for);
    }
    if constexpr(std::is_same_v<Around,std::nullptr_t>)original(packet,stream);
    else if(split)around(*split,original,packet,stream);
    else original(packet,stream);
    if(split&&(Word(read,stream,Bl3TaauGraphBoundary::kPacketContext)!=split->context||
       Word(read,split->context,0x468)!=split->successor_handle||
       Word(read,split->successor_handle,0x28)!=split->successor.command||
       recording_for(split->successor.command)!=split->successor))return {};
    return split;
  }

  struct Upload { uintptr_t native,gpu,offset; };
  using Uploads=std::array<Upload,2>;

  // Only after the original dispatch has flushed its loose constants.
  // b0 comes from the current allocation page, b1 from the View location.
  template<class ReadWord>
  static std::optional<Uploads> ReadUploads(uintptr_t context,ReadWord&& read) {
    const auto page=Word(read,context,0x8ef0).value_or(0);
    const auto view=Word(read,context,0x28b8).value_or(0);
    const auto b0=Word(read,context,0x1bd8).value_or(0);
    const auto b1=Word(read,context,0x1be0).value_or(0);
    const auto base=Word(read,page,0x50).value_or(0);
    const auto offset=Word(read,view,0x80);
    const auto globals=Word(read,page,0x20).value_or(0);
    const auto uniform=Word(read,view,0x48).value_or(0);
    const auto first=Word(read,globals,0x18).value_or(0);
    const auto second=Word(read,uniform,0x18).value_or(0);
    const auto loose=static_cast<uint32_t>(Word(read,context,0x8ee4).value_or(0));
    // Location capacity includes padding. Only the 2448-byte View is retained.
    const auto capacity=Word(read,view,0x98).value_or(0);
    if(loose<816||loose>4096||(capacity!=2560&&capacity!=4096)||
       (b0<b1?b1-b0<loose:b0-b1<capacity))return {};
    if(!first||!second||!base||b0<base||!b1||Word(read,view,0x78)!=b1||
       !offset||*offset>=b1||((base|b0|b1|*offset)&255)||b0==b1)return {};
    return Uploads{Upload{first,b0,b0-base},Upload{second,b1,*offset}};
  }

  // Cooked 3E42A7F7 has a single writable binding, u0.
  template<class ReadWord,class MatchesDigest>
  static bool StockProgram(uintptr_t context,const Bl3TaauGraphBoundary::Target& target,
      ReadWord&& read,MatchesDigest&& digest) {
    if(!target.native||!target.rhi_uav||Word(read,context,0x1ee8)!=target.rhi_uav)return false;
    const auto location=Word(read,target.rhi_uav,0x40).value_or(0);
    const auto resource=Word(read,location,0x10).value_or(0);
    if(Word(read,resource,0x18)!=target.native)return false;
    const auto pipeline=Word(read,context,0xcc0).value_or(0);
    const auto shader=Word(read,pipeline,0x18).value_or(0);
    const auto data=Word(read,shader,0x50).value_or(0);
    return data&&Word(read,shader,0x58)==9812&&
      digest(data,9812,"ac01b191ee14d15307942943c90cfe026747aaf102e31a59a2fb0f33b0adf9b5");
  }

  template<class ReadWord,class MatchesDigest>
  static bool StockKernel(uintptr_t context,const Bl3TaauGraphBoundary::Target& target,
      const std::array<uintptr_t,3>& inputs,ReadWord&& read,MatchesDigest&& digest) {
    for(auto input:inputs)if(!input||input==target.native)return false;
    return StockProgram(context,target,read,digest);
  }

  // The gate ends before later engine packets. Prove the temporal dispatch
  // is first now, then leave the successor open for the engine's own close.
  template<class ReadWord,class FindRecording>
  bool StartsWithTemporal(const Split& split,ReadWord&& read,FindRecording&& lookup) const {
    const auto c=split.context;
    return split.successor.Valid()&&split.prefix.command!=split.successor.command&&
      Word(read,c,0)==base_+Bl3D3D12DispatchBoundary::kContextTable&&
      Word(read,c,0x468)==split.successor_handle&&Byte(read,split.prefix_handle,0x50)==1&&
      Byte(read,split.successor_handle,0x50)==0&&
      Word(read,split.successor_handle,0x18)==c&&
      Word(read,split.successor_handle,0x28)==split.successor.command&&
      Word(read,c,0x2c44)==(uint64_t{1}<<32)&&Word(read,c,0x2c4c)==0&&Word(read,c,0x2c54)==0&&
      lookup(split.successor.command)==split.successor;
  }

  // Retained for the isolated-list regression fixture.
  template<class ReadWord,class FindRecording>
  bool Seal(Methods engine,const Split& split,ReadWord&& read,FindRecording&& lookup) const {
    const auto c=split.context;
    if(Word(read,c,0x468)!=split.successor_handle||Byte(read,split.prefix_handle,0x50)!=1||
       Word(read,c,0x2c44)!=(uint64_t{1}<<32)||Word(read,c,0x2c4c)!=0||Word(read,c,0x2c54)!=0)return false;
    const auto tail=Rotate(engine,c,split.successor,read,lookup);
    return tail&&tail->successor.command!=split.prefix.command&&tail->successor_handle!=split.prefix_handle;
  }

 private:
  explicit Bl3TaauEngineRotation(uintptr_t base) noexcept:base_(base){}

  // After closing, always reopen. The engine retains the allocator and the
  // pending handle until its own submit and retirement.
  template<class ReadWord,class FindRecording>
  std::optional<Split> Rotate(Methods engine,uintptr_t context,Recording prefix,ReadWord& read,
      FindRecording& recording_for) const {
    if(!engine.close_and_retain||!engine.reopen||!prefix.Valid())return {};
    if(Word(read,context,0)!=base_+Bl3D3D12DispatchBoundary::kContextTable||
       Byte(read,context,0x1a9)!=0)return {}; // Primary DIRECT context.
    const auto engine_device=Word(read,context,0x1b8).value_or(0);
    const auto contexts=Word(read,engine_device,0x5d8).value_or(0);
    const auto manager=Word(read,engine_device,0x30).value_or(0);
    const auto allocator=Word(read,context,0x470).value_or(0);
    const auto handle=Word(read,context,0x468).value_or(0);
    if(Word(read,contexts,0)!=context||Word(read,manager,0)!=base_+Bl3TaauEngineProfile::kSubmitTable||
       !allocator||CurrentList(read,handle,context,manager,allocator)!=prefix.command||
       recording_for(prefix.command)!=prefix)return {};

    const auto pending=Word(read,engine_device,0x20).value_or(0);
    const auto extent=Word(read,engine_device,0x28);
    if(!pending||!extent)return {};
    const auto count=static_cast<uint32_t>(*extent);
    const auto capacity=static_cast<uint32_t>(*extent>>32);
    if(count>=capacity||count>=64||capacity>static_cast<uint32_t>(INT32_MAX))return {};
    const auto slot=uintptr_t(count)*16;
    if(pending>std::numeric_limits<uintptr_t>::max()-slot-16)return {};
    for(uint32_t i=0;i<count;++i) {
      const auto entry=Word(read,pending,uintptr_t(i)*16+8);
      if(!entry||!*entry||*entry==handle)return {};
    }
    if(!Nonempty(read,context))return {}; // The engine recycles the empty-list case.

    engine.close_and_retain(context,engine_device+0x20);
    engine.reopen(context);

    if(Word(read,context,0x470)!=allocator||Word(read,engine_device,0x20)!=pending||
       Word(read,engine_device,0x28)!=*extent+1||Word(read,pending,slot+8)!=handle||
       Byte(read,handle,0x50)!=1)return {};
    const auto successor=Word(read,context,0x468).value_or(0);
    const auto list=CurrentList(read,successor,context,manager,allocator);
    if(!list||list==prefix.command)return {};
    const auto recording=recording_for(list);
    if(!recording.Valid()||recording.device!=prefix.device||recording.command!=list)return {};
    return Split{prefix,recording,context,handle,successor};
  }

  template<class ReadWord>
  static std::optional<uintptr_t> Word(ReadWord& read,uintptr_t pointer,uintptr_t offset) {
    if(!pointer||pointer>std::numeric_limits<uintptr_t>::max()-offset-sizeof(uintptr_t))return {};
    return read(pointer+offset);
  }

  template<class ReadWord>
  static std::optional<uint8_t> Byte(ReadWord& read,uintptr_t pointer,uintptr_t offset) {
    const auto word=Word(read,pointer,offset);
    if(!word)return {};
    return static_cast<uint8_t>(*word);
  }

  template<class ReadWord>
  static uintptr_t CurrentList(ReadWord& read,uintptr_t handle,uintptr_t context,uintptr_t manager,uintptr_t allocator) {
    if(Word(read,handle,0x10)!=manager||Word(read,handle,0x18)!=context||
       Word(read,handle,0x38)!=allocator||Byte(read,handle,0x50)!=0)return 0;
    return Word(read,handle,0x28).value_or(0);
  }

  template<class ReadWord>
  static bool Nonempty(ReadWord& read,uintptr_t context) {
    uint32_t commands=0;
    for(uintptr_t offset=0x2c44;offset<=0x2c54;offset+=8) {
      const auto pair=Word(read,context,offset);
      if(!pair)return false;
      commands+=static_cast<uint32_t>(*pair)+static_cast<uint32_t>(*pair>>32);
    }
    return commands!=0;
  }

  uintptr_t base_;
};

} // namespace bl3::ngx
