#pragma once
// Bounded private-output ownership orchestration. This layer owns lifecycle
// decisions, not D3D12 calls: a native backend creates/releases COM-backed slot
// objects and retains borrowed game resources. Destructor-side cleanup is
// deliberately absent; Close is allowed only when every slot is GPU-retired.
#include "private_pool.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>

namespace bl3::ngx::private_output {

struct PrivateOwnerConfig {
  uint32_t allocation_width=0,allocation_height=0;
  uint32_t active_width=0,active_height=0;
  uint32_t output_width=0,output_height=0;
  bool Valid() const {
    return allocation_width&&allocation_height&&active_width&&active_height&&output_width&&output_height&&
      active_width<=allocation_width&&active_height<=allocation_height&&
      active_width<=output_width&&active_height<=output_height;
  }
};

struct PrivateOwnerBackend {
  virtual ~PrivateOwnerBackend()=default;
  // On failure, 'out' may be partially populated. DestroyOwnedSet must therefore
  // tolerate zero/partial fields and release every object that was created.
  virtual bool CreateOwnedSet(uint64_t device,const PrivateOwnerConfig&,size_t slot,OwnedTextureSet& out) noexcept=0;
  virtual void DestroyOwnedSet(uint64_t device,OwnedTextureSet& owned) noexcept=0;
  // Called only after fence retirement. It may Reset native allocators/lists and
  // advance logical generations while retaining texture/fence objects.
  virtual bool RecycleOwnedSet(uint64_t device,const OwnedTextureSet& current,OwnedTextureSet& next) noexcept=0;
  virtual bool RetainBorrowed(const BorrowedResource&) noexcept=0;
  virtual void ReleaseBorrowed(const BorrowedResource&) noexcept=0;
};

class PrivateOwner final {
 public:
  static constexpr size_t kSlots=PrivateSlotPool::kMaxSlots;
  explicit PrivateOwner(PrivateOwnerBackend& backend):backend_(backend){}
  PrivateOwner(const PrivateOwner&)=delete;PrivateOwner& operator=(const PrivateOwner&)=delete;
  ~PrivateOwner()=default; // no unsynchronized native cleanup

  bool Open(uint64_t device,uint64_t queue,uint64_t queue_generation,const PrivateOwnerConfig& config) {
    if(open_||quarantined_||!device||!queue||!queue_generation||!config.Valid())return false;
    device_=device;queue_=queue;queue_generation_=queue_generation;config_=config;
    for(size_t i=0;i<kSlots;++i) {
      OwnedTextureSet created{};
      if(!backend_.CreateOwnedSet(device_,config_,i,created)||!created.Valid()||!pool_.Add(created)) {
        backend_.DestroyOwnedSet(device_,created);
        for(size_t j=0;j<i;++j)backend_.DestroyOwnedSet(device_,owned_[j]);
        owned_={};device_=queue_=queue_generation_=0;config_={};quarantined_=true;return false;
      }
      owned_[i]=created;
    }
    open_=true;return true;
  }

  struct Lease {
    size_t slot=kSlots;
    uint64_t generation=0;
    Recording copy_recording{};
    Submission producer{};
    const OwnedTextureSet* owned=nullptr;
    explicit operator bool() const {return slot<kSlots&&generation&&copy_recording.Valid()&&producer.Valid()&&owned;}
  };

  Lease Reserve(const Submission& producer,uint64_t view_generation,
                const std::array<BorrowedResource,PrivateSlotPool::kBorrowedPerSlot>& borrowed) {
    if(!Ready()||!producer.Valid()||producer.queue!=queue_||producer.queue_generation!=queue_generation_||!view_generation)return {};
    size_t retained=0;
    for(;retained<borrowed.size();++retained) {
      if(!borrowed[retained].Valid()||!backend_.RetainBorrowed(borrowed[retained])) {
        while(retained)backend_.ReleaseBorrowed(borrowed[--retained]);
        return {};
      }
    }
    std::optional<size_t> slot;
    // Each slot carries its own copy-list identity. Try each free candidate by
    // presenting exactly that identity to the pool; stale generations cannot fit.
    for(size_t i=0;i<kSlots&&!slot;++i) {
      if(!owned_[i].copy_list.Valid())continue;
      slot=pool_.Reserve({owned_[i].copy_list.native,owned_[i].copy_list.generation},producer,view_generation,borrowed);
      if(slot&&*slot!=i){QuarantineInternal(*slot);slot.reset();break;}
    }
    if(!slot) {
      for(const auto& b:borrowed)backend_.ReleaseBorrowed(b);
      return {};
    }
    const size_t i=*slot;
    borrowed_[i]=borrowed;borrowed_retained_[i]=true;
    if(lease_generation_[i]==std::numeric_limits<uint64_t>::max()) {
      QuarantineInternal(i);return {};
    }
    ++lease_generation_[i];
    return {i,lease_generation_[i],{owned_[i].copy_list.native,owned_[i].copy_list.generation},producer,&owned_[i]};
  }

