#pragma once

#include "bl3_taau_graph_boundary.hpp"

namespace bl3::ngx {

// Image-only admission for the engine integration. It does not read live
// objects, install hooks, grant texture-state proof, or authorize a submit.
class Bl3TaauEngineProfile final {
 public:
  static constexpr uint32_t kSubmitTable=0x04daa740,kSubmit=0x01a71080;
  static constexpr uint32_t kBuildPendingBarriers=0x01a73860;
  static constexpr uint32_t kBuildPendingReturn=0x01a718e1;
  static constexpr std::array<uint32_t,3> kSubmitReturns{0x01a71a2f,0x01a71bb8,0x01a71ccd};
  using Signature=Bl3D3D12DispatchBoundary::Signature;
  static constexpr std::array kSignatures{
    Signature{0x1a5a070,0x173,"a66056d868f2ebbded9dd3ce994a5c0e2f22b22a9684f6938ee01fdc5b38ec77"},
    Signature{0x1a61ef4,0x2b,"f20641fdc4a14c18dbf9922802ef2e939a31553c74ffc710a76324f350e804a4"},
    Signature{0x1a5ff30,0x17a,"9e559c5f44e486a096d14d557af09583569920f5938ac7b4bd38c781d26b69e0"},
    Signature{Bl3TaauGraphBoundary::kProcess,0x50,"e84616a038a497fae6f054adbf441f3869166a0ca1051f0718cd372e656ede90"},
    Signature{0x01c8c853,0xe8,"ccde7037a8f6d061b259e0b1bcebecb74d7f0f3548356ca7bff518a34ff2ff21"},
    Signature{Bl3TaauGraphBoundary::kDispatchPacketThunk,5,"b2ef3f039b0f6010b0045e3234939ee29e0ec359101bd6248775dd1407d6cb12"},
    Signature{0x01ec26c0,0x1a,"1e4df10b09cb570f4469b81e3fcb5dd6684d0ab359daad2f9e98fb9a24088677"},
    Signature{0x01ec4876,5,"43effd36b4b39b1981f3934023fc2074811ab667bc4d3e524e01dbe0f689ae91"},
    Bl3D3D12DispatchBoundary::kSignatures[0],
    Signature{kSubmit,0x400,"bfb01078c5034ccc9ddfe4f3ee4662df64b7aab68dd966b8fa3ffafa00f1c42f"},
    Signature{0x01a71480,0x400,"6387bb1e5655425530cb7e31a39f9bd47d1cdeee568ec5c1341a75b1c639eac3"},
    Signature{0x01a71880,0x400,"afe1756133502dd2cbad6dc24c3f9b0bd622666018fbcb2010402151ae90fd57"},
    Signature{0x01a71c80,0x184,"76e86ff76008adafc1a35fec139b13b87e8f2f9a58bd607ff20d03b72160550e"},
    Signature{kBuildPendingBarriers,0x2a0,"6bdebf35d3cecaaacb89dd0b8eb68d22422e106c2b9246313be960ca437dea3c"},
    Signature{0x01a4baac,0x46,"cd89e1f0f9ea6ae4c60e118281e7cbb35172412fb6a479b7a29522c602198e6c"},
    Signature{0x01a73a74,0x49,"b705d36bde63d1528498d9c1bc13575119428eafa8c284650685fbc52ed211e9"},
  };

  struct ListStamp {
    uintptr_t handle,native;
    uint64_t submission_generation;
    bool operator==(const ListStamp&) const=default;
  };

  template<class ReadWord,class MatchesDigest>
  static std::optional<Bl3TaauEngineProfile> Resolve(uintptr_t base,uint32_t size,uint32_t timestamp,
      ReadWord&& read,MatchesDigest&& matches) {
    using Rhi=Bl3D3D12DispatchBoundary;
    using Graph=Bl3TaauGraphBoundary;
    if(!base||size!=Rhi::kImageSize||timestamp!=Rhi::kImageTimestamp||
       base>std::numeric_limits<uintptr_t>::max()-size)return {};
    if(read(base+Graph::kPassTable+5*8)!=base+Graph::kProcess||
       read(base+Graph::kDispatchPacketTable)!=base+Graph::kDispatchPacketThunk||
       read(base+Rhi::kContextTable+Rhi::kDispatchSlot*8)!=base+Rhi::kDispatch||
       read(base+kSubmitTable+8)!=base+kSubmit)return {};
    for(const auto& site:kSignatures)
      if(!matches(base+site.rva,site.size,site.sha256))return {};
    return Bl3TaauEngineProfile{base};
  }

