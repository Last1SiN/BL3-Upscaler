#pragma once
// Bounded host-independent state core for the first private-output texture path.
// Native adapters feed complete legacy ResourceBarrier entries and complete
// ExecuteCommandLists arrays. Enhanced/split/alias/unknown/bundle/replay paths
// deliberately poison proof instead of guessing texture layout/state.
#include <algorithm>
#include <compare>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace bl3::ngx::private_output {

inline constexpr uint32_t kLegacyAllSubresources = 0xffffffffu;
inline constexpr uint32_t kLegacyCopySourceState = 0x800u;
inline constexpr uint32_t kLegacyBarrierBeginOnly = 0x1u;
inline constexpr uint32_t kLegacyBarrierEndOnly = 0x2u;

enum class TextureDimension : uint8_t { unknown=0, texture2d=2, texture3d=3 };

struct TextureIdentity {
  uint64_t native=0,generation=0;
  auto operator<=>(const TextureIdentity&) const = default;
  bool Valid() const {return native && generation;}
};
struct TextureRecording {
  uint64_t device=0,command=0,generation=0;
  auto operator<=>(const TextureRecording&) const = default;
  bool Valid() const {return device && command && generation;}
};
struct TextureSubmitScope {
  uint64_t queue=0,queue_generation=0,sequence=0;
  bool owned_direct=false;
  auto operator<=>(const TextureSubmitScope&) const=default;
  bool Valid() const {return queue&&queue_generation&&sequence&&owned_direct;}
};
struct TextureDesc {
  TextureIdentity identity;
  TextureDimension dimension=TextureDimension::unknown;
  uint64_t width=0;
  uint32_t height=0,mip_levels=0,array_size=0,plane_count=0,format=0,sample_count=0;
  // Raw ReShade init_resource usage; diagnostic metadata, never a state proof.
  uint32_t initial_usage=0;
  bool initial_usage_known=false;
  bool Valid() const {return dimension==TextureDimension::texture2d&&StateTrackable();}
  bool StateTrackable() const {
    if(dimension!=TextureDimension::texture2d&&dimension!=TextureDimension::texture3d)return false;
    // Volume depth slices share one subresource per mip, never array slices.
    if(dimension==TextureDimension::texture3d&&(array_size!=1||plane_count!=1||sample_count!=1))return false;
    if(!identity.Valid() || !width || !height ||
       !mip_levels || !array_size || !plane_count || !format || !sample_count)return false;
    const uint64_t count=uint64_t(mip_levels)*array_size*plane_count;
    return count && count<=std::numeric_limits<uint32_t>::max();
  }
  uint32_t SubresourceCount() const {
    return StateTrackable()?static_cast<uint32_t>(uint64_t(mip_levels)*array_size*plane_count):0;
  }
  auto operator<=>(const TextureDesc&) const = default;
};
struct TextureSlice {
  uint32_t mip=0,array=0,plane=0;
  auto operator<=>(const TextureSlice&) const=default;
};
inline std::optional<uint32_t> CalcTextureSubresource(const TextureDesc& d,TextureSlice s) {
  if(!d.StateTrackable() || s.mip>=d.mip_levels || s.array>=d.array_size || s.plane>=d.plane_count)return std::nullopt;
  const uint64_t value=uint64_t(s.mip)+uint64_t(s.array)*d.mip_levels+
    uint64_t(s.plane)*d.mip_levels*d.array_size;
  if(value>=d.SubresourceCount())return std::nullopt;
  return static_cast<uint32_t>(value);
}
inline std::optional<TextureSlice> DecomposeTextureSubresource(const TextureDesc& d,uint32_t subresource) {
  if(!d.StateTrackable() || subresource>=d.SubresourceCount())return std::nullopt;
  TextureSlice result;
  const uint32_t plane_stride=d.mip_levels*d.array_size;
  result.plane=subresource/plane_stride;
  const uint32_t in_plane=subresource%plane_stride;
  result.array=in_plane/d.mip_levels;
  result.mip=in_plane%d.mip_levels;
  return result;
}