  bool CopiesSubmitted(const Lease& lease,const Submission& receipt) {
    return Matches(lease)&&pool_.CopiesSubmitted(lease.slot,lease.copy_recording,receipt);
  }
  bool CancelBeforeSubmit(const Lease& lease) {
    if(!Matches(lease)||!pool_.CancelBeforeSubmit(lease.slot,lease.copy_recording))return false;
    ReleaseSlotBorrowed(lease.slot);return true;
  }
  bool BeginEvaluation(const Lease& lease,uint64_t view_generation) {
    if(!Matches(lease))return false;
    return pool_.BeginEvaluation(lease.slot,{owned_[lease.slot].eval_list.native,owned_[lease.slot].eval_list.generation},view_generation);
  }
  bool EvaluationSubmitted(const Lease& lease,const Submission& receipt,uint64_t view_generation,uint64_t fence_value) {
    if(!Matches(lease)||!fence_value||fence_value==std::numeric_limits<uint64_t>::max())return false;
    const auto& owned=owned_[lease.slot];
    return pool_.EvaluationSubmitted(lease.slot,{owned.eval_list.native,owned.eval_list.generation},receipt,
      view_generation,owned.fence.generation,fence_value);
  }
  bool RetireAndRecycle(const Lease& lease,uint64_t completed_value) {
    if(!Matches(lease))return false;
    const size_t i=lease.slot;const auto current=owned_[i];
    if(!pool_.Retire(i,current.fence.generation,completed_value))return false;
    ReleaseSlotBorrowed(i);
    OwnedTextureSet next{};
    if(!backend_.RecycleOwnedSet(device_,current,next)||!next.Valid()||!pool_.ReconfigureFree(i,next)) {
      // The GPU work is retired, but native reuse state is uncertain. Preserve all
      // existing owned objects; do not destroy/recycle this owner further.
      if(next.Valid())backend_.DestroyOwnedSet(device_,next);
      QuarantineInternal(i);return false;
    }
    owned_[i]=next;return true;
  }
  void Quarantine(const Lease& lease) {if(Matches(lease))QuarantineInternal(lease.slot);}

  bool Close() {
    if(!open_||quarantined_)return false;
    for(size_t i=0;i<kSlots;++i)if(!pool_.CanDestroyOwned(i)||borrowed_retained_[i])return false;
    for(size_t i=0;i<kSlots;++i)backend_.DestroyOwnedSet(device_,owned_[i]);
    owned_={};open_=false;device_=queue_=queue_generation_=0;config_={};return true;
  }
  const OwnedTextureSet* Resolve(const Lease& lease) const {
    return Matches(lease)?&owned_[lease.slot]:nullptr;
  }
  bool LeaseRetains(const Lease& lease,const BorrowedResource& resource) const {
    if(!Matches(lease)||!resource.Valid()||!borrowed_retained_[lease.slot])return false;
    for(const auto& held:borrowed_[lease.slot])if(held==resource)return true;
    return false;
  }
  bool Ready() const {return open_&&!quarantined_;}
  bool Quarantined() const {return quarantined_;}
  uint64_t Device() const {return device_;}
  uint64_t Queue() const {return queue_;}
  uint64_t QueueGeneration() const {return queue_generation_;}
  const PrivateOwnerConfig& Config() const {return config_;}
  SlotPhase Phase(size_t slot) const {return pool_.Phase(slot);}
 private:
  bool Matches(const Lease& lease) const {
    return Ready()&&lease.slot<kSlots&&lease.generation&&lease_generation_[lease.slot]==lease.generation&&
      lease.producer.Valid()&&lease.producer.queue==queue_&&lease.producer.queue_generation==queue_generation_&&
      lease.owned==&owned_[lease.slot]&&lease.copy_recording.command==owned_[lease.slot].copy_list.native&&
      lease.copy_recording.generation==owned_[lease.slot].copy_list.generation;
  }
  void ReleaseSlotBorrowed(size_t i) {
    if(i>=kSlots||!borrowed_retained_[i])return;
    for(const auto& b:borrowed_[i])backend_.ReleaseBorrowed(b);
    borrowed_[i]={};borrowed_retained_[i]=false;
  }
  void QuarantineInternal(size_t i) {
    if(i<kSlots)pool_.Quarantine(i);
    quarantined_=true;
    // Intentionally retain borrowed and owned resources for process lifetime.
  }
  PrivateOwnerBackend& backend_;PrivateSlotPool pool_;
  std::array<OwnedTextureSet,kSlots> owned_{};
  std::array<std::array<BorrowedResource,PrivateSlotPool::kBorrowedPerSlot>,kSlots> borrowed_{};
  std::array<bool,kSlots> borrowed_retained_{};
  std::array<uint64_t,kSlots> lease_generation_{};
  PrivateOwnerConfig config_{};uint64_t device_=0,queue_=0,queue_generation_=0;
  bool open_=false,quarantined_=false;
};

} // namespace bl3::ngx::private_output