  // 01a61efa uses state-cache +780/+7c0, relative to context +4e0.
  // An RTV stores its location at +28, unlike an SRV (+40).
  template<class Read>
  static uintptr_t DrawTarget(uintptr_t context,Read&& read) {
    if(static_cast<uint32_t>(Field(read,context,0xca0).value_or(0))!=1)return 0;
    const auto rtv=Field(read,context,0xc60).value_or(0);
    const auto location=Field(read,rtv,0x28).value_or(0);
    const auto object=Field(read,location,0x10).value_or(0);
    return Field(read,object,0x18).value_or(0);
  }

  bool IsEngineSubmitReturn(uintptr_t address) const noexcept {
    for(const auto site:kSubmitReturns)if(address==base_+site)return true;
    return false;
  }

  bool IsPendingBuilderReturn(uintptr_t address) const noexcept {return address==base_+kBuildPendingReturn;}
  bool IsGeneratedBarriersReturn(uintptr_t address) const noexcept {
    return address==base_+0x01a73a9b||address==base_+0x01a73abd;
  }

  template<class ReadWord>
  uintptr_t DirectQueue(uintptr_t manager,ReadWord&& read) const {
    if(Field(read,manager,0)!=base_+kSubmitTable)return 0;
    const auto type=Field(read,manager,0xe0);
    if(!type||static_cast<uint32_t>(*type)!=0)return 0;
    return Field(read,manager,0x18).value_or(0);
  }

  template<class ReadWord>
  std::optional<uint64_t> SubmitSerial(uintptr_t manager,ReadWord&& read) const {
    if(!DirectQueue(manager,read))return {};
    const auto fence_owner=Field(read,manager,0xd8).value_or(0);
    return Field(read,fence_owner,0x30);
  }

  // The caller already owns this nonempty handle through the context or the
  // manager's retained array. +0x40 advances when BL3 submits the handle.
  // An empty pool recycle alone does not establish a fresh recording.
  template<class ReadWord>
  std::optional<ListStamp> ReadListStamp(uintptr_t manager,uintptr_t handle,ReadWord&& read) const {
    if(!manager||Field(read,handle,0x10)!=manager)return {};
    const auto native=Field(read,handle,0x28).value_or(0);
    const auto generation=Field(read,handle,0x40).value_or(0);
    if(!native||!generation||generation==std::numeric_limits<uint64_t>::max())return {};
    return ListStamp{handle,native,generation};
  }

  template<class ReadWord>
  std::optional<ListStamp> ReadPendingEntry(uintptr_t manager,uintptr_t entry,ReadWord&& read) const {
    if(Field(read,entry,0)!=base_+0x04da6378)return {};
    return ReadListStamp(manager,Field(read,entry,8).value_or(0),read);
  }

  template<class ReadWord>
  std::optional<bool> PendingMembership(uintptr_t manager,uintptr_t array,const ListStamp& expected,ReadWord&& read,bool* suffix=nullptr) const {
    const auto data=Field(read,array,0).value_or(0);
    const auto size=Field(read,array,8).value_or(0);
    const auto count=static_cast<uint32_t>(size);
    const auto capacity=static_cast<uint32_t>(size>>32);
    if(!data||!count||count>capacity||count>64||
       data>std::numeric_limits<uintptr_t>::max()-uintptr_t(count)*16)return {};
    unsigned matches=0;
    for(uint32_t i=0;i<count;++i) {
      const auto entry=ReadPendingEntry(manager,data+uintptr_t(i)*16,read);
      if(!entry)return {};
      if(entry->native==expected.native) {
        if(*entry!=expected)return {};
        if(suffix)*suffix=i+1<count;
        ++matches;
      }
    }
    if(matches>1)return {};
    return matches==1;
  }