struct LegacyTextureTransition {
  TextureIdentity resource;
  uint32_t subresource=0,before=0,after=0,flags=0;
};
struct TextureStateProof {
  TextureRecording selected_recording;
  TextureIdentity resource;
  TextureSlice slice;
  uint32_t subresource=0,state=0;
  TextureDimension dimension=TextureDimension::unknown;
  bool recording_known=false,resource_known=false,resource_generation_match=false;
  bool entry_coverage_complete=false,array_covered=false,selected_submitted_once=false;
  bool exact_state=false,explicit_state_observed=false,selected_queue_scope_proven=false;
  bool explicit_state_in_selected_recording=false,explicit_state_in_submit=false;
  uint64_t submit_token=0;
  TextureSubmitScope submit_scope{};
  // Retained observation history distinguishes never-observed barriers from
  // lost committed history. None of these fields grants copy/replay admission.
  uint32_t initial_usage=0;
  bool initial_usage_known=false;
  uint64_t resource_transition_events=0,resource_state_commits=0;
  uint64_t cache_clear_epoch=0,resource_last_commit_epoch=0;
  std::string last_cache_clear_reason;
  uint64_t resource_state_loss_epoch=0;
  std::string resource_state_loss_reason;
  bool post_native_persistence_verified=false,post_read_state_continuous=false;
  uint64_t post_read_origin_sequence=0;
  std::string refusal;
};

// A recording-time observation, deliberately NOT a TextureStateProof. It has
// no submit/queue/copy permission and cannot satisfy post-submit admission.
// Recheck it immediately before use under the caller's recording lock. Resource
// retention, DIRECT-list ownership, render-pass/predication scope, native state
// restoration and actual-submit retirement are separate prerequisites.
struct TextureRecordingPrefixProof {
  TextureRecording recording{};
  TextureIdentity resource{};
  TextureSlice slice{};
  TextureDimension dimension=TextureDimension::unknown;
  uint64_t recording_epoch=0;
  size_t event_count=0;
  uint32_t subresource=0,state=0;
  bool exact_state=false;
  std::string refusal;
  bool operator==(const TextureRecordingPrefixProof&) const=default;
};

class TextureStateTracker final {
 public:
  static constexpr size_t kResources=1024,kRecordings=512,kEventsPerRecording=2048,kCommittedStates=8192;
  bool RegisterResource(const TextureDesc& desc) {
    if(!desc.StateTrackable() || desc.SubresourceCount()>256)return false;
    auto found=resources_.find(desc.identity.native);
    if(found!=resources_.end()) {
      if(found->second==desc)return true;
      if(found->second.identity.generation==desc.identity.generation) {
        // Draw/copy descriptors may lack init-only diagnostic usage metadata.
        auto shape=desc;shape.initial_usage=found->second.initial_usage;
        shape.initial_usage_known=found->second.initial_usage_known;
        if(shape!=found->second)return false;
        if(desc.initial_usage_known) {
          found->second.initial_usage=desc.initial_usage;found->second.initial_usage_known=true;
        }
        return true;
      }
      EraseCommitted(found->second.identity);
      history_.erase(found->second.identity);post_persistence_.erase(found->second.identity);
      InvalidateRecordingsForNative(desc.identity.native,"texture_resource_generation_reused");
      found->second=desc;return true;
    }
    if(resources_.size()>=kResources)return false;
    resources_.emplace(desc.identity.native,desc);return true;
  }
  void ForgetResource(TextureIdentity id) {
    auto it=resources_.find(id.native);
    if(it==resources_.end() || it->second.identity!=id)return;
    resources_.erase(it);EraseCommitted(id);InvalidateRecordingsForNative(id.native,"texture_resource_destroyed_before_submit");
    history_.erase(id);post_persistence_.erase(id);
  }
  // Native adapter verifies DEFAULT, non-shared heap and non-decaying resource
  // flags/shape. This metadata alone NEVER establishes an actual state.
  bool SetPostReadPersistenceEligibility(TextureIdentity id,bool eligible) {
    const auto found=resources_.find(id.native);
    if(found==resources_.end()||found->second.identity!=id)return false;
    post_persistence_[id]=eligible;return true;
  }
  bool BeginRecording(TextureRecording recording,bool legacy_entry_coverage=true,bool enhanced_entry_coverage=true) {
    if(!recording.Valid()||next_recording_epoch_==std::numeric_limits<uint64_t>::max())return false;
    auto found=recordings_.find(recording.command);
    if(found!=recordings_.end()) {
      if(found->second.recording==recording)return false;
      recordings_.erase(found);
    }
    if(recordings_.size()>=kRecordings)return false;
    RecordingState state;state.recording=recording;state.epoch=++next_recording_epoch_;
    state.entry_coverage_complete=legacy_entry_coverage&&enhanced_entry_coverage;
    if(!state.entry_coverage_complete)Poison(state,"native_texture_barrier_entry_coverage_incomplete");
    recordings_.emplace(recording.command,std::move(state));return true;
  }
  void ForgetRecording(TextureRecording recording) {
    auto it=recordings_.find(recording.command);
    if(it!=recordings_.end() && it->second.recording==recording)recordings_.erase(it);
  }
  void ObserveLegacyCall(TextureRecording recording,const std::vector<LegacyTextureTransition>& transitions,
                         bool entries_complete=true) {
    auto* state=State(recording);if(!state)return;
    if(!entries_complete){Poison(*state,"legacy_texture_barrier_entries_incomplete");return;}
    if(transitions.size()>kEventsPerRecording-state->events.size()){
      state->overflow=true;Poison(*state,"legacy_texture_barrier_event_overflow");return;
    }
    for(const auto& event:transitions) {
      if(event.flags&(kLegacyBarrierBeginOnly|kLegacyBarrierEndOnly)) {
        Poison(*state,"split_texture_barrier_unsupported");continue;
      }
      auto resource=resources_.find(event.resource.native);
      if(resource==resources_.end() || resource->second.identity!=event.resource) {
        Poison(*state,"texture_transition_resource_unknown_or_generation_mismatch");continue;
      }
      if(event.subresource!=kLegacyAllSubresources && event.subresource>=resource->second.SubresourceCount()) {
        Poison(*state,"texture_transition_subresource_out_of_range");continue;
      }
      state->events.push_back(event);
      ++history_[event.resource].transition_events;
    }
  }
  void ObserveAliasing(TextureRecording recording) {
    auto* state=State(recording);if(state)Poison(*state,"texture_aliasing_barrier_unsupported");
  }
  void ObserveEnhanced(TextureRecording recording) {
    auto* state=State(recording);if(state)Poison(*state,"enhanced_texture_barrier_unsupported");
  }
  void ObserveBundle(TextureRecording recording) {
    auto* state=State(recording);if(state)Poison(*state,"texture_bundle_execution_unobserved");
  }
  void ObserveUnknown(TextureRecording recording,const char* reason="unknown_texture_state_operation") {
    auto* state=State(recording);if(state)Poison(*state,reason);
  }

