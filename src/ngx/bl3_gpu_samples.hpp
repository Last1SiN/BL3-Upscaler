#pragma once
#include <array>
#include <atomic>
#include <cstdint>

namespace bl3::ngx {
// One producer (RHI), one consumer (panel). Never block the render thread.
// Only accept completed GPU samples from the current measurement interval.
struct GpuSamples {
  struct Totals {std::array<uint64_t,3> ns{}; unsigned count{};};
  std::atomic<unsigned> epoch{};
  std::atomic_flag lock{};
  Totals totals{};
  unsigned next{};
  void Add(unsigned id,const std::array<uint64_t,3>& sample) noexcept {
    if(!id||lock.test_and_set(std::memory_order_acquire))return;
    if(epoch.load()==id){
      for(size_t i=0;i<3;i++)totals.ns[i]+=sample[i];
      ++totals.count;
    }
    lock.clear(std::memory_order_release);
  }
  Totals Rotate(bool enable) noexcept {
    while(lock.test_and_set(std::memory_order_acquire)){}
    const auto old=totals;
    totals={};
    if(enable&&++next==0)++next;
    epoch.store(enable?next:0);
    lock.clear(std::memory_order_release);
    return old;
  }
};
}
