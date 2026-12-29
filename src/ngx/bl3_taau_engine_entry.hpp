#pragma once

#include "bl3_taau_engine_rotation.hpp"
#include "private_output/native_compute_taau_contract.hpp"

namespace bl3::ngx {

// Snapshot while the engine still owns the original incoming resource states.
// The caller supplies the exact decoded TAAU bindings and list generation.
class Bl3TaauEngineEntry final {
 public:
  using Recording=private_output::TextureRecording;
  using Identity=private_output::TextureIdentity;
  using Transition=private_output::LegacyTextureTransition;

  struct Input {
    uintptr_t engine_resource=0;
    Identity identity;
  };
  using Inputs=std::array<Input,3>; // Native t2 (color), t0 (depth), t3 (motion).
  using SubmitScope=private_output::TextureSubmitScope;
  struct BoundSrv {uintptr_t engine_resource,native,descriptor;};
  using BoundSrvs=std::array<BoundSrv,3>;

  struct HistoryLink {
    uint64_t serial=0;
    uintptr_t view=0,previous=0,output=0;
    unsigned index=0;
    unsigned sample=0; // Timing cohort follows this packet through fence retirement.
    bool Continues(const HistoryLink& prior,bool selected)const noexcept {
      return selected&&serial&&serial==prior.serial+1&&view&&view==prior.view&&
        previous&&previous==prior.output&&output&&output!=previous&&index&&index==prior.index+1;
    }
  };

  struct OutputTransition {
    uint32_t subresource,before;
    // A prior post/history reader can leave this FP16 target in SRV state.
    // Require the one exact generated transition in that case.
    bool SupportsReplacement()const noexcept {
      return before==8||before==0x40||before==0x80||before==0xc0;
    }
    bool Matches(uint32_t count,uint32_t sub,uint32_t from,uint32_t to,uint32_t flags)const noexcept {
      constexpr uint32_t uav=8;
      if(before==uav)return count==0;
      return count==1&&sub==subresource&&from==before&&to==uav&&!flags;
    }
  };

  template<class ReadWord>
  static std::optional<OutputTransition> CaptureOutput(uintptr_t handle,uintptr_t object,
      uintptr_t native,ReadWord&& read) {
    if(!object||!native||ReadAt(read,object,Bl3TaauGraphBoundary::kNativeResource)!=native)return {};
    const auto pending=Bl3TaauGraphBoundary::ReadDeferredBarriers(handle,read);
    if(!pending)return {};
    std::optional<OutputTransition> result;
    for(uint32_t i=0;i<pending->count;++i) {
      const auto offset=i*sizeof(Bl3TaauGraphBoundary::DeferredBarrier);
      const auto resource=ReadAt(read,pending->entries,offset);
      if(!resource||!*resource)return {};
      if(*resource!=object)continue;
      const auto pair=ReadAt(read,pending->entries,offset+sizeof(uintptr_t));
      if(result||!pair||static_cast<uint32_t>(*pair)!=8)return {};
      const auto sub=static_cast<uint32_t>(*pair>>32);
      if(sub&&sub!=private_output::kLegacyAllSubresources)return {};
      const auto prior=IncomingState(read,object,sub);
      if(!prior)return {};
      result=OutputTransition{sub,*prior};
    }
    return result;
  }

  bool MatchesGeneratedInputs(std::span<const Transition> transitions) const noexcept {
    using namespace private_output;
    for(const auto& expected:required_) {
      size_t matches=0;
      for(const auto& barrier:transitions) {
        if(barrier.resource.native!=expected.resource.native||
           (barrier.subresource!=0&&barrier.subresource!=kLegacyAllSubresources))continue;
        if(barrier.resource!=expected.resource||barrier.subresource!=expected.subresource||
           barrier.before!=expected.before||barrier.after!=expected.after||barrier.flags)return false;
        ++matches;
      }
      // 01a73932 skips emission when BL3 already owns the requested state.
      const size_t emissions=expected.before==expected.after?0:1;
      if(matches!=emissions)return false;
    }
    return true;
  }