  uint64_t ObserveSubmitArray(const std::vector<TextureRecording>& submitted,bool array_covered,TextureSubmitScope scope={}) try {
    // Even an invalid submission has already been forwarded to D3D12. Never
    // leave its recording-time proof usable merely because receipt validation
    // failed before submit_count was updated. An uncovered array may contain
    // any tracked list, so revoke only the prefix certificates for all of them.
    if(!array_covered) {
      for(auto& [_,rec]:recordings_)rec.prefix_submitted=true;
    } else for(const auto& recording:submitted) {
      auto* rec=State(recording);if(rec)rec->prefix_submitted=true;
    }
    LastSubmit receipt;receipt.token=++next_submit_token_;receipt.submitted=submitted;receipt.array_covered=array_covered;receipt.scope=scope;
    std::vector<StateKey> new_states;
    auto fail=[&](const char* reason) {
      // The former working copy was discarded on loss of coverage. Exclude
      // newly inserted states from attribution before invalidating the cache.
      for(const auto& key:new_states)committed_.erase(key);
      receipt.refusal=reason;ClearCommitted(reason);last_submit_=std::move(receipt);return last_submit_.token;
    };
    if(!receipt.token)return fail("texture_submit_token_exhausted");
    if(!array_covered)return fail("texture_submit_array_not_fully_observed");
    const auto& previous=last_submit_.scope;
    const bool continuous=last_submit_.refusal.empty()&&previous.Valid()&&scope.Valid()&&
      previous.queue==scope.queue&&previous.queue_generation==scope.queue_generation&&
      previous.sequence!=std::numeric_limits<uint64_t>::max()&&scope.sequence==previous.sequence+1;
    if(!continuous)post_continuity_start_=receipt.token;
    // Every validation failure invalidates the entire committed state cache.
    // Apply touched states directly instead of cloning all tracked textures.
    for(const auto& recording:submitted) {
      auto it=recordings_.find(recording.command);
      if(it==recordings_.end() || it->second.recording!=recording)return fail("texture_submitted_recording_untracked");
      auto& rec=it->second;
      ++rec.submit_count;
      if(rec.submit_count!=1) {
        Poison(rec,"texture_recording_replayed");return fail("texture_recording_replayed");
      }
      if(rec.poisoned || rec.overflow || !rec.entry_coverage_complete)
        return fail(rec.reason.empty()?"texture_recording_unsafe":rec.reason.c_str());
      for(const auto& event:rec.events) {
        auto current=resources_.find(event.resource.native);
        if(current==resources_.end() || current->second.identity!=event.resource)
          return fail("texture_transition_resource_stale_at_submit");
        const auto apply=[&](uint32_t idx)->bool{
          StateKey key{event.resource,idx};
          auto prior=committed_.find(key);
          if(prior!=committed_.end() && prior->second.known && prior->second.state!=event.before)return false;
          const auto eligible=post_persistence_.find(event.resource);
          const bool persistent=eligible!=post_persistence_.end()&&eligible->second&&scope.Valid()&&
            (event.after&0x40u)!=0&&(event.after&~0xc0u)==0;
          if(prior==committed_.end()) {
            new_states.push_back(key);
            prior=committed_.try_emplace(key).first;
          }
          prior->second={true,event.after,scope,persistent?receipt.token:0};
          receipt.explicit_states.insert(ExplicitState{recording,key});
          return true;
        };
        if(event.subresource==kLegacyAllSubresources) {
          for(uint32_t idx=0;idx<current->second.SubresourceCount();++idx)
            if(!apply(idx))return fail("texture_legacy_state_before_mismatch");
        } else if(!apply(event.subresource))return fail("texture_legacy_state_before_mismatch");
      }
    }
    if(committed_.size()>kCommittedStates)return fail("texture_committed_state_budget_exceeded");
    for(const auto& observed:receipt.explicit_states) {
      auto& history=history_[observed.key.resource];
      ++history.state_commits;history.last_commit_epoch=cache_clear_epoch_;
    }
    last_submit_=std::move(receipt);return last_submit_.token;
  } catch(...) {
    committed_.clear();
    last_submit_={};
    throw;
  }