  template<class ReadWord>
  bool HasPendingStamp(uintptr_t manager,uintptr_t array,const ListStamp& expected,ReadWord&& read) const {
    return PendingMembership(manager,array,expected,read).value_or(false);
  }

  // Snapshot the original handles up to the split. Generated lists are
  // appended to this sequence only by the authenticated pending builder.
  class OrderedPrefix {
   public:
    template<class Read>
    bool Capture(const Bl3TaauEngineProfile& profile,uintptr_t manager,uintptr_t array,
        ListStamp prefix,ListStamp successor,uintptr_t motion,Read&& read,
        std::optional<ListStamp> local_motion={},std::optional<ListStamp> color_writer={},uintptr_t color=0,
        std::optional<ListStamp> velocity_writer={}) {
      *this={};
      const auto data=Field(read,array,0).value_or(0);
      const auto extent=Field(read,array,8).value_or(0);
      const auto count=static_cast<uint32_t>(extent);
      if(!data||!motion||count<2||count>original_.size()||count>(extent>>32)||
         data>UINTPTR_MAX-count*16||prefix.native==successor.native)return false;
      for(uint32_t i=0;i<count;++i) {
        const auto stamp=profile.ReadPendingEntry(manager,data+i*16,read);
        if(!stamp)return false;
        for(uint32_t j=0;j<i;++j)if(original_[j].native==stamp->native)return false;
        original_[i]=*stamp;
        if(*stamp==successor) {
          if(!i||original_[i-1]!=prefix)return false;
          end_=i+1;
        }
      }
      if(!end_||bool(color_writer)!=bool(color))return false;
      // BL3 may rotate the command list between the velocity baseline and
      // its correction. Require consecutive original entries in this batch.
      if(velocity_writer) {
        if(!local_motion)return false;
        size_t i=1;
        while(i+1<end_&&original_[i]!=*local_motion)++i;
        if(i+1>=end_||original_[i-1]!=*velocity_writer)return false;
      }
      local_=local_motion;
      // The manager can retain the writer in an earlier sibling of the
      // same batch. Check every intervening list after each actual writer.
      const auto clean_after=[&](std::optional<ListStamp> writer,uintptr_t object) {
        size_t start=0;
        if(writer) {
          while(start+1<end_&&original_[start]!=*writer)++start;
          if(start+1>=end_)return false;
          ++start;
        }
        for(size_t i=start;i+1<end_;++i) {
          const auto pending=Bl3TaauGraphBoundary::ReadDeferredBarriers(original_[i].handle,read);
          if(!pending)return false;
          for(uint32_t j=0;j<pending->count;++j) {
            const auto used=Field(read,pending->entries,j*sizeof(Bl3TaauGraphBoundary::DeferredBarrier));
            if(!used||!*used||*used==object)return false;
          }
        }
        return true;
      };
      if(!clean_after(local_motion,motion)||(color_writer&&!clean_after(color_writer,color)))return false;
      valid_=true;
      return true;
    }

    // A prior manager batch can end with siblings after motion correction.
    // Prove the entire batch, including generated lists. Match resource
    // identity by native pointer so aliases cannot evade the deferred check.
    template<class Read>
    bool CaptureSuffix(const Bl3TaauEngineProfile& profile,uintptr_t manager,uintptr_t array,
        ListStamp writer,uintptr_t native_motion,Read&& read) {
      *this={};
      const auto data=Field(read,array,0).value_or(0);
      const auto shape=Field(read,array,8).value_or(0);
      const auto n=static_cast<uint32_t>(shape);
      if(!native_motion||!data||n<2||n>original_.size()||n>(shape>>32)||data>UINTPTR_MAX-n*16)return false;
      bool found=false;
      for(uint32_t i=0;i<n;++i) {
        const auto item=profile.ReadPendingEntry(manager,data+16*i,read);
        if(!item)return false;
        for(uint32_t j=0;j<i;++j)if(original_[j].native==item->native)return false;
        original_[i]=*item;
        if(*item==writer) {
          if(i+1==n)return false;
          found=true;
        } else if(found) {
          const auto batch=Bl3TaauGraphBoundary::ReadDeferredBarriers(item->handle,read);
          if(!batch)return false;
          for(uint32_t k=0;k<batch->count;++k) {
            const auto obj=Field(read,batch->entries,k*sizeof(Bl3TaauGraphBoundary::DeferredBarrier)).value_or(0);
            const auto resource=Field(read,obj,Bl3TaauGraphBoundary::kNativeResource).value_or(0);
            if(!resource||resource==native_motion)return false;
          }
        }
      }
      if(!found)return false;
      end_=n;
      valid_=true;
      return true;
    }

