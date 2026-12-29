#pragma once
#include <nvsdk_ngx.h>
#include <cstdint>

namespace bl3::ngx {
// A bounded SDK probe. No feature, command list, texture or rendering call exists.
struct Backend {
  virtual ~Backend() = default;
  virtual NVSDK_NGX_Result Init(ID3D12Device*,const wchar_t*,const wchar_t*) noexcept=0;
  virtual NVSDK_NGX_Result Capabilities(NVSDK_NGX_Parameter**) noexcept=0;
  virtual NVSDK_NGX_Result Get(NVSDK_NGX_Parameter*,const char*,int*) noexcept=0;
  virtual NVSDK_NGX_Result Destroy(NVSDK_NGX_Parameter*) noexcept=0;
  virtual NVSDK_NGX_Result Shutdown(ID3D12Device*) noexcept=0;
};
struct Value {NVSDK_NGX_Result result=NVSDK_NGX_Result_Fail;int value=0;bool known=false;};
struct Status {
  uint64_t attempts=0,native_device=0;
  NVSDK_NGX_Result init=NVSDK_NGX_Result_Fail,capabilities=NVSDK_NGX_Result_Fail;
  NVSDK_NGX_Result destroy=NVSDK_NGX_Result_Fail,shutdown=NVSDK_NGX_Result_Fail;
  Value available,needs_driver,minimum_major,minimum_minor,feature_init;
  bool init_called=false,capabilities_called=false,destroy_called=false,shutdown_called=false;
  bool cleanup_ok=false,supported=false,cleanup_debt=false;
};
class Probe {
 public:
  explicit Probe(Backend& backend):backend_(backend){}
  Status Run(ID3D12Device* device,const wchar_t* cache,const wchar_t* features) {
    // Failed cleanup prevents reinitializing over SDK state whose ownership is uncertain.
    if(status_.cleanup_debt || !device || !cache || !*cache || !features || !*features)return status_;
    const auto attempt=status_.attempts+1;status_={};status_.attempts=attempt;
    status_.native_device=reinterpret_cast<uint64_t>(device);status_.init_called=true;
    status_.init=backend_.Init(device,cache,features);
    if(!NVSDK_NGX_SUCCEED(status_.init))return status_;
    NVSDK_NGX_Parameter* parameters=nullptr;status_.capabilities_called=true;
    status_.capabilities=backend_.Capabilities(&parameters);
    if(NVSDK_NGX_SUCCEED(status_.capabilities) && parameters) {
      Query(parameters,NVSDK_NGX_Parameter_SuperSampling_Available,status_.available);
      Query(parameters,NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver,status_.needs_driver);
      Query(parameters,NVSDK_NGX_Parameter_SuperSampling_MinDriverVersionMajor,status_.minimum_major);
      Query(parameters,NVSDK_NGX_Parameter_SuperSampling_MinDriverVersionMinor,status_.minimum_minor);
      Query(parameters,NVSDK_NGX_Parameter_SuperSampling_FeatureInitResult,status_.feature_init);
    }
    // A returned SDK-owned parameter map is destroyed before the owned device instance.
    if(parameters) {status_.destroy_called=true;status_.destroy=backend_.Destroy(parameters);}
    status_.shutdown_called=true;status_.shutdown=backend_.Shutdown(device);
    status_.cleanup_ok=NVSDK_NGX_SUCCEED(status_.shutdown) &&
      (!status_.destroy_called || NVSDK_NGX_SUCCEED(status_.destroy));
    status_.cleanup_debt=!status_.cleanup_ok;
    status_.supported=NVSDK_NGX_SUCCEED(status_.capabilities) && parameters &&
      status_.available.known && status_.available.value==1 &&
      (!status_.needs_driver.known || status_.needs_driver.value==0) && status_.cleanup_ok;
    return status_;
  }
  const Status& Snapshot() const {return status_;}
 private:
  void Query(NVSDK_NGX_Parameter* parameters,const char* key,Value& value) {
    value.result=backend_.Get(parameters,key,&value.value);value.known=NVSDK_NGX_SUCCEED(value.result);
  }
  Backend& backend_;Status status_;
};
} // namespace bl3::ngx