  TextureIdentity CurrentIdentity(uint64_t native) const noexcept {
    const auto found=resources_.find(native);
    return found==resources_.end()?TextureIdentity{}:found->second.identity;
  }
  TextureRecordingPrefixProof RecordingPrefixProof(TextureRecording recording,TextureIdentity resource,
                                                   TextureSlice slice) const {
    TextureRecordingPrefixProof proof;proof.recording=recording;proof.resource=resource;proof.slice=slice;
    const auto refuse=[&](const char* reason) {
      proof.exact_state=false;proof.refusal=reason;return proof;
    };
    const auto found=recordings_.find(recording.command);
    if(!recording.Valid()||found==recordings_.end()||found->second.recording!=recording)
      return refuse("texture_prefix_recording_unknown");
    const auto& rec=found->second;
    proof.recording_epoch=rec.epoch;proof.event_count=rec.events.size();
    if(rec.submit_count||rec.prefix_submitted)return refuse("texture_prefix_recording_already_submitted");
    if(rec.poisoned||rec.overflow||!rec.entry_coverage_complete)
      return refuse(rec.reason.empty()?"texture_prefix_recording_unsafe":rec.reason.c_str());
    const auto target=resources_.find(resource.native);
    if(target==resources_.end()||target->second.identity!=resource)
      return refuse("texture_prefix_resource_unknown_or_stale");
    const auto sub=CalcTextureSubresource(target->second,slice);
    if(!sub)return refuse("texture_prefix_subresource_out_of_range");
    proof.subresource=*sub;proof.dimension=target->second.dimension;
    // Only this recording's observed prefix participates. A prior submission,
    // init_usage, non-decay eligibility or an implicit promotion is NOT an
    // origin. Even consecutive owned-queue submits describe the PAST, not the
    // execution-time entry state of this still-open list. A different list can
    // be submitted ahead of it after this callback (including a read-only state
    // change that leaves the original pixel-shader draw legal). Checking that
    // later submission cannot undo a copy barrier already recorded here.
    // The first full explicit transition establishes an absolute state;
    // subsequent transitions must match that state exactly per subresource.
    std::map<StateKey,uint32_t> local;
    for(const auto& event:rec.events) {
      const auto current=resources_.find(event.resource.native);
      if(current==resources_.end()||current->second.identity!=event.resource||event.flags)
        return refuse("texture_prefix_transition_unsafe");
      const auto count=current->second.SubresourceCount();
      if(event.subresource!=kLegacyAllSubresources&&event.subresource>=count)
        return refuse("texture_prefix_transition_subresource_out_of_range");
      const uint32_t first=event.subresource==kLegacyAllSubresources?0:event.subresource;
      const uint32_t end=event.subresource==kLegacyAllSubresources?count:first+1;
      for(uint32_t i=first;i<end;++i) {
        const StateKey key{event.resource,i};
        const auto prior=local.find(key);
        if(prior!=local.end()&&prior->second!=event.before)
          return refuse("texture_prefix_legacy_state_before_mismatch");
        if(prior==local.end()&&local.size()>=kCommittedStates)
          return refuse("texture_prefix_state_budget_exceeded");
        local[key]=event.after;
      }
    }
    const auto state=local.find(StateKey{resource,*sub});
    if(state==local.end())return refuse("texture_prefix_has_no_explicit_state");
    proof.state=state->second;proof.exact_state=true;return proof;
  }
  bool RecordingPrefixUnchanged(const TextureRecordingPrefixProof& proof) const {
    return proof.exact_state&&proof.refusal.empty()&&
      proof==RecordingPrefixProof(proof.recording,proof.resource,proof.slice);
  }