  // The RHI owner calls this after the stock packet on the same recording,
  // when its uniform dependencies have been resolved into renderer SRVs.
  template<class ReadWord>
  static std::optional<BoundSrvs> ReadEngineSrvs(uintptr_t context,uintptr_t handle,uintptr_t list,ReadWord&& read) {
    using Rhi=Bl3D3D12DispatchBoundary;
    if(!handle||!list||ReadAt(read,context,Rhi::kListHandle)!=handle||ReadAt(read,handle,Rhi::kNativeList)!=list)return {};
    constexpr std::array registers{2u,0u,3u};
    BoundSrvs result{};
    for(size_t i=0;i<registers.size();++i) {
      const auto srv=ReadAt(read,context,0x1700+registers[i]*8).value_or(0);
      const auto descriptor=ReadAt(read,srv,0x28).value_or(0);
      const auto location=ReadAt(read,srv,0x40).value_or(0);
      const auto resource=ReadAt(read,location,0x10).value_or(0);
      const auto native=ReadAt(read,resource,Bl3TaauGraphBoundary::kNativeResource).value_or(0);
      if(!descriptor||!native)return {};
      for(size_t j=0;j<i;++j)if(result[j].native==native)return {};
      result[i]={resource,native,descriptor};
    }
    return result;
  }

  // Read immediately after the authenticated packet returns on its reopened
  // list. The stock dispatcher may still resolve uniform textures during the
  // call. The owner resolves the descriptor and exact native generation.
  template<class ReadWord,class FindIdentity>
  static std::optional<Inputs> ReadBoundInputs(const Bl3TaauEngineRotation::Split& split,
      ReadWord&& read,FindIdentity&& identity_for) {
    if(!split.successor.Valid())return {};
    const auto bound=ReadEngineSrvs(split.context,split.successor_handle,split.successor.command,read);
    if(!bound)return {};
    Inputs inputs{};
    for(size_t i=0;i<inputs.size();++i) {
      const auto& srv=(*bound)[i];
      const auto identity=identity_for(srv.native,srv.descriptor);
      if(!identity.Valid()||identity.native!=srv.native)return {};
      inputs[i]={srv.engine_resource,identity};
    }
    return inputs;
  }

  class PriorMotion final {
   public:
    // The caller supplies complete original batch coverage, the last write to
    // the selected current-frame motion texture in the writer recording, and
    // independent proof that the following recordings do not write it.
    static std::optional<PriorMotion> Capture(const Bl3TaauEngineProfile& profile,uintptr_t caller,
        SubmitScope scope,Identity resource,Recording writer,std::span<const Recording> batch,
        std::span<const Recording> read_only) noexcept {
      if(!scope.Valid()||!resource.Valid()||!writer.Valid()||!profile.IsEngineSubmitReturn(caller))return {};
      const auto producer=std::find(batch.begin(),batch.end(),writer);
      if(producer==batch.end()||Duplicate(batch,writer))return {};
      for(const auto list:batch)if(!list.Valid()||list.device!=writer.device)return {};
      for(auto list=producer+1;list!=batch.end();++list)
        if(!ProvenReadOnly(read_only,*list)||Duplicate(batch,*list))return {};
      return PriorMotion(resource,writer,scope);
    }

   private:
    friend class Bl3TaauEngineEntry;
    PriorMotion(Identity resource,Recording writer,SubmitScope scope) noexcept
      :resource_(resource),writer_(writer),scope_(scope){}
    Identity resource_;
    Recording writer_;
    SubmitScope scope_;
  };

