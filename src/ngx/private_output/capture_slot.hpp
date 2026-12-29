#pragma once
// Lifetime/order core only. Native adapters must issue/observe actual copies,
// post-Execute receipts and successful Signal calls. ReShade execute callbacks
// alone cannot call CopiesSubmitted. No inferred barrier states or GPU calls.
#include <cstdint>
#include <limits>

namespace bl3::ngx::private_output {
struct Recording {
  uint64_t command=0,generation=0;
  bool Valid() const {return command && generation;}
  bool operator==(const Recording&) const=default;
};
struct Submission {
  uint64_t queue=0,queue_generation=0,sequence=0;
  bool Valid() const {return queue && queue_generation && sequence;}
};
enum class SlotPhase {free,copy_recorded,copy_submitted,evaluation_submitted,quarantined};
class CaptureSlot {
 public:
  CaptureSlot()=default;
  CaptureSlot(const CaptureSlot&)=delete;CaptureSlot& operator=(const CaptureSlot&)=delete;
  bool Reserve(Recording copy,const Submission& producer,uint64_t view_generation) {
    if(phase_!=SlotPhase::free || !copy.Valid() || !producer.Valid() || !view_generation ||
      (copy.command==last_recording_.command && copy.generation<=last_recording_.generation) ||
      (producer.queue==last_.queue && producer.queue_generation==last_.queue_generation && producer.sequence<=last_.sequence))return false;
    copy_=copy;producer_=producer;view_=view_generation;phase_=SlotPhase::copy_recorded;return true;
  }
  bool CopiesSubmitted(Recording copy,const Submission& receipt) {
    if(phase_!=SlotPhase::copy_recorded || copy!=copy_ || !receipt.Valid() ||
      receipt.queue!=producer_.queue || receipt.queue_generation!=producer_.queue_generation ||
      receipt.sequence<=producer_.sequence)return false;
    copied_=receipt;phase_=SlotPhase::copy_submitted;return true;
  }
  bool CancelBeforeSubmit(Recording copy) {
    if(phase_!=SlotPhase::copy_recorded||copy!=copy_)return false;
    copy_={};producer_={};view_=0;phase_=SlotPhase::free;return true;
  }
  bool BeginEvaluation(Recording evaluation,uint64_t view_generation) {
    if(phase_!=SlotPhase::copy_submitted||!evaluation.Valid()||view_generation!=view_||eval_.Valid())return false;
    eval_=evaluation;return true;
  }
  bool EvaluationSubmitted(Recording evaluation,const Submission& receipt,uint64_t view_generation,
                           uint64_t fence,uint64_t fence_generation,uint64_t value) {
    if(phase_!=SlotPhase::copy_submitted||evaluation!=eval_||view_generation!=view_||!receipt.Valid()||
      receipt.queue!=copied_.queue||receipt.queue_generation!=copied_.queue_generation||receipt.sequence<=copied_.sequence||
      !fence||!fence_generation||!value||value==std::numeric_limits<uint64_t>::max())return false;
    evaluated_=receipt;fence_=fence;fence_generation_=fence_generation;value_=value;phase_=SlotPhase::evaluation_submitted;return true;
  }
  bool Retire(uint64_t fence,uint64_t fence_generation,uint64_t completed) {
    if(phase_!=SlotPhase::evaluation_submitted || fence!=fence_ || fence_generation!=fence_generation_ ||
      completed==std::numeric_limits<uint64_t>::max() || completed<value_)return false;
    last_recording_=copy_;last_=evaluated_;copy_={};eval_={};producer_={};copied_={};evaluated_={};view_=0;fence_=0;fence_generation_=0;value_=0;
    phase_=SlotPhase::free;return true;
  }
  // Unknown native submission, fence failure, device loss, queue destruction,
  // ambiguous view or canceled recording retains the slot/resources. The owner
  // cannot recycle them by advancing a frame counter or merely closing a list.
  void Quarantine() {if(phase_!=SlotPhase::free)phase_=SlotPhase::quarantined;}
  SlotPhase Phase() const {return phase_;}
 private:
  SlotPhase phase_=SlotPhase::free;Recording copy_,eval_,last_recording_;Submission producer_,copied_,evaluated_,last_;
  uint64_t view_=0,fence_=0,fence_generation_=0,value_=0;
};
} // namespace bl3::ngx::private_output