  // State at an insertion point inside one Execute array. Only barriers in
  // earlier siblings can establish the state. Observe before consuming the
  // array in ObserveSubmitArray. No committed state or promotion is used.
  std::optional<uint32_t> ExplicitStateBeforeList(std::span<const TextureRecording> array,
      size_t selected,TextureIdentity resource,TextureSlice slice) const {
    const auto texture=resources_.find(resource.native);
    if(selected>=array.size()||texture==resources_.end()||texture->second.identity!=resource)return {};
    const auto sub=CalcTextureSubresource(texture->second,slice);
    if(!sub)return {};
    std::optional<uint32_t> state;
    for(size_t i=0;i<=selected;++i) {
      const auto& id=array[i];
      const auto found=recordings_.find(id.command);
      const auto earlier=array.first(i);
      if(!id.Valid()||id.device!=array[selected].device||
         std::any_of(earlier.begin(),earlier.end(),[&](const auto& prev){return prev.command==id.command;})||
         found==recordings_.end()||found->second.recording!=id)return {};
      const auto& list=found->second;
      if(!list.entry_coverage_complete||list.poisoned||list.overflow||list.submit_count||list.prefix_submitted)return {};
      for(const auto& event:list.events) {
        if(event.resource!=resource||(event.subresource!=kLegacyAllSubresources&&event.subresource!=*sub))continue;
        if(event.flags||(state&&*state!=event.before))return {};
        // A transition in the selected list cannot establish entry state.
        if(i==selected)break;
        state=event.after;
      }
    }
    return state;
  }

