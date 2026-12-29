#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>
#include <utility>

namespace bl3::ngx {

// Shipping BL3 Win64 layout for the primary FD3D12CommandContext. The
// dispatcher tail-calls ID3D12GraphicsCommandList::Dispatch. The flush
// wrapper closes/submits the current list and opens another through the RHI.
// Matching this layout identifies a candidate seam, without invoking it.
struct Bl3D3D12DispatchBoundary {
  static constexpr uint32_t kImageSize=0x07258000,kImageTimestamp=0x66ac5cd4;
  static constexpr uint32_t kContextTable=0x04da6950;
  static constexpr uint32_t kDispatch=0x01a59a80,kFlush=0x01a5db30;
  static constexpr uint32_t kDispatchSlot=3,kFlushSlot=16;
  static constexpr uint32_t kListHandle=0x468,kNativeList=0x28;
  struct Signature {
    uint32_t rva;
    uint32_t size;
    std::string_view sha256;
  };
  static constexpr std::array kSignatures{
    Signature{kDispatch,0x1d0,"d1135d6a7f54f82ba878474723e6d8bb9d563850253cae51d6b93f466e54ad54"},
    Signature{kFlush,0x5f,"07d529d5fddde6fe222b7de6daf1a5f6691349ea1fa0bce9995a6dc6ba12d590"},
    Signature{0x01a55210,0x140,"a371a1970e0cbec5c3f1ebf71b136a208191c800aeec49d4fb50e57de0db6d9b"},
    Signature{0x01a58a90,0x156,"10880c70c3444f04adb34ed94e6cb0475c5f9a7008a6b9e202012c059362767a"},
    Signature{0x01a4b300,0x60,"a87e11c84dc7160ca367688aa0e0f5a033677568dd6e7729b5ad8fb47a067040"}
  };

  uintptr_t table=0,dispatch=0,flush=0;

  // The caller verifies and reads the PE mapping. ReadWord uses virtual
  // addresses as they appear in the loaded image (including relocation).
  template<class ReadWord,class MatchesDigest>
  static std::optional<Bl3D3D12DispatchBoundary> Resolve(uintptr_t base,uint32_t size,uint32_t timestamp,
      ReadWord&& read,MatchesDigest&& matches) {
    if(!base||size!=kImageSize||timestamp!=kImageTimestamp||base>std::numeric_limits<uintptr_t>::max()-size)
      return {};
    const Bl3D3D12DispatchBoundary layout{base+kContextTable,base+kDispatch,base+kFlush};
    if(read(layout.table+kDispatchSlot*8)!=layout.dispatch||read(layout.table+kFlushSlot*8)!=layout.flush)
      return {};
    for(const auto& signature:kSignatures)
      if(!matches(base+signature.rva,signature.size,signature.sha256))return {};
    return layout;
  }

  // A matching function or table alone is insufficient. Check that this
  // active primary context owns the exact native list from the callback.
  template<class ReadWord>
  uintptr_t CurrentList(uintptr_t context,ReadWord&& read)const {
    constexpr auto maximum=std::numeric_limits<uintptr_t>::max();
    if(!table||!context||context>maximum-kListHandle||read(context)!=table)return 0;
    const auto handle=read(context+kListHandle);
    if(!handle||!*handle||*handle>maximum-kNativeList)return 0;
    return read(*handle+kNativeList).value_or(0);
  }

  template<class ReadWord>
  bool OwnsCurrentList(uintptr_t context,uintptr_t native_list,ReadWord&& read)const {
    return native_list&&CurrentList(context,read)==native_list;
  }
};

class Bl3RhiDispatchScope {
 public:
  Bl3RhiDispatchScope(uintptr_t context,std::array<uint32_t,3> groups) noexcept
    :context_(context),groups_(groups),prior_(std::exchange(active_,this)){}
  ~Bl3RhiDispatchScope(){active_=prior_;}
  Bl3RhiDispatchScope(const Bl3RhiDispatchScope&)=delete;
  Bl3RhiDispatchScope& operator=(const Bl3RhiDispatchScope&)=delete;

  static uintptr_t Context(std::array<uint32_t,3> groups) noexcept {
    return active_&&active_->groups_==groups?active_->context_:0;
  }
  static bool Defer(std::array<uint32_t,3> groups) noexcept {
    if(!Context(groups)||active_->deferred_)return false;
    active_->deferred_=true;
    return true;
  }
  bool Deferred() const noexcept {return deferred_;}
  void BeginResume() noexcept {resuming_=true;}
  static bool Resuming(std::array<uint32_t,3> groups) noexcept {
    return Context(groups)&&active_->resuming_;
  }
 private:
  uintptr_t context_;
  std::array<uint32_t,3> groups_;
  Bl3RhiDispatchScope* prior_;
  bool deferred_=false,resuming_=false;
  static inline thread_local Bl3RhiDispatchScope* active_=nullptr;
};

// A title/loading screen can present without ever recording the target shader.
// Keep the test control available only while the exact full-output route is
// recurring on the current presentation. This is a UI gate, not submit proof.
class Bl3TaauRouteReadiness {
 public:
  void Present(uint64_t queue,uint64_t generation,std::array<uint32_t,2> extent) noexcept {
    if(queue!=queue_||generation!=generation_||extent!=extent_) {
      queue_=queue;generation_=generation;extent_=extent;
      recent_=0;
    } else {
      recent_=((recent_<<1)|unsigned(seen_))&15u;
    }
    seen_=false;
  }
  void Observe(std::array<uint32_t,3> groups) noexcept {
    if(queue_&&generation_&&extent_[0]&&extent_[1]&&groups[2]==1&&
       groups[0]==1+(extent_[0]-1)/8&&groups[1]==1+(extent_[1]-1)/8)seen_=true;
  }
  bool Ready() const noexcept {return (recent_&3u)!=0&&std::popcount(recent_)>=2;}
 private:
  uint64_t queue_=0,generation_=0;
  std::array<uint32_t,2> extent_{};
  unsigned recent_=0;
  bool seen_=false;
};

} // namespace bl3::ngx