    template<class Read,class NativeAt>
    bool CompleteSuffix(const Bl3TaauEngineProfile& profile,uintptr_t manager,size_t count,
        Read&& read,NativeAt&& native_at) const {
      return count==size_&&Matches(profile,manager,count,read,native_at);
    }

    void Built(std::optional<ListStamp> original,std::optional<ListStamp> generated,bool emitted) noexcept {
      if(!valid_||built_==end_)return;
      if(original!=original_[built_]||emitted!=generated.has_value()) {
        valid_=false;
        return;
      }
      if(generated)expected_[size_++]=*generated;
      expected_[size_++]=*original;
      ++built_;
    }

    template<class Read,class NativeAt>
    bool Matches(const Bl3TaauEngineProfile& profile,uintptr_t manager,size_t count,
        Read&& read,NativeAt&& native_at) const {
      if(!valid_||built_!=end_||size_>count||count>256)return false;
      for(size_t i=0;i<size_;++i) {
        const auto& stamp=expected_[i];
        if(native_at(i)!=stamp.native||profile.ReadListStamp(manager,stamp.handle,read)!=stamp)return false;
        for(size_t j=i+1;j<count;++j)if(native_at(j)==stamp.native)return false;
      }
      return true;
    }

    // Specialized for the live, isolated stock packet. Older recordings
    // are covered by Capture and Built, the suffix is never reordered.
    struct MotionTail { uintptr_t queue; uint64_t serial; ListStamp writer; };
    template<class Read,class NativeAt>
    std::optional<size_t> FirstExecute(const Bl3TaauEngineProfile& profile,uintptr_t caller,uintptr_t manager,
        uintptr_t queue,MotionTail tail,ListStamp prefix,ListStamp barriers,ListStamp stock,
        size_t count,Read&& read,NativeAt&& native_at) {
      if(std::exchange(consumed_,true)||!profile.IsEngineSubmitReturn(caller)||!queue||
         profile.DirectQueue(manager,read)!=queue||!tail.writer.native||!tail.writer.submission_generation||
         size_<3||expected_[size_-3]!=prefix||expected_[size_-2]!=barriers||expected_[size_-1]!=stock||
         !Matches(profile,manager,count,read,native_at))return {};
      if(local_) {
        if(tail.writer!=*local_||tail.queue||tail.serial)return {};
      } else {
        if(queue!=tail.queue||!tail.serial||tail.serial==UINT64_MAX||
           profile.SubmitSerial(manager,read)!=tail.serial+1)return {};
        for(size_t i=0;i<count;++i)if(native_at(i)==tail.writer.native)return {};
      }
      return size_-1;
    }

   private:
    bool consumed_=false;
    std::optional<ListStamp> local_;
    std::array<ListStamp,64> original_{};
    std::array<ListStamp,128> expected_{};
    size_t end_=0,built_=0,size_=0;
    bool valid_=false;
  };

 private:
  template<class ReadWord>
  static std::optional<uintptr_t> Field(ReadWord& read,uintptr_t pointer,uintptr_t offset) {
    if(!pointer||pointer>std::numeric_limits<uintptr_t>::max()-offset-sizeof(uintptr_t))return {};
    return read(pointer+offset);
  }

  explicit Bl3TaauEngineProfile(uintptr_t base) noexcept:base_(base){}
  uintptr_t base_;
};

} // namespace bl3::ngx