  TextureStateProof Proof(uint64_t submit_token,TextureRecording selected,TextureIdentity resource,TextureSlice slice) const {
    return BuildProof(submit_token,selected,resource,slice,false);
  }
  TextureStateProof PostReadProof(uint64_t submit_token,TextureRecording selected,TextureIdentity resource,TextureSlice slice) const {
    return BuildProof(submit_token,selected,resource,slice,true);
  }
 private:
  TextureStateProof BuildProof(uint64_t submit_token,TextureRecording selected,TextureIdentity resource,
                              TextureSlice slice,bool post_read) const {
    TextureStateProof proof;proof.selected_recording=selected;proof.resource=resource;proof.slice=slice;
    if(!submit_token || last_submit_.token!=submit_token)return Reject(std::move(proof),"texture_submit_receipt_stale_or_unknown");
    proof.submit_token=last_submit_.token;proof.submit_scope=last_submit_.scope;
    proof.selected_queue_scope_proven=last_submit_.scope.Valid();
    proof.array_covered=last_submit_.array_covered;
    proof.cache_clear_epoch=cache_clear_epoch_;
    proof.last_cache_clear_reason=last_cache_clear_reason_;
    if(!last_submit_.refusal.empty())return Reject(std::move(proof),last_submit_.refusal);
    auto res=resources_.find(resource.native);
    if(res==resources_.end())return Reject(std::move(proof),"texture_resource_unknown");
    proof.dimension=res->second.dimension;
    proof.resource_known=true;proof.resource_generation_match=res->second.identity==resource;
    if(!proof.resource_generation_match)return Reject(std::move(proof),"texture_resource_generation_mismatch");
    const auto eligible=post_persistence_.find(resource);
    proof.post_native_persistence_verified=eligible!=post_persistence_.end()&&eligible->second;
    proof.initial_usage=res->second.initial_usage;
    proof.initial_usage_known=res->second.initial_usage_known;
    if(const auto h=history_.find(resource);h!=history_.end()) {
      proof.resource_transition_events=h->second.transition_events;
      proof.resource_state_commits=h->second.state_commits;
      proof.resource_last_commit_epoch=h->second.last_commit_epoch;
      proof.resource_state_loss_epoch=h->second.state_loss_epoch;
      proof.resource_state_loss_reason=h->second.state_loss_reason;
    }
    auto sub=CalcTextureSubresource(res->second,slice);
    if(!sub)return Reject(std::move(proof),"texture_subresource_out_of_range");
    proof.subresource=*sub;
    size_t occurrences=0;for(const auto& r:last_submit_.submitted)if(r==selected)++occurrences;
    if(occurrences!=1)return Reject(std::move(proof),occurrences?"texture_selected_recording_replayed_in_submit":"texture_selected_recording_not_submitted");
    proof.selected_submitted_once=true;
    for(const auto& r:last_submit_.submitted)
      if(r.device!=selected.device)return Reject(std::move(proof),"texture_submit_device_mismatch");
    auto rec=recordings_.find(selected.command);
    proof.recording_known=rec!=recordings_.end()&&rec->second.recording==selected;
    proof.entry_coverage_complete=proof.recording_known&&rec->second.entry_coverage_complete&&!rec->second.poisoned;
    if(!proof.entry_coverage_complete)return Reject(std::move(proof),"texture_selected_recording_unsafe");
    const StateKey key{resource,*sub};
    auto state=committed_.find(key);
    if(state==committed_.end() || !state->second.known)return Reject(std::move(proof),"texture_final_legacy_state_unknown");
    proof.state=state->second.state;proof.exact_state=true;
    proof.explicit_state_in_selected_recording=last_submit_.explicit_states.contains(ExplicitState{selected,key});
    for(const auto& observed:last_submit_.explicit_states)
      if(observed.key==key){proof.explicit_state_in_submit=true;break;}
    // Copies retain their original exact-submit rule. Original post SRVs may
    // additionally prove an explicit read-only state over an uninterrupted
    // series of fully covered, consecutive submits of the SAME owned queue.
    proof.explicit_state_observed=proof.explicit_state_in_submit;
    if(post_read) {
      if((proof.state&0x40u)==0||(proof.state&~0xc0u)!=0)
        return Reject(std::move(proof),"native_post_original_source_state_not_compute_readable");
      if(!proof.post_native_persistence_verified)
        return Reject(std::move(proof),"native_post_resource_state_persistence_unproven");
      const auto& origin=state->second.origin;
      proof.post_read_state_continuous=state->second.post_read_token&&
        state->second.post_read_token>=post_continuity_start_&&origin.Valid()&&
        origin.queue==last_submit_.scope.queue&&origin.queue_generation==last_submit_.scope.queue_generation&&
        origin.sequence<=last_submit_.scope.sequence;
      if(proof.post_read_state_continuous)proof.post_read_origin_sequence=origin.sequence;
      if(!proof.explicit_state_observed&&!proof.post_read_state_continuous)
        return Reject(std::move(proof),"native_post_read_state_continuity_unproven");
    } else if(!proof.explicit_state_observed)
      return Reject(std::move(proof),"texture_submit_has_no_explicit_state");
    proof.refusal.clear();return proof;
  }

 public:
  void InvalidateAll(const char* reason) {
    ClearCommitted(reason);
    for(auto& [_,recording]:recordings_)Poison(recording,reason);
  }