  template<class ReadWord>
  static std::optional<Bl3TaauEngineEntry> Capture(uintptr_t handle,Recording source,
      const Inputs& inputs,ReadWord&& read) {
    using namespace private_output;
    if(!source.Valid()||ReadAt(read,handle,Bl3D3D12DispatchBoundary::kNativeList)!=source.command)return {};
    const auto pending=Bl3TaauGraphBoundary::ReadDeferredBarriers(handle,read);
    if(!pending||!pending->count)return {};
    for(size_t i=0;i<inputs.size();++i) {
      const auto& input=inputs[i];
      if(!input.identity.Valid()||ReadAt(read,input.engine_resource,Bl3TaauGraphBoundary::kNativeResource)!=input.identity.native)
        return {};
      for(size_t j=0;j<i;++j)
        if(inputs[j].identity.native==input.identity.native)return {};
    }
    std::array<Transition,3> required{};
    for(uint32_t i=0;i<pending->count;++i) {
      const auto offset=i*sizeof(Bl3TaauGraphBoundary::DeferredBarrier);
      const auto object=ReadAt(read,pending->entries,offset);
      const auto packed=ReadAt(read,pending->entries,offset+sizeof(uintptr_t));
      if(!object||!*object||!packed)return {};
      const uint32_t sub=static_cast<uint32_t>(*packed>>32);
      if(sub!=0&&sub!=kLegacyAllSubresources)continue;
      for(size_t j=0;j<inputs.size();++j) {
        const auto& input=inputs[j];
        if(*object!=input.engine_resource)continue;
        if(required[j].resource.Valid())return {};
        const auto incoming=IncomingState(read,input.engine_resource,sub);
        const auto after=static_cast<uint32_t>(*packed);
        if(!incoming||!ComputeTaauInputStateReadable(j,after))return {};
        required[j]={input.identity,sub,*incoming,after,0};
      }
    }
    if(!std::all_of(required.begin(),required.end(),[](const auto& event){return event.resource.Valid();}))return {};
    // Keep an independent transition witness for this generated list.
    if(std::none_of(required.begin(),required.end(),[](const auto& event){return event.before!=event.after;}))return {};
    return Bl3TaauEngineEntry(source,required);
  }

  // Qualify only the native barrier list prepared for this source inside the
  // same covered DIRECT submission. Independent proof must exclude writes by
  // the source and uncertainty in the observed transition-only barrier list.
  // Each writer must be the current-frame producer for the associated input.
  std::optional<size_t> EvaluationIndex(const Bl3TaauEngineProfile& profile,uintptr_t caller,
      SubmitScope scope,std::span<const Recording> original,Recording barriers,
      std::span<const Transition> transitions,const std::array<Recording,3>& writers,
      const std::array<bool,3>& source_read_only,const PriorMotion* previous_motion=nullptr,
      std::span<const Recording> motion_read_only={}) const noexcept {
    using namespace private_output;
    if(!scope.Valid()||!profile.IsEngineSubmitReturn(caller)||!barriers.Valid()||!MatchesGeneratedInputs(transitions)||
       barriers.device!=source_.device||barriers.command==source_.command)return {};
    const auto source=std::find(original.begin(),original.end(),source_);
    if(source==original.end()||source==original.begin()||*(source-1)!=barriers)return {};
    size_t source_count=0,barrier_count=0;
    for(const auto list:original) {
      if(!list.Valid()||list.device!=source_.device)return {};
      source_count+=list.command==source_.command;
      barrier_count+=list.command==barriers.command;
    }
    if(source_count!=1||barrier_count!=1)return {};
    for(size_t i=0;i<required_.size();++i) {
      const auto writer=writers[i];
      const auto& expected=required_[i];
      if(!source_read_only[i])return {};
      if(std::find(original.begin(),source-1,writer)!=source-1) {
        if(Duplicate(original,writer))return {};
      } else {
        if(i!=2||!previous_motion||previous_motion->resource_!=expected.resource||
           previous_motion->writer_!=writer||writer.device!=source_.device||
           previous_motion->scope_.queue!=scope.queue||previous_motion->scope_.queue_generation!=scope.queue_generation||
           scope.sequence-1!=previous_motion->scope_.sequence||ContainsCommand(original,writer))return {};
        for(auto list=original.begin();list!=source-1;++list)
          if(!ProvenReadOnly(motion_read_only,*list)||Duplicate(original,*list))return {};
      }
    }
    return static_cast<size_t>(source-original.begin());
  }

