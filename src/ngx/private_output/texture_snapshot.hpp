#pragma once
// Exact private-input freshness contract for post-submit texture copies.
// The caller arms at one reviewed TAA draw, records every texture write/unknown
// write path for every native command list, then finalizes against the complete
// ExecuteCommandLists array and the exact owned DIRECT queue receipt.
// All lists in one submit may overlap; only writes before the selected draw in
// the selected recording are allowed to touch the selected input subresources.
#include "texture_state.hpp"
#include <array>
#include <compare>
#include <cstdint>
#include <map>
#include <optional>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <span>
#include <limits>
#include <vector>

namespace bl3::ngx::private_output {

struct TextureSnapshotTarget {
  TextureIdentity resource;
  uint32_t subresource=0;
  auto operator<=>(const TextureSnapshotTarget&) const=default;
  bool Valid() const {return resource.Valid()&&subresource!=kLegacyAllSubresources;}
};
struct TextureSnapshotProof {
  uint64_t token=0,draw_serial=0;
  TextureRecording selected_recording{};
  TextureSubmitScope submit_scope{};
  std::array<TextureSnapshotTarget,3> targets{};
  bool selected_draw_observed=false,selected_draw_read_only_proven=false;
  bool selected_submitted_once=false,whole_array_covered=false,selected_queue_scope_proven=false;
  bool no_later_or_concurrent_write=false;
  uint32_t overlapping_target=UINT32_MAX;
  bool overlap_in_selected_recording=false;
  std::string refusal;
};

// Observed native write provenance, not full raster coverage, GPU-time CBV/
// descriptor proof, persistent view identity or permission to set NGX reset0.
struct NativeHistoryEpochStatus {
  uint64_t completed_epochs=0,linked_epochs=0,invalidations=0;
  bool producer_known=false,last_epoch_linked=false,ordering_lost=false;
  TextureSnapshotTarget history{},output{};
  TextureRecording recording{};
  TextureSubmitScope submit{};
  uint64_t input_epoch=0,first_selection=0,second_selection=0;
  std::string refusal="native_history_no_completed_pair",ordering_refusal;
  size_t pending_submits=0;
  uint64_t gpu_retired_write_batches=0;
  size_t pending_foreign_copy_submits=0;
  uint64_t gpu_retired_foreign_copy_batches=0,foreign_copy_write_free_submits=0;
};
struct NativeHistoryDescriptorLease {
  std::function<bool()> unchanged;
  std::function<bool(uint64_t,uint64_t)> bind_completion;
  std::string refusal;
};

class TextureSnapshotTracker final {
  struct Write {
    TextureIdentity resource;uint32_t subresource=0;bool all_subresources=false;uint64_t serial=0;std::string reason;
    bool fixed_destination=false;
    TextureSnapshotTarget history_input{};uint32_t history_variant=0;
    uint64_t history_width=0,history_selection=0;uint32_t history_height=0;
    std::shared_ptr<NativeHistoryDescriptorLease> descriptor_lease;
  };
  struct RecordingState {
    TextureRecording recording;uint64_t serial=0,unknown_serial=0;size_t submit_count=0;
    TextureSubmitScope last_submit_scope{};
    bool source_lifetime_lost=false,write_overflow=false,history_marks_invalid=false,history_submitted=false,has_history_mark=false;
    bool write_observation_from_start=true;
    std::string unknown_reason;std::vector<Write> writes;
  };
  struct PendingTargets {std::vector<TextureSnapshotTarget> targets;size_t writes=0;};
 public:
  struct NativeHistoryBatch {
    uint64_t ticket=0;TextureSubmitScope scope{};bool deferred=false,completion_bound=false;
    std::vector<RecordingState> recordings;
    bool BindDescriptorCompletion(uint64_t fence,uint64_t value) {
      if(!deferred||!fence||!value)return false;
      for(const auto& r:recordings)for(const auto& write:r.writes)if(write.descriptor_lease&&
        (!write.descriptor_lease->bind_completion||!write.descriptor_lease->bind_completion(fence,value)))return false;
      completion_bound=true;return true;
    }
  };
  static constexpr size_t kRecordings=512,kWritesPerRecording=256,kSelections=32;
  bool BeginRecording(TextureRecording recording,bool observe_writes_from_start=true) {
    if(!recording.Valid())return false;
    auto it=recordings_.find(recording.command);
    if(it!=recordings_.end())return it->second.recording==recording;
    if(recordings_.size()>=kRecordings)return false;
    RecordingState state;state.recording=recording;
    state.write_observation_from_start=observe_writes_from_start;
    if(!observe_writes_from_start)state.unknown_serial=++state.serial;
    recordings_.emplace(recording.command,std::move(state));return true;
  }
  bool RecordingObservedFromStart(TextureRecording recording)const {
    const auto* state=ReadState(recording);
    return state&&state->write_observation_from_start;
  }
  void ForgetRecording(TextureRecording recording,bool successful_reset=false) {
    if(!successful_reset)LoseNativeHistoryOrdering("native_history_recording_forgotten_without_successful_Reset");
    auto it=recordings_.find(recording.command);
    if(it!=recordings_.end()&&it->second.recording==recording)recordings_.erase(it);
    for(auto& [_,selection]:selections_)
      if(selection.proof.selected_recording==recording&&!selection.finalized)Refuse(selection,"texture_snapshot_recording_destroyed");
  }
  void InvalidateResource(TextureIdentity resource) {
    if(!resource.Valid())return;
    for(auto& [_,state]:recordings_)for(const auto& write:state.writes)
      if(write.resource.native==resource.native)state.source_lifetime_lost=true;
    for(const auto& [_,batch]:history_foreign_copies_)for(const auto& write:batch.writes)
      if(write.resource.native==resource.native)RefuseForeignHistory("native_history_foreign_copy_resource_destroyed_or_recycled");
    for(const auto& [_,pending]:history_pending_targets_)for(const auto& target:pending.targets)
      if(target.resource.native==resource.native)LoseNativeHistoryOrdering("native_history_pending_resource_destroyed_or_recycled");
    if(resource.native==history_epoch_.history.resource.native||
       resource.native==history_epoch_.output.resource.native||
       resource.native==history_pair_.history.resource.native||
       resource.native==history_pair_.output.resource.native)
      LoseNativeHistoryOrdering("native_history_resource_destroyed_or_recycled");
    if(history_started_&&!history_epoch_.ordering_lost)
      for(const auto& [_,state]:recordings_)if(state.has_history_mark)
        for(const auto& write:state.writes)if(write.history_variant&&
            (write.resource.native==resource.native||write.history_input.resource.native==resource.native))
          LoseNativeHistoryOrdering("native_history_pending_resource_destroyed_or_recycled");
    for(auto& [_,selection]:selections_) {
      if(selection.finalized)continue;
      for(const auto& target:selection.proof.targets)
        if(target.resource==resource){Refuse(selection,"texture_snapshot_resource_destroyed_or_recycled");break;}
    }
  }
  uint64_t Arm(TextureRecording recording,const std::array<TextureSnapshotTarget,3>& targets,bool selected_draw_read_only_proven) {
    auto* state=State(recording);if(!state||selections_.size()>=kSelections)return 0;
    for(size_t i=0;i<targets.size();++i) {
      if(!targets[i].Valid())return 0;
      for(size_t j=0;j<i;++j)if(targets[i]==targets[j])return 0;
    }
    uint64_t token=++next_token_;if(!token)token=++next_token_;
    Selection selection;selection.proof.token=token;selection.proof.selected_recording=recording;
    selection.proof.targets=targets;selection.proof.selected_draw_read_only_proven=selected_draw_read_only_proven;
    selection.arm_serial=state->serial;
    if(!selected_draw_read_only_proven)Refuse(selection,"texture_selected_draw_input_read_only_unproven");
    selections_.emplace(token,std::move(selection));return token;
  }
  bool ObserveSelectedDraw(uint64_t token) {
    auto it=selections_.find(token);if(it==selections_.end()||it->second.finalized||it->second.refused)return false;
    auto* state=State(it->second.proof.selected_recording);if(!state){Refuse(it->second,"texture_selected_recording_unknown");return false;}
    if(it->second.proof.selected_draw_observed){Refuse(it->second,"texture_selected_draw_repeated");return false;}
    it->second.proof.draw_serial=++state->serial;it->second.proof.selected_draw_observed=true;return true;
  }
  void ObserveWrite(TextureRecording recording,TextureIdentity resource,uint32_t subresource,const char* reason,
      bool fixed_destination=false) {
    auto* state=State(recording);if(!state)return;
    const uint64_t serial=++state->serial;
    if(!resource.Valid()||subresource==kLegacyAllSubresources){ObserveWholeWriteAt(*state,resource,serial,reason,fixed_destination);return;}
    CompactPreviousWrite(*state);
    if(state->writes.size()>=kWritesPerRecording){state->write_overflow=true;return;}
    state->writes.push_back({resource,subresource,false,serial,reason?reason:"texture_write_observed",fixed_destination});
  }
  void ObserveWholeWrite(TextureRecording recording,TextureIdentity resource,const char* reason,
      bool fixed_destination=false,std::shared_ptr<NativeHistoryDescriptorLease> descriptor_lease={}) {
    auto* state=State(recording);if(!state)return;
    ObserveWholeWriteAt(*state,resource,++state->serial,reason,fixed_destination);
    if(!state->writes.empty()&&state->writes.back().serial==state->serial)
      state->writes.back().descriptor_lease=std::move(descriptor_lease);
  }
  void ObserveUnknownWrite(TextureRecording recording,const char* reason="unknown_texture_write") {
    auto* state=State(recording);if(!state)return;
    state->unknown_serial=++state->serial;state->unknown_reason=reason?reason:"unknown_texture_write";
  }
  // A recording-local write boundary, NOT a queue/state or GPU completion proof.
  // Capture only after the caller has forwarded the exact original producer.
  // At actual enqueue the caller still owes whole-array coverage, descriptor
  // completion binding, first execution and uninterrupted queue ordering.
  struct SourceWriteBoundary {
    TextureRecording recording{};TextureSnapshotTarget target{};uint64_t serial=0;
    bool Valid()const{return recording.Valid()&&target.Valid()&&serial!=0;}
  };
  std::optional<SourceWriteBoundary> CaptureSourceWriteBoundary(TextureRecording recording,TextureSnapshotTarget target)const {
    const auto* state=ReadState(recording);
    if(!state||!target.Valid()||state->source_lifetime_lost||state->write_overflow||state->writes.empty())return {};
    const auto& write=state->writes.back();
    if(write.serial!=state->serial||!Overlaps(write,target)||
       (!write.fixed_destination&&!LeaseUnchanged(write)))return {};
    return SourceWriteBoundary{recording,target,state->serial};
  }
  bool SourceWriteBoundaryUnchanged(const SourceWriteBoundary& boundary)const {
    const auto* state=ReadState(boundary.recording);
    if(!boundary.Valid()||!state||state->source_lifetime_lost||state->write_overflow||state->unknown_serial>boundary.serial||state->serial<boundary.serial)return false;
    bool producer=false;
    for(const auto& write:state->writes){
      if(write.serial==boundary.serial&&Overlaps(write,boundary.target))
        producer=write.fixed_destination||LeaseUnchanged(write);
      if(write.serial>boundary.serial&&(HistoryWriteOverlaps(write,boundary.target)||
          (!write.fixed_destination&&!LeaseUnchanged(write))))return false;
    }
    return producer;
  }
  bool RecordingDoesNotWrite(TextureRecording recording,TextureSnapshotTarget target)const {
    const auto* state=ReadState(recording);
    if(!state||!target.Valid()||state->source_lifetime_lost||state->write_overflow||state->unknown_serial)return false;
    for(const auto& write:state->writes)
      if(HistoryWriteOverlaps(write,target)||(!write.fixed_destination&&!LeaseUnchanged(write)))return false;
    return true;
  }
  void Finalize(uint64_t token,const std::vector<TextureRecording>& submitted,bool array_covered,TextureSubmitScope scope,
                std::vector<std::shared_ptr<NativeHistoryDescriptorLease>>* execution_writes=nullptr) {
    auto it=selections_.find(token);if(it==selections_.end()||it->second.finalized)return;
    auto& selection=it->second;selection.proof.submit_scope=scope;
    if(selection.refused){selection.finalized=true;return;}
    auto reject=[&](const char* reason){Refuse(selection,reason);selection.finalized=true;};
    if(!scope.Valid())return reject("texture_selected_submit_queue_scope_unproven");
    selection.proof.selected_queue_scope_proven=true;
    if(!array_covered)return reject("texture_snapshot_submit_array_not_fully_observed");
    if(!selection.proof.selected_draw_observed)return reject("texture_selected_draw_not_observed");
    size_t selected_occurrences=0;
    for(const auto& recording:submitted)if(recording==selection.proof.selected_recording)++selected_occurrences;
    if(selected_occurrences!=1)return reject(selected_occurrences?"texture_selected_recording_replayed_in_submit":"texture_selected_recording_not_submitted");
    selection.proof.selected_submitted_once=true;
    for(const auto& recording:submitted) {
      auto state_it=recordings_.find(recording.command);
      if(state_it==recordings_.end()||state_it->second.recording!=recording)return reject("texture_snapshot_submitted_recording_untracked");
      auto& state=state_it->second;
      if(state.last_submit_scope!=scope) {
        state.last_submit_scope=scope;
        ++state.submit_count;
      }
      if(state.submit_count!=1)return reject("texture_snapshot_recording_replayed");
      const bool selected=recording==selection.proof.selected_recording;
      if(state.write_overflow)return reject("texture_snapshot_write_observer_overflow");
      if(state.unknown_serial&&(!selected||state.unknown_serial>=selection.proof.draw_serial))
        return reject(state.unknown_reason.empty()?"unknown_texture_write_after_selected_draw":state.unknown_reason.c_str());
      for(const auto& write:state.writes) {
        if(selected&&write.serial<selection.proof.draw_serial)continue;
        if(execution_writes&&!write.fixed_destination) {
          if(!LeaseUnchanged(write)||!write.descriptor_lease->bind_completion)
            return reject("texture_snapshot_mutable_write_destination_unproven");
          if(std::find(execution_writes->begin(),execution_writes->end(),write.descriptor_lease)==execution_writes->end())
            execution_writes->push_back(write.descriptor_lease);
        }
        for(uint32_t i=0;i<selection.proof.targets.size();++i)if(Overlaps(write,selection.proof.targets[i])) {
          selection.proof.overlapping_target=i;
          selection.proof.overlap_in_selected_recording=selected;
          return reject(write.reason.empty()?"selected_texture_written_after_draw":write.reason.c_str());
        }
      }
    }
    selection.proof.whole_array_covered=true;selection.proof.no_later_or_concurrent_write=true;
    selection.proof.refusal.clear();selection.finalized=true;
  }
  TextureSnapshotProof Proof(uint64_t token) const {
    auto it=selections_.find(token);
    if(it==selections_.end()){TextureSnapshotProof p;p.token=token;p.refusal="texture_snapshot_token_unknown";return p;}
    if(!it->second.finalized){auto p=it->second.proof;p.refusal="texture_snapshot_submit_not_finalized";return p;}
    return it->second.proof;
  }
  void Clear(uint64_t token){selections_.erase(token);}
  // Called immediately after the exact original draw's observed single RTV
  // write. Annotate that existing write; never manufacture an extra GPU write.
  bool MarkNativeHistoryWrite(TextureRecording recording,TextureSnapshotTarget history,
      TextureSnapshotTarget output,uint32_t variant,uint64_t width,uint32_t height,uint64_t selection=0) {
    if(!history_started_){history_started_=true;history_queue_={};}
    if(history_foreign_prestart_unproven_)LoseNativeHistoryOrdering(history_foreign_first_refusal_.c_str());
    if(ForeignCopyTouches(history)||ForeignCopyTouches(output))
      RefuseForeignHistory("native_history_foreign_copy_overlaps_selected_marker");
    auto* state=State(recording);
    if(!state){LoseNativeHistoryOrdering("native_history_untracked_recording_at_selected_draw");return false;}
    const uint32_t bit=variant==0x09EE1A63u?1u:variant==0x06BDEC93u?2u:0u;
    if(!bit||!history.Valid()||!output.Valid()||history.resource.native==output.resource.native||
       history.subresource||output.subresource||!width||!height||state->writes.empty()||
       state->write_overflow) {state->history_marks_invalid=true;return false;}
    auto& write=state->writes.back();
    if(write.serial!=state->serial||write.resource!=output.resource||!write.all_subresources||write.history_variant) {
      state->history_marks_invalid=true;return false;
    }
    state->has_history_mark=true;
    write.history_input=history;write.history_variant=bit;write.history_width=width;write.history_height=height;write.history_selection=selection;
    return true;
  }
  // Record-time negative gate for clears/writes already before the selected
  // draw. Future submit ordering and GPU-time descriptors remain independent.
  bool NativeHistoryReadPrefixUntouched(TextureRecording recording,uint64_t selection,
      TextureSnapshotTarget history) const {
    const auto it=recordings_.find(recording.command);
    if(it==recordings_.end()||it->second.recording!=recording||!selection||!history.Valid())return false;
    const auto& state=it->second;
    if(state.history_submitted||state.unknown_serial||state.write_overflow||state.history_marks_invalid||state.writes.empty())return false;
    const auto& selected=state.writes.back();
    if(!selected.history_variant||selected.serial!=state.serial||selected.history_selection!=selection||selected.history_input!=history)return false;
    for(const auto& write:state.writes)if(HistoryWriteOverlaps(write,history))return false;
    return true;
  }
  void InvalidateNativeHistory(const char* reason) {
    if(history_epoch_.invalidations!=std::numeric_limits<uint64_t>::max())++history_epoch_.invalidations;
    history_epoch_.producer_known=false;history_epoch_.last_epoch_linked=false;history_epoch_.input_epoch=0;
    history_epoch_.refusal=reason?reason:"native_history_invalidated";history_pair_={};
  }
  // Missing execution coverage cannot be repaired by seeing a later pair:
  // an unobserved foreign queue may still write concurrently. Only a fresh
  // controller/device lifetime starts a new ordering proof.
  void LoseNativeHistoryOrdering(const char* reason) {
    if(history_started_&&!history_epoch_.ordering_lost) {
      history_epoch_.ordering_lost=true;history_epoch_.ordering_refusal=reason?reason:"native_history_ordering_lost";
    }
    InvalidateNativeHistory(reason);
  }
  void ForgetNativeHistoryQueue(uint64_t queue,uint64_t generation) {
    for(const auto& [_,batch]:history_foreign_copies_)if(batch.scope.queue==queue&&batch.scope.queue_generation==generation)
      RefuseForeignHistory("native_history_foreign_copy_queue_retired_pending");
    history_foreign_queues_.erase(queue);
    if(history_queue_.queue==queue&&history_queue_.queue_generation==generation) {
      LoseNativeHistoryOrdering("native_history_queue_retired");history_queue_={};
    }
  }
  NativeHistoryEpochStatus NativeHistoryEpochs()const {return history_epoch_;}
  // Native caller independently proves a fully covered owned COPY queue,
  // matching device and exact array. This NEVER creates a DIRECT/state scope.
  // Track from startup too: a pre-TAA copy can still be executing at selection.
  std::optional<uint64_t> StageForeignCopyHistory(std::span<const TextureRecording> recordings,
      TextureSubmitScope scope,bool complete) {
    const auto fail=[&](const char* reason)->std::optional<uint64_t>{RefuseForeignHistory(reason);return {};};
    if(!complete||scope.owned_direct||!scope.queue||!scope.queue_generation||!scope.sequence)
      return fail("native_history_foreign_copy_scope_unproven");
    const auto old=history_foreign_queues_.find(scope.queue);
    if(old!=history_foreign_queues_.end()&&(old->second.queue_generation!=scope.queue_generation||
       old->second.sequence==UINT64_MAX||old->second.sequence+1!=scope.sequence))
      return fail("native_history_foreign_copy_sequence_or_generation_gap");
    if(old==history_foreign_queues_.end()&&history_foreign_queues_.size()>=kSelections)
      return fail("native_history_foreign_copy_queue_budget");
    history_foreign_queues_[scope.queue]=scope;
    std::set<uint64_t> commands;std::vector<Write> writes;
    for(const auto recording:recordings){const auto* state=State(recording);
      if(!state||state->history_submitted||!commands.insert(recording.command).second||
         recording.device!=recordings.front().device)return fail("native_history_foreign_copy_recording_unknown_or_replayed");
      if(state->unknown_serial||state->write_overflow||state->history_marks_invalid||state->has_history_mark)
        return fail("native_history_foreign_copy_unknown_write_or_marker");
      for(const auto& write:state->writes){
        if(!write.fixed_destination||write.descriptor_lease||!write.resource.Valid())
          return fail("native_history_foreign_copy_destination_unproven");
        if(HistoryWriteOverlaps(write,history_epoch_.history)||HistoryWriteOverlaps(write,history_epoch_.output)||
           HistoryWriteOverlaps(write,history_pair_.history)||HistoryWriteOverlaps(write,history_pair_.output))
          return fail("native_history_foreign_copy_overlaps_history");
        for(const auto& [_,pending]:history_pending_targets_)for(const auto& target:pending.targets)
          if(HistoryWriteOverlaps(write,target))return fail("native_history_foreign_copy_overlaps_pending_history");
        for(const auto& [_,candidate]:recordings_)if(candidate.has_history_mark&&!candidate.history_submitted)
          for(const auto& marker:candidate.writes)if(marker.history_variant&&
             (HistoryWriteOverlaps(write,marker.history_input)||HistoryWriteOverlaps(write,{marker.resource,0})))
            return fail("native_history_foreign_copy_overlaps_recorded_history");
        if(writes.size()>=kRecordings*kWritesPerRecording)return fail("native_history_foreign_copy_write_budget");
        writes.push_back(write);
      }
    }
    if(writes.size()>kRecordings*kWritesPerRecording-history_pending_writes_)
      return fail("native_history_foreign_copy_pending_write_budget");
    if(!writes.empty()&&(history_foreign_copies_.size()+history_pending_targets_.size()>=kSelections||history_foreign_ticket_==UINT64_MAX))
      return fail("native_history_foreign_copy_pending_budget");
    for(const auto recording:recordings)State(recording)->history_submitted=true;
    if(writes.empty()){
      if(history_epoch_.foreign_copy_write_free_submits!=UINT64_MAX)++history_epoch_.foreign_copy_write_free_submits;
      return 0; // Complete write-free COPY list, not a resource state certificate.
    }
    const auto ticket=++history_foreign_ticket_;history_pending_writes_+=writes.size();
    history_foreign_copies_.emplace(ticket,ForeignCopyBatch{scope,std::move(writes)});
    history_epoch_.pending_foreign_copy_submits=history_foreign_copies_.size();return ticket;
  }
  void RetireForeignCopyHistory(uint64_t ticket,bool gpu_completed) {
    const auto found=history_foreign_copies_.find(ticket);
    if(!ticket||found==history_foreign_copies_.end()||!gpu_completed){RefuseForeignHistory("native_history_foreign_copy_completion_unproven");return;}
    // FIFO is required per queue; different queues have no inferred order.
    for(const auto& [other,batch]:history_foreign_copies_)if(other<ticket&&batch.scope.queue==found->second.scope.queue){
      RefuseForeignHistory("native_history_foreign_copy_retirement_order");return;}
    history_pending_writes_-=found->second.writes.size();history_foreign_copies_.erase(found);
    history_epoch_.pending_foreign_copy_submits=history_foreign_copies_.size();
    if(!history_epoch_.ordering_lost&&history_epoch_.gpu_retired_foreign_copy_batches!=UINT64_MAX)
      ++history_epoch_.gpu_retired_foreign_copy_batches;
  }
  void RefuseForeignHistory(const char* reason) {
    if(!history_foreign_prestart_unproven_)history_foreign_first_refusal_=reason?reason:"native_history_foreign_copy_unproven";
    history_foreign_prestart_unproven_=true;LoseNativeHistoryOrdering(reason);
  }
  // Separate Execute calls on one owned DIRECT queue provide the ordering
  // boundary. Lists in one Execute may overlap: fold at most one marked list,
  // only after checking every other list against all protected history targets.
  // These are observed write identities, not a GPU-time descriptor certificate.
  // This executes after original forwarding, independently of copy admission.
  void AfterNativeHistorySubmit(std::span<const TextureRecording> recordings,
      TextureSubmitScope scope,bool complete,bool private_work=false) {
    auto batch=StageNativeHistorySubmit(recordings,scope,complete,private_work,false);
    if(batch)CommitNativeHistorySubmit(*batch,false);
  }
  // Freeze journals before a successful Reset can erase their recording state.
  // Deferred batches contribute NO history epoch until an acknowledged native
  // completion fence has retired and every mutable descriptor lease is valid.
  std::optional<NativeHistoryBatch> StageNativeHistorySubmit(std::span<const TextureRecording> recordings,
      TextureSubmitScope scope,bool complete,bool private_work=false,bool deferred=true) {
    if(private_work)return {};
    if(!history_started_) {
      // Remember pre-window executions too: the first history marker cannot
      // make an old already-executed recording fresh without successful Reset.
      for(const auto& r:recordings)if(auto* old=State(r))old->history_submitted=true;
      return {};
    }
    if(!complete||!scope.Valid()) {
      LoseNativeHistoryOrdering(!scope.Valid()?"native_history_owned_DIRECT_scope_unproven":
        "native_history_submit_array_incomplete");
      history_queue_={};return {};
    }
    if(history_queue_.Valid()&&(scope.queue!=history_queue_.queue||
       scope.queue_generation!=history_queue_.queue_generation||
       history_queue_.sequence==std::numeric_limits<uint64_t>::max()||
       scope.sequence!=history_queue_.sequence+1)) {
      LoseNativeHistoryOrdering("native_history_queue_or_submit_sequence_discontinuity");
      history_queue_=scope;return {};
    }
    history_queue_=scope;
    if(recordings.empty())return {}; // complete empty Execute has no writes
    RecordingState* marked=nullptr;
    std::set<uint64_t> commands;
    // Validate the entire array before consuming even the first native pair.
    for(const auto& recording:recordings) {
      auto* state=State(recording);
      if(!state||state->history_submitted||!commands.insert(recording.command).second||
         recording.device!=recordings.front().device) {
        LoseNativeHistoryOrdering("native_history_recording_unknown_or_replayed");return {};
      }
      if(state->unknown_serial) {
        LoseNativeHistoryOrdering(("native_history_unknown_write/"+state->unknown_reason).c_str());return {};
      }
      if(state->write_overflow){LoseNativeHistoryOrdering("native_history_write_journal_overflow");return {};}
      if(state->history_marks_invalid){LoseNativeHistoryOrdering("native_history_selected_marker_invalid");return {};}
      if(state->has_history_mark) {
        if(marked){LoseNativeHistoryOrdering("native_history_multiple_marked_lists_may_overlap");return {};}
        marked=state;
      }
      if(deferred)for(const auto& write:state->writes)
        if(!write.fixed_destination&&!write.history_variant&&
           (!write.descriptor_lease||!write.descriptor_lease->unchanged||!write.descriptor_lease->unchanged())) {
          const auto detail=write.descriptor_lease&&!write.descriptor_lease->refusal.empty()?write.descriptor_lease->refusal+"/":"";
          LoseNativeHistoryOrdering(("native_history_UAV_descriptor_lease_unproven/"+detail+write.reason).c_str());return {};
        }
    }
    if(history_staged_ticket_==UINT64_MAX||history_pending_targets_.size()+history_foreign_copies_.size()>=kSelections){LoseNativeHistoryOrdering("native_history_pending_budget_or_ticket_exhausted");return {};}
    size_t write_count=0;
    for(const auto& recording:recordings)write_count+=State(recording)->writes.size();
    constexpr auto budget=kRecordings*kWritesPerRecording;
    if(write_count>budget-history_pending_writes_){LoseNativeHistoryOrdering("native_history_pending_write_budget");return {};}
    NativeHistoryBatch batch;batch.scope=scope;batch.deferred=deferred;
    std::vector<TextureSnapshotTarget> targets;
    for(const auto& recording:recordings){const auto* state=State(recording);batch.recordings.push_back(*state);
      for(const auto& write:state->writes)if(write.history_variant){targets.push_back(write.history_input);targets.push_back({write.resource,0});}}
    batch.ticket=++history_staged_ticket_;history_pending_targets_.emplace(batch.ticket,PendingTargets{std::move(targets),write_count});
    history_pending_writes_+=write_count;
    history_epoch_.pending_submits=history_pending_targets_.size();
    for(const auto& recording:recordings)State(recording)->history_submitted=true;
    return batch;
  }
  void CommitNativeHistorySubmit(NativeHistoryBatch& batch,bool gpu_completed) {
    if(!batch.ticket||batch.ticket!=history_committed_ticket_+1||!history_pending_targets_.contains(batch.ticket)) {
      LoseNativeHistoryOrdering("native_history_pending_replay_or_order");return;
    }
    history_committed_ticket_=batch.ticket;history_pending_writes_-=history_pending_targets_.at(batch.ticket).writes;
    history_pending_targets_.erase(batch.ticket);batch.ticket=0;
    history_epoch_.pending_submits=history_pending_targets_.size();
    if(batch.deferred&&history_epoch_.ordering_lost)return;
    if(batch.deferred&&(!gpu_completed||!batch.completion_bound)){LoseNativeHistoryOrdering("native_history_GPU_completion_unproven");return;}
    const RecordingState* marked=nullptr;
    for(const auto& state:batch.recordings){if(state.has_history_mark)marked=&state;
      if(batch.deferred)for(const auto& write:state.writes)if(write.descriptor_lease&&
        (!write.descriptor_lease->unchanged||!write.descriptor_lease->unchanged())) {
        LoseNativeHistoryOrdering(("native_history_UAV_descriptor_changed_before_retirement/"+write.reason).c_str());return;
      }}
    if(batch.recordings.size()>1)for(const auto& recording:batch.recordings) {
      const auto* other=&recording;if(other==marked)continue;
      for(const auto& write:other->writes) {
        // A late RTV lookup or shader-visible UAV lookup is not a fixed destination.
        // A fixed destination requires an explicit copy/resolve resource or
        // RTV/DSV identity captured at the consuming bind call. Shader-visible
        // UAV lookups stay unproven even when the current CPU fact is disjoint.
        if(!write.fixed_destination&&!(batch.deferred&&write.descriptor_lease&&write.descriptor_lease->unchanged&&write.descriptor_lease->unchanged())) {
          LoseNativeHistoryOrdering(("native_history_concurrent_write_identity_unproven/"+write.reason).c_str());return;
        }
        bool overlaps=HistoryWriteOverlaps(write,history_epoch_.history)||HistoryWriteOverlaps(write,history_epoch_.output);
        if(marked)for(const auto& selected:marked->writes)if(selected.history_variant)
            overlaps=overlaps||HistoryWriteOverlaps(write,selected.history_input)||
              HistoryWriteOverlaps(write,{selected.resource,0});
        if(overlaps){LoseNativeHistoryOrdering("native_history_concurrent_history_write");return;}
      }
    }
    // An incomplete pair cannot borrow a complementary draw from another
    // submit/recording. No engine frame number is inferred from either token.
    if(batch.deferred&&history_epoch_.gpu_retired_write_batches!=UINT64_MAX)++history_epoch_.gpu_retired_write_batches;
    if(history_pair_.variants)InvalidateNativeHistory("native_history_incomplete_pair_across_submit");
    for(const auto& recording:batch.recordings)for(const auto& write:recording.writes) {
      if(write.history_variant)ConsumeNativeHistoryWrite(write,recording.recording,batch.scope);
      // Only the previous PRODUCT is needed by the next frame. Its old input
      // may be prepared as the next output in this ordered recording/submit.
      // A partial current pair still protects BOTH its read and write targets.
      else if(HistoryWriteOverlaps(write,history_epoch_.output)||
              HistoryWriteOverlaps(write,history_pair_.history)||HistoryWriteOverlaps(write,history_pair_.output))
        InvalidateNativeHistory("native_history_cleared_or_written_outside_selected_pair");
    }
    if(history_pair_.variants)InvalidateNativeHistory("native_history_incomplete_selected_pair");
  }
  void AbandonPendingNativeHistory(const char* reason) {
    if(!history_foreign_copies_.empty())RefuseForeignHistory(reason);
    LoseNativeHistoryOrdering(reason);history_pending_targets_.clear();history_epoch_.pending_submits=0;
    history_pending_writes_=0;
    history_committed_ticket_=history_staged_ticket_;
    history_foreign_copies_.clear();history_epoch_.pending_foreign_copy_submits=0;
  }