 private:
  struct SubState {bool known=false;uint32_t state=0;TextureSubmitScope origin{};uint64_t post_read_token=0;};
  struct ResourceHistory {
    uint64_t transition_events=0,state_commits=0,last_commit_epoch=0,state_loss_epoch=0;
    std::string state_loss_reason;
  };
  struct StateKey {
    TextureIdentity resource;uint32_t subresource=0;
    auto operator<=>(const StateKey&) const=default;
  };
  struct RecordingState {
    TextureRecording recording;
    uint64_t epoch=0;
    std::vector<LegacyTextureTransition> events;
    size_t submit_count=0;
    bool prefix_submitted=false;
    bool entry_coverage_complete=true,overflow=false,poisoned=false;
    std::string reason;
  };
  struct ExplicitState {
    TextureRecording recording;
    StateKey key;
    auto operator<=>(const ExplicitState&) const=default;
  };
  struct LastSubmit {
    uint64_t token=0;
    std::vector<TextureRecording> submitted;
    std::set<ExplicitState> explicit_states;
    bool array_covered=false;
    TextureSubmitScope scope{};
    std::string refusal;
  };
  RecordingState* State(TextureRecording recording) {
    auto it=recordings_.find(recording.command);
    return it!=recordings_.end()&&it->second.recording==recording?&it->second:nullptr;
  }
  static void Poison(RecordingState& state,const char* reason) {
    state.poisoned=true;if(state.reason.empty())state.reason=reason?reason:"texture_state_poisoned";
  }
  static TextureStateProof Reject(TextureStateProof proof,const std::string& reason) {
    proof.exact_state=false;proof.refusal=reason;return proof;
  }
  void EraseCommitted(TextureIdentity id) {
    for(auto it=committed_.begin();it!=committed_.end();) {
      if(it->first.resource==id)it=committed_.erase(it);else ++it;
    }
  }
  void InvalidateRecordingsForNative(uint64_t native,const char* reason) {
    for(auto& [_,recording]:recordings_) {
      if(std::any_of(recording.events.begin(),recording.events.end(),
          [&](const auto& e){return e.resource.native==native;}))Poison(recording,reason);
    }
  }
  void ClearCommitted(const char* reason){
    ++cache_clear_epoch_;
    last_cache_clear_reason_=reason?reason:"texture_state_invalidated";
    // Attribute a loss only to resources with live committed state NOW.
    // Later idle/global clears must not replace the actual destructive event.
    for(const auto& [key,state]:committed_)if(state.known) {
      auto& history=history_[key.resource];
      history.state_loss_epoch=cache_clear_epoch_;
      history.state_loss_reason=last_cache_clear_reason_;
    }
    committed_.clear();
  }
  std::map<uint64_t,TextureDesc> resources_;
  std::map<TextureIdentity,ResourceHistory> history_;
  std::map<TextureIdentity,bool> post_persistence_;
  std::map<uint64_t,RecordingState> recordings_;
  std::map<StateKey,SubState> committed_;
  LastSubmit last_submit_;
  uint64_t next_submit_token_=0;
  uint64_t post_continuity_start_=0;
  uint64_t next_recording_epoch_=0;
  uint64_t cache_clear_epoch_=0;
  std::string last_cache_clear_reason_;
};

struct CopyRestorePlan {
  TextureIdentity resource;
  TextureSlice slice;
  uint32_t subresource=0,original_state=0;
  bool transition_to_copy=false,restore_after_copy=false;
  std::string refusal;
  bool Valid() const {return refusal.empty()&&resource.Valid();}
};
inline CopyRestorePlan PlanLegacyCopyRestore(const TextureStateProof& proof) {
  CopyRestorePlan plan;plan.resource=proof.resource;plan.slice=proof.slice;plan.subresource=proof.subresource;
  if(!proof.exact_state || !proof.entry_coverage_complete || !proof.array_covered ||
     !proof.selected_submitted_once || !proof.resource_generation_match || !proof.explicit_state_observed ||
     !proof.selected_queue_scope_proven || !proof.submit_scope.Valid()) {
    plan.refusal=proof.refusal.empty()?"texture_copy_restore_proof_incomplete":proof.refusal;return plan;
  }
  if(proof.dimension!=TextureDimension::texture2d) {
    plan.refusal="texture_copy_restore_dimension_unsupported";return plan;
  }
  plan.original_state=proof.state;
  plan.transition_to_copy=proof.state!=kLegacyCopySourceState;
  plan.restore_after_copy=plan.transition_to_copy;
  return plan;
}

} // namespace bl3::ngx::private_output