 private:
  static bool Duplicate(std::span<const Recording> batch,Recording recording) noexcept {
    return std::count_if(batch.begin(),batch.end(),[&](Recording other){return other.command==recording.command;})>1;
  }

  static bool ContainsCommand(std::span<const Recording> batch,Recording recording) noexcept {
    return std::any_of(batch.begin(),batch.end(),[&](Recording other){return other.command==recording.command;});
  }

  static bool ProvenReadOnly(std::span<const Recording> proven,Recording recording) noexcept {
    return std::find(proven.begin(),proven.end(),recording)!=proven.end();
  }

  Bl3TaauEngineEntry(Recording source,const std::array<Transition,3>& required) noexcept
    :source_(source),required_(required){}

  template<class ReadWord>
  static std::optional<uintptr_t> ReadAt(ReadWord& read,uintptr_t pointer,uintptr_t offset) {
    if(!pointer||pointer>std::numeric_limits<uintptr_t>::max()-offset-sizeof(uintptr_t))return {};
    return read(pointer+offset);
  }

  template<class ReadWord>
  static std::optional<uint32_t> IncomingState(ReadWord& read,uintptr_t object,uint32_t subresource) {
    constexpr uint32_t uniform=0x80000000u,unknown=0x7fffffffu;
    const auto count=ReadAt(read,object,0x7e);
    const auto header=ReadAt(read,object,0x80);
    if(!count||!static_cast<uint16_t>(*count)||!header)return {};
    const auto packed=static_cast<uint32_t>(*header);
    uint32_t state=0;
    if(packed&uniform)state=packed&~uniform;
    else {
      if(subresource!=0)return {}; // An all-plane transition needs a uniform incoming state.
      const auto external=ReadAt(read,object,0x98);
      if(!external)return {};
      const auto value=*external?ReadAt(read,*external,0):ReadAt(read,object,0x88);
      if(!value)return {};
      state=static_cast<uint32_t>(*value);
    }
    if(state>=unknown)return {};
    return state;
  }

  Recording source_;
  std::array<Transition,3> required_;
};

// One selected packet, serialized by the engine manager. The caller retains
// both engine handles and input resources through submission. The observations
// here expire at the first natural Execute for this manager.
class Bl3TaauEngineSubmission final {
 public:
  using Recording=Bl3TaauEngineEntry::Recording;
  using Inputs=Bl3TaauEngineEntry::Inputs;
  using Stamp=Bl3TaauEngineProfile::ListStamp;
  using Split=Bl3TaauEngineRotation::Split;

  Bl3TaauEngineSubmission(const Bl3TaauEngineSubmission&)=delete;
  Bl3TaauEngineSubmission& operator=(const Bl3TaauEngineSubmission&)=delete;
  Bl3TaauEngineSubmission(Bl3TaauEngineSubmission&& other) noexcept
    :manager_(other.manager_),queue_(other.queue_),split_(other.split_),inputs_(other.inputs_),
     before_(other.before_),after_(other.after_),barriers_(other.barriers_),observed_list_(other.observed_list_),
     transitions_(other.transitions_),entry_(other.entry_),
     consumed_(std::exchange(other.consumed_,true)),saw_builder_(other.saw_builder_){}

  template<class ReadWord>
  static std::optional<Bl3TaauEngineSubmission> Begin(const Bl3TaauEngineProfile& profile,uintptr_t manager,
      const Split& split,const Inputs& inputs,ReadWord&& read) {
    const auto queue=profile.DirectQueue(manager,read);
    const auto before=profile.ReadListStamp(manager,split.prefix_handle,read);
    const auto after=profile.ReadListStamp(manager,split.successor_handle,read);
    if(!queue||!before||!after||before->native!=split.prefix.command||after->native!=split.successor.command||
       before->native==after->native||!split.prefix.Valid()||!split.successor.Valid()||
       split.prefix.device!=split.successor.device)return {};
    return Bl3TaauEngineSubmission(manager,queue,split,inputs,*before,*after);
  }