 private:
  struct ForeignCopyBatch {TextureSubmitScope scope;std::vector<Write> writes;};
  bool ForeignCopyTouches(TextureSnapshotTarget target)const {
    for(const auto& [_,batch]:history_foreign_copies_)for(const auto& write:batch.writes)
      if(HistoryWriteOverlaps(write,target))return true;return false;
  }
  struct NativePair {
    TextureSnapshotTarget history{},output{};
    uint64_t width=0;uint32_t height=0,variants=0;uint64_t first_selection=0;
  };
  void ConsumeNativeHistoryWrite(const Write& write,TextureRecording recording,TextureSubmitScope scope) {
    const TextureSnapshotTarget output{write.resource,0};
    const bool same_pair=history_pair_.variants&&history_pair_.history==write.history_input&&
      history_pair_.output==output&&history_pair_.width==write.history_width&&history_pair_.height==write.history_height&&
      !(history_pair_.variants&write.history_variant);
    if(history_pair_.variants&&!same_pair)InvalidateNativeHistory("native_history_duplicate_or_mismatched_pair");
    if(!history_pair_.variants) {
      history_pair_={write.history_input,output,write.history_width,write.history_height,write.history_variant,write.history_selection};return;
    }
    history_pair_.variants|=write.history_variant;
    if(history_pair_.variants!=3)return;
    const bool output_generation_known=history_epoch_.history.resource.native!=history_pair_.output.resource.native||
      history_epoch_.history.resource.generation==history_pair_.output.resource.generation;
    const bool linked=!history_epoch_.ordering_lost&&history_epoch_.producer_known&&history_epoch_.output==history_pair_.history&&
      output_generation_known&&history_width_==history_pair_.width&&history_height_==history_pair_.height;
    const auto input_epoch=linked?history_epoch_.completed_epochs:0;
    if(history_epoch_.completed_epochs==std::numeric_limits<uint64_t>::max()) {
      InvalidateNativeHistory("native_history_epoch_exhausted");return;
    }
    ++history_epoch_.completed_epochs;
    if(linked&&history_epoch_.linked_epochs!=std::numeric_limits<uint64_t>::max())++history_epoch_.linked_epochs;
    history_epoch_.producer_known=!history_epoch_.ordering_lost;history_epoch_.last_epoch_linked=linked;history_epoch_.input_epoch=input_epoch;
    history_epoch_.history=history_pair_.history;history_epoch_.output=history_pair_.output;
    history_width_=history_pair_.width;history_height_=history_pair_.height;
    history_epoch_.recording=recording;history_epoch_.submit=scope;
    history_epoch_.first_selection=history_pair_.first_selection;history_epoch_.second_selection=write.history_selection;
    history_epoch_.refusal=history_epoch_.ordering_lost?history_epoch_.ordering_refusal:
      linked?"none":"native_history_first_pair_or_identity_extent_discontinuity";
    history_pair_={};
  }
  struct Selection {
    TextureSnapshotProof proof;uint64_t arm_serial=0;bool refused=false,finalized=false;
  };
  static bool LeaseUnchanged(const Write& write) {
    return write.descriptor_lease&&write.descriptor_lease->unchanged&&write.descriptor_lease->unchanged();
  }
  const RecordingState* ReadState(TextureRecording recording)const {
    auto it=recordings_.find(recording.command);
    return it!=recordings_.end()&&it->second.recording==recording?&it->second:nullptr;
  }
  RecordingState* State(TextureRecording recording) {
    auto it=recordings_.find(recording.command);
    return it!=recordings_.end()&&it->second.recording==recording?&it->second:nullptr;
  }
  static bool HistoryWriteOverlaps(const Write& write,const TextureSnapshotTarget& target) {
    return target.Valid()&&write.resource.native==target.resource.native&&
      (write.resource.generation!=target.resource.generation||write.all_subresources||write.subresource==target.subresource);
  }
  static bool Overlaps(const Write& write,const TextureSnapshotTarget& target) {
    return write.resource==target.resource&&(write.all_subresources||write.subresource==target.subresource);
  }
  static void Refuse(Selection& selection,const char* reason) {
    selection.refused=true;if(selection.proof.refusal.empty())selection.proof.refusal=reason?reason:"texture_snapshot_refused";
  }
  static void ObserveWholeWriteAt(RecordingState& state,TextureIdentity resource,uint64_t serial,const char* reason,
      bool fixed_destination=false) {
    if(!resource.Valid()){state.unknown_serial=serial;state.unknown_reason=reason?reason:"unresolved_texture_write";return;}
    CompactPreviousWrite(state);
    if(state.writes.size()>=kWritesPerRecording){state.write_overflow=true;return;}
    state.writes.push_back({resource,0,true,serial,reason?reason:"texture_whole_resource_write",fixed_destination});
  }
  // Keep the newest write separate until the next write: the caller may still
  // mark it as an exact TAA draw. Older generic writes can share a negative
  // summary only within one marker-free segment and for the identical target,
  // subresource, fixed-destination proof and reason. Preserve the LAST serial:
  // a range spanning a selected snapshot draw still rejects that snapshot.
  static void CompactPreviousWrite(RecordingState& state) {
    if(state.writes.size()<2||state.writes.back().history_variant||state.writes.back().descriptor_lease)return;
    const auto& last=state.writes.back();
    for(size_t i=state.writes.size()-1;i-->0;) {
      auto& prior=state.writes[i];if(prior.history_variant)break;
      if(!prior.descriptor_lease&&prior.resource==last.resource&&prior.subresource==last.subresource&&
         prior.all_subresources==last.all_subresources&&prior.fixed_destination==last.fixed_destination&&prior.reason==last.reason) {
        prior.serial=last.serial;state.writes.pop_back();return;
      }
    }
  }
  std::map<uint64_t,RecordingState> recordings_;
  std::map<uint64_t,Selection> selections_;
  uint64_t next_token_=0;
  bool history_started_=false;
  NativeHistoryEpochStatus history_epoch_{};
  NativePair history_pair_{};
  TextureSubmitScope history_queue_{};
  uint64_t history_staged_ticket_=0,history_committed_ticket_=0;
  std::map<uint64_t,PendingTargets> history_pending_targets_;size_t history_pending_writes_=0;
  std::map<uint64_t,ForeignCopyBatch> history_foreign_copies_;
  std::map<uint64_t,TextureSubmitScope> history_foreign_queues_;
  uint64_t history_foreign_ticket_=0;bool history_foreign_prestart_unproven_=false;
  std::string history_foreign_first_refusal_;
  uint64_t history_width_=0;uint32_t history_height_=0;
};

struct TextureInputAdmission {
  bool valid=false;
  TextureSnapshotTarget target{};
  TextureRecording selected_recording{};
  TextureSubmitScope submit_scope{};
  CopyRestorePlan copy_restore{};
  std::string refusal;
};
inline TextureInputAdmission AdmitTextureInput(const TextureStateProof& state,const TextureSnapshotProof& snapshot) {
  TextureInputAdmission admission;
  admission.target={state.resource,state.subresource};
  admission.selected_recording=state.selected_recording;
  admission.submit_scope=state.submit_scope;
  if(!state.exact_state){admission.refusal=state.refusal.empty()?"texture_state_proof_missing":state.refusal;return admission;}
  if(!snapshot.refusal.empty()||!snapshot.selected_draw_observed||!snapshot.selected_draw_read_only_proven||
     !snapshot.selected_submitted_once||!snapshot.whole_array_covered||!snapshot.selected_queue_scope_proven||
     !snapshot.no_later_or_concurrent_write) {
    admission.refusal=snapshot.refusal.empty()?"texture_snapshot_proof_incomplete":snapshot.refusal;return admission;
  }
  if(state.selected_recording!=snapshot.selected_recording||state.submit_scope!=snapshot.submit_scope||
     !state.selected_queue_scope_proven||!state.submit_scope.Valid()) {
    admission.refusal="texture_state_and_snapshot_submit_scope_mismatch";return admission;
  }
  TextureSnapshotTarget wanted{state.resource,state.subresource};bool found=false;
  for(const auto& target:snapshot.targets)if(target==wanted){found=true;break;}
  if(!found){admission.refusal="texture_state_resource_not_in_snapshot_selection";return admission;}
  admission.copy_restore=PlanLegacyCopyRestore(state);
  if(!admission.copy_restore.Valid()){admission.refusal=admission.copy_restore.refusal;return admission;}
  admission.valid=true;return admission;
}

} // namespace bl3::ngx::private_output
