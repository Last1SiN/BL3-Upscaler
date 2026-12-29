#pragma once
// SDK-free NGX recording boundary for the live addon side. The delayed helper
// DLL supplies an implementation, so including this file never links NVIDIA's
// static SDK into the addon or changes the proven v3 startup boundary.
#include <cmath>
#include <cstdint>

struct ID3D12GraphicsCommandList;
struct ID3D12Resource;

namespace bl3::ngx::private_output {

struct EvaluationFrame {
  ID3D12Resource *color=nullptr,*depth=nullptr,*motion=nullptr,*output=nullptr;
  float jitter_x=0.0f,jitter_y=0.0f;
  float pre_exposure=0.0f,exposure_scale=0.0f,frame_ms=0.0f;
  bool reset=false,jitter_proven=false;
  bool Valid() const {
    return color&&depth&&motion&&output&&color!=depth&&color!=motion&&color!=output&&
      depth!=motion&&depth!=output&&motion!=output&&jitter_proven&&
      std::isfinite(jitter_x)&&std::isfinite(jitter_y)&&
      std::isfinite(pre_exposure)&&pre_exposure>=0.0f&&
      std::isfinite(exposure_scale)&&exposure_scale>=0.0f&&
      std::isfinite(frame_ms)&&frame_ms>=0.0f;
  }
};

// CPU evidence from an addon-owned READBACK heap, never from game resources.
// A successful Map proves bytes were copied after the exact evaluation fence;
// it does not independently prove DLSS quality or scene/HUD lineage.
struct PrivateOutputPixelSample {
  uint64_t fnv1a64=0;
  uint32_t x=0,y=0,width=0,height=0,pixels=0,nonzero_bytes=0;
  bool mapped_after_fence=false;
  bool Valid(uint32_t output_width,uint32_t output_height) const noexcept {
    return mapped_after_fence&&fnv1a64&&pixels&&width&&height&&
      width<=16&&height<=16&&pixels==width*height&&
      x<=output_width&&y<=output_height&&width<=output_width-x&&height<=output_height-y;
  }
};

struct NgxRecordBackend {
  virtual ~NgxRecordBackend()=default;
  // False is fail-closed: the implementation may already have emitted GPU work.
  // Caller must not infer resource state, completion or safe cleanup from it.
  virtual bool Record(ID3D12GraphicsCommandList*,uint64_t recording_generation,const EvaluationFrame&) noexcept=0;
};

} // namespace bl3::ngx::private_output