  template<class ReadWord>
  void BeforePendingBuilder(const Bl3TaauEngineProfile& profile,uintptr_t caller,uintptr_t manager,
      uintptr_t entry,ReadWord&& read) {
    if(consumed_||manager!=manager_||!profile.IsPendingBuilderReturn(caller)||
       profile.ReadPendingEntry(manager,entry,read)!=after_)return;
    if(std::exchange(saw_builder_,true)) {
      entry_.reset();
      return;
    }
    entry_=Bl3TaauEngineEntry::Capture(after_.handle,split_.successor,inputs_,read);
  }

  // Only the pinned transition-only ResourceBarrier call sites inside the
  // selected builder may fill this record. Ignore unrelated texture barriers.
  void ObserveGeneratedBarriers(const Bl3TaauEngineProfile& profile,uintptr_t caller,uintptr_t native,
      std::span<const Bl3TaauEngineEntry::Transition> transitions) noexcept {
    using namespace private_output;
    if(consumed_||!entry_||!profile.IsGeneratedBarriersReturn(caller))return;
    if(!native||barriers_||(observed_list_&&observed_list_!=native)) {
      entry_.reset();
      return;
    }
    observed_list_=native;
    for(const auto& transition:transitions) {
      if(transition.subresource!=0&&transition.subresource!=kLegacyAllSubresources)continue;
      for(size_t i=0;i<inputs_.size();++i) {
        if(transition.resource.native!=inputs_[i].identity.native)continue;
        if(transition.resource!=inputs_[i].identity||transitions_[i].resource.Valid()) {
          entry_.reset();
          return;
        }
        transitions_[i]=transition;
      }
    }
  }

  template<class ReadWord>
  void AfterPendingBuilder(const Bl3TaauEngineProfile& profile,uintptr_t caller,uintptr_t manager,
      uintptr_t entry,uintptr_t output,ReadWord&& read) {
    if(consumed_||!entry_||manager!=manager_||!profile.IsPendingBuilderReturn(caller)||
       profile.ReadPendingEntry(manager,entry,read)!=after_)return;
    if(barriers_) {
      entry_.reset();
      return;
    }
    barriers_=profile.ReadPendingEntry(manager,output,read);
    if(!barriers_||barriers_->native!=observed_list_||barriers_->native==before_.native||barriers_->native==after_.native)
      entry_.reset();
  }

  template<class ReadWord>
  std::optional<size_t> FirstExecute(const Bl3TaauEngineProfile& profile,uintptr_t caller,
      Bl3TaauEngineEntry::SubmitScope scope,std::span<const Recording> original,Recording barriers,
      const std::array<Recording,3>& writers,
      const std::array<bool,3>& source_read_only,ReadWord&& read,
      const Bl3TaauEngineEntry::PriorMotion* earlier_motion=nullptr,std::span<const Recording> motion_read_only={}) {
    if(scope.queue!=queue_||std::exchange(consumed_,true)||!entry_||!barriers_||barriers_->native!=barriers.command||
       !split_.Matches(original)||profile.ReadListStamp(manager_,barriers_->handle,read)!=barriers_||
       profile.DirectQueue(manager_,read)!=queue_||profile.ReadListStamp(manager_,before_.handle,read)!=before_||
       profile.ReadListStamp(manager_,after_.handle,read)!=after_)return {};
    return entry_->EvaluationIndex(profile,caller,scope,original,barriers,transitions_,writers,source_read_only,
      earlier_motion,motion_read_only);
  }

 private:
  Bl3TaauEngineSubmission(uintptr_t manager,uintptr_t queue,const Split& split,const Inputs& inputs,Stamp before,
      Stamp after) noexcept:manager_(manager),queue_(queue),split_(split),inputs_(inputs),before_(before),after_(after){}

  uintptr_t manager_,queue_;
  Split split_;
  Inputs inputs_;
  Stamp before_,after_;
  std::optional<Stamp> barriers_;
  uintptr_t observed_list_=0;
  std::array<Bl3TaauEngineEntry::Transition,3> transitions_{};
  std::optional<Bl3TaauEngineEntry> entry_;
  bool consumed_=false,saw_builder_=false;
};

} // namespace bl3::ngx
