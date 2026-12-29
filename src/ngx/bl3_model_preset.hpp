#pragma once
#include "runtime_api.hpp"
#include <string_view>

namespace bl3::ngx::private_output {
enum class ModelHint : unsigned { automatic, m, l, k };

// Adapter names guide model choice only. NGX capability checks are authoritative.
struct AdapterPolicy {
  bool nvidia{},legacy_rtx{},allow_int8{};
  static constexpr AdapterPolicy Detect(unsigned vendor,std::wstring_view name,unsigned shader,unsigned /*device*/=0){
    const bool nv=vendor==0x10de;
    const auto has=[&](std::wstring_view part){return name.find(part)!=name.npos;};
    return {nv&&!has(L"GTX")&&!has(L"GeForce GT "),
      nv&&(has(L"RTX 20")||has(L"RTX 30")||has(L"RTX A")||has(L"Quadro RTX")||has(L"TITAN RTX")),
      nv&&shader>=0x66&&has(L"RTX ")};
  }
  constexpr ModelHint Hint(ModelHint requested)const{
    return legacy_rtx&&requested==ModelHint::automatic?ModelHint::k:requested;
  }
};
static_assert(AdapterPolicy::Detect(0x10de,L"GeForce RTX 2080",0x66).Hint(ModelHint::automatic)==ModelHint::k);
static_assert(AdapterPolicy::Detect(0x10de,L"GeForce RTX 3080",0x66).Hint(ModelHint::l)==ModelHint::l);
static_assert(!AdapterPolicy::Detect(0x10de,L"GeForce GTX 1660",0x66).nvidia);
static_assert(!AdapterPolicy::Detect(0x1002,L"Radeon RX 7900",0x66).allow_int8);
static_assert(!AdapterPolicy::Detect(0x10de,L"RTX 5070 Ti",0x65,0x2c05).allow_int8);

static_assert(AdapterPolicy::Detect(0x10de,L"GeForce RTX 5070 Ti",0x66,0x2c05).allow_int8);
static_assert(AdapterPolicy::Detect(0x10de,L"RTX 5070 Ti Laptop GPU",0x66,0x2c58).allow_int8);
static_assert(!AdapterPolicy::Detect(0x1002,L"RTX 5070 Ti",0x66,0x2c05).allow_int8);
static_assert(!AdapterPolicy::Detect(0x10de,L"RTX 4070 Ti",0x66).legacy_rtx);

static_assert(AdapterPolicy::Detect(0x10de,L"GeForce RTX 2080",0x66).allow_int8);
static_assert(AdapterPolicy::Detect(0x10de,L"GeForce RTX 3080",0x66).allow_int8);
static_assert(AdapterPolicy::Detect(0x10de,L"GeForce RTX 4090",0x66).allow_int8);
static_assert(!AdapterPolicy::Detect(0x10de,L"GeForce GTX 1080",0x66).allow_int8);

// Shared by the panel and NGX. Game scale uses the actual feature quality.
constexpr ModelHint AutomaticPreset(RuntimeQuality quality) noexcept {
  switch(quality){
    case RuntimeQuality::max_performance:return ModelHint::m;
    case RuntimeQuality::ultra_performance:return ModelHint::l;
    default:return ModelHint::k;
  }
}
} // namespace bl3::ngx::private_output
