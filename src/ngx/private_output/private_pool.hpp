#pragma once
// Bounded ownership/lifetime contract for private textures, command allocators,
// command lists and fences. This core owns identities only; the native owner keeps
// the COM objects alive and may destroy/recycle them only when this contract says
// the slot is free. Borrowed game textures remain leased until fence retirement
// or permanent quarantine.
#include "capture_slot.hpp"
#include "texture_state.hpp"
#include <array>
#include <cstdint>
#include <optional>

namespace bl3::ngx::private_output {

struct OwnedObject {
  uint64_t native=0,generation=0;
  auto operator<=>(const OwnedObject&) const=default;
  bool Valid() const {return native&&generation;}
};
struct OwnedTextureSet {
  OwnedObject raw_color,raw_depth,raw_motion,raw_view,raw_pixel;
  OwnedObject converted_color,converted_depth,converted_motion,output;
  OwnedObject copy_allocator,copy_list,eval_allocator,eval_list,fence;
  bool Valid() const {
    const OwnedObject all[]={raw_color,raw_depth,raw_motion,raw_view,raw_pixel,
      converted_color,converted_depth,converted_motion,output,
      copy_allocator,copy_list,eval_allocator,eval_list,fence};
    for(const auto& v:all)if(!v.Valid())return false;
    for(size_t i=0;i<std::size(all);++i)for(size_t j=i+1;j<std::size(all);++j)
      if(all[i].native==all[j].native)return false;
    return true;
  }
};
enum class BorrowedKind : uint8_t {texture=0,buffer=1};
struct BorrowedResource {
  TextureIdentity resource;
  BorrowedKind kind=BorrowedKind::texture;
  uint32_t subresource=0;
  uint64_t offset=0,bytes=0;
  auto operator<=>(const BorrowedResource&) const=default;
  bool Valid() const {
    return resource.Valid() && (kind==BorrowedKind::texture ? (offset==0 && bytes==0) :
      (subresource==0 && bytes!=0 && offset<=UINT64_MAX-bytes));
  }
};

class PrivateSlotPool final {
 public:
  static constexpr size_t kMaxSlots=3,kBorrowedPerSlot=5;
  bool Add(const OwnedTextureSet& owned) {
    if(count_>=kMaxSlots || !owned.Valid())return false;
    for(size_t i=0;i<count_;++i)if(Overlaps(slots_[i].owned,owned))return false;
    slots_[count_].owned=owned;slots_[count_].configured=true;++count_;return true;
  }
  std::optional<size_t> Reserve(Recording copy,const Submission& producer,uint64_t view_generation,
                                const std::array<BorrowedResource,kBorrowedPerSlot>& borrowed) {
    for(const auto& b:borrowed)if(!b.Valid())return std::nullopt;
    for(size_t i=0;i<count_;++i) {
      auto& slot=slots_[i];
      if(!slot.configured || slot.flow.Phase()!=SlotPhase::free)continue;
      if(copy.command!=slot.owned.copy_list.native || copy.generation!=slot.owned.copy_list.generation)continue;
      if(!slot.flow.Reserve(copy,producer,view_generation))continue;
      slot.borrowed=borrowed;slot.borrowed_live=true;slot.eval_recording={};return i;
    }
    return std::nullopt;
  }
  bool CopiesSubmitted(size_t index,Recording copy,const Submission& receipt) {
    auto* slot=Slot(index);return slot&&slot->flow.CopiesSubmitted(copy,receipt);
  }
  bool CancelBeforeSubmit(size_t index,Recording copy) {
    auto* slot=Slot(index);if(!slot||!slot->borrowed_live||!slot->flow.CancelBeforeSubmit(copy))return false;
    slot->borrowed={};slot->borrowed_live=false;slot->eval_recording={};return true;
  }
  bool BeginEvaluation(size_t index,Recording evaluation,uint64_t view_generation) {
    auto* slot=Slot(index);if(!slot || slot->flow.Phase()!=SlotPhase::copy_submitted ||
      evaluation.command!=slot->owned.eval_list.native || evaluation.generation!=slot->owned.eval_list.generation ||
      !slot->flow.BeginEvaluation(evaluation,view_generation))return false;
    slot->eval_recording=evaluation;return true;
  }
  bool EvaluationSubmitted(size_t index,Recording evaluation,const Submission& receipt,uint64_t view_generation,
                           uint64_t fence_generation,uint64_t value) {
    auto* slot=Slot(index);if(!slot || evaluation!=slot->eval_recording ||
      fence_generation!=slot->owned.fence.generation)return false;
    return slot->flow.EvaluationSubmitted(evaluation,receipt,view_generation,slot->owned.fence.native,fence_generation,value);
  }
  bool Retire(size_t index,uint64_t fence_generation,uint64_t completed) {
    auto* slot=Slot(index);if(!slot || fence_generation!=slot->owned.fence.generation)return false;
    if(!slot->flow.Retire(slot->owned.fence.native,fence_generation,completed))return false;
    slot->borrowed={};slot->borrowed_live=false;slot->eval_recording={};
    // Native owner must advance allocator/list/fence generations before the next Reserve.
    return true;
  }
  bool ReconfigureFree(size_t index,const OwnedTextureSet& next) {
    auto* slot=Slot(index);if(!slot || slot->flow.Phase()!=SlotPhase::free || slot->borrowed_live || !next.Valid())return false;
    for(size_t i=0;i<count_;++i)if(i!=index&&Overlaps(slots_[i].owned,next))return false;
    slot->owned=next;slot->eval_recording={};return true;
  }
  void Quarantine(size_t index) {
    auto* slot=Slot(index);if(slot)slot->flow.Quarantine();
  }
  bool BorrowedInFlight(TextureIdentity resource,BorrowedKind kind,uint32_t subresource=0,uint64_t offset=0,uint64_t bytes=0) const {
    for(size_t i=0;i<count_;++i) {
      const auto& slot=slots_[i];if(!slot.borrowed_live)continue;
      for(const auto& b:slot.borrowed) {
        if(b.resource!=resource || b.kind!=kind)continue;
        if(kind==BorrowedKind::texture && b.subresource==subresource)return true;
        if(kind==BorrowedKind::buffer && RangeOverlap(b.offset,b.bytes,offset,bytes))return true;
      }
    }
    return false;
  }
  bool CanDestroyOwned(size_t index) const {
    const auto* slot=SlotConst(index);return slot&&slot->flow.Phase()==SlotPhase::free&&!slot->borrowed_live;
  }
  SlotPhase Phase(size_t index) const {
    const auto* slot=SlotConst(index);return slot?slot->flow.Phase():SlotPhase::quarantined;
  }
  size_t Size() const {return count_;}
 private:
  static bool RangeOverlap(uint64_t a,uint64_t as,uint64_t b,uint64_t bs) {
    if(!as || !bs || a>UINT64_MAX-as || b>UINT64_MAX-bs)return false;
    return a<b+bs && b<a+as;
  }
  struct SlotState {
    OwnedTextureSet owned;
    CaptureSlot flow;
    std::array<BorrowedResource,kBorrowedPerSlot> borrowed{};
    Recording eval_recording{};
    bool configured=false,borrowed_live=false;
  };
  static bool Overlaps(const OwnedTextureSet& a,const OwnedTextureSet& b) {
    const OwnedObject av[]={a.raw_color,a.raw_depth,a.raw_motion,a.raw_view,a.raw_pixel,
      a.converted_color,a.converted_depth,a.converted_motion,a.output,
      a.copy_allocator,a.copy_list,a.eval_allocator,a.eval_list,a.fence};
    const OwnedObject bv[]={b.raw_color,b.raw_depth,b.raw_motion,b.raw_view,b.raw_pixel,
      b.converted_color,b.converted_depth,b.converted_motion,b.output,
      b.copy_allocator,b.copy_list,b.eval_allocator,b.eval_list,b.fence};
    for(const auto& x:av)for(const auto& y:bv)if(x.native&&x.native==y.native)return true;
    return false;
  }
  SlotState* Slot(size_t index){return index<count_?&slots_[index]:nullptr;}
  const SlotState* SlotConst(size_t index) const {return index<count_?&slots_[index]:nullptr;}
  std::array<SlotState,kMaxSlots> slots_{};
  size_t count_=0;
};

} // namespace bl3::ngx::private_output
