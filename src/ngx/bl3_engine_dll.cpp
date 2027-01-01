#include <windows.h>
#include <share.h>
#include <bcrypt.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <intrin.h>
#include <wrl/client.h>
#include <MinHook.h>
#include "bl3_no_aa_graph.hpp"
#include "bl3_live_session.hpp"
#include "bl3_panel.hpp"
#include "bl3_scene_queue.hpp"
#include "bl3_scene_recovery.hpp"

#include <atomic>
#include <cwchar>
#include <memory>

#include "bl3_taau_engine_entry.hpp"
#include "bl3_engine_evaluation.hpp"
#include "bl3_engine_present.hpp"
#include <bit>
#include <cstdio>
#include <filesystem>

namespace {

using namespace bl3::ngx;
bool ReadImage(uintptr_t address,void* data,size_t size) noexcept {
  SIZE_T copied=0;
  return address&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(address),data,size,&copied)&&copied==size;
}

// Graph walks perform hundreds of in-process reads per packet. Keep the
// exception boundary around only the unaligned load, never engine callbacks.
__declspec(noinline) bool LocalWord(uintptr_t address,uintptr_t* result) noexcept {
  if(address<65536||address>UINTPTR_MAX-sizeof(*result))return false;
  __try {
    std::memcpy(result,reinterpret_cast<const void*>(address),sizeof(*result));
    return true;
  } __except((GetExceptionCode()==EXCEPTION_ACCESS_VIOLATION||
              GetExceptionCode()==EXCEPTION_IN_PAGE_ERROR)?EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH) {
    return false;
  }
}
std::optional<uintptr_t> ReadWord(uintptr_t address) noexcept {
  uintptr_t result;
  if(!LocalWord(address,&result))return {};
  return result;
}

bool Writable(uintptr_t address,size_t size) noexcept {
  MEMORY_BASIC_INFORMATION page{};
  if(!VirtualQuery(reinterpret_cast<const void*>(address),&page,sizeof(page))||
     page.State!=MEM_COMMIT||page.Protect!=PAGE_READWRITE)return false;
  const auto offset=address-reinterpret_cast<uintptr_t>(page.BaseAddress);
  return offset<page.RegionSize&&size<=page.RegionSize-offset;
}

bool DigestMatches(const std::array<unsigned char,32>& hash,std::string_view expected) noexcept {
  if(expected.size()!=hash.size()*2)return false;
  constexpr std::string_view hex="0123456789abcdef";
  for(size_t i=0;i<hash.size();++i)
    if(expected[2*i]!=hex[hash[i]>>4]||expected[2*i+1]!=hex[hash[i]&15])return false;
  return true;
}

bool HashMatches(BCRYPT_ALG_HANDLE alg,unsigned char* data,uint32_t size,std::string_view expected) noexcept {
  std::array<unsigned char,32> hash;
  return BCryptHash(alg,nullptr,0,data,size,hash.data(),ULONG(hash.size()))>=0&&DigestMatches(hash,expected);
}

constexpr uint32_t extent_rva=0x1cdfe80,extent_size=0x317;
constexpr std::string_view extent_hash="b07b3b90c8b15051cf7cf6f2353ec0cf2714eb0f6262aa6b01d4aa4ae8295e09";
bool MatchesImage(BCRYPT_ALG_HANDLE alg,uintptr_t site,uint32_t size,std::string_view expected) noexcept {
  std::array<unsigned char,1024> bytes;
  static_assert(extent_size<=bytes.size());
  return size&&size<=bytes.size()&&ReadImage(site,bytes.data(),size)&&HashMatches(alg,bytes.data(),size,expected);
}

using PacketCall=void (*)(uintptr_t,uintptr_t,uintptr_t);
std::atomic<bool> movie_observed{};

namespace fs=std::filesystem;
extern "C" IMAGE_DOS_HEADER __ImageBase;

#ifndef BL3_EMBED_SHADERS
bool ReadAsset(const fs::path& path,unsigned char* data,DWORD size,std::string_view hash) {
  const auto file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
  if(file==INVALID_HANDLE_VALUE)return false;
  LARGE_INTEGER length{};
  DWORD got=0;
  const bool ok=GetFileSizeEx(file,&length)&&length.QuadPart==size&&
    ReadFile(file,data,size,&got,nullptr)&&got==size;
  CloseHandle(file);
  return ok&&HashMatches(BCRYPT_SHA256_ALG_HANDLE,data,size,hash);
}

#endif

// Release packages keep shader code inside the plugin. Development builds
// without compiled resources use the same validated loose files.
bool ReadShader([[maybe_unused]] unsigned id,[[maybe_unused]] const fs::path& path,unsigned char* data,DWORD size,std::string_view hash) {
#ifdef BL3_EMBED_SHADERS
  const auto module=reinterpret_cast<HMODULE>(&__ImageBase);
  const auto entry=FindResourceW(module,MAKEINTRESOURCEW(id),MAKEINTRESOURCEW(10));
  if(!entry||SizeofResource(module,entry)!=size)return false;
  const auto resource=LoadResource(module,entry);
  const auto bytes=resource?LockResource(resource):nullptr;
  if(!bytes)return false;
  std::memcpy(data,bytes,size);
  return HashMatches(BCRYPT_SHA256_ALG_HANDLE,data,size,hash);
#else
  return ReadAsset(path,data,size,hash);
#endif
}

#ifdef BL3_STANDALONE
#include "bl3_embedded_runtime.hpp"
#endif
// Bounded AA-off early scene publication.
// Keep callbacks valid until process exit, including during hook removal.
namespace noaa {
extern "C" {
  void Bl3ProjectionJoin();
  void* Bl3ProjectionOriginal=nullptr;
}
using Graph=Bl3NoAaGraph;
constexpr bool async_scene=true;
Graph::PendingScene outstanding;
Graph::SceneStart scene_start;
std::atomic<bool> native_aa_seen{};
std::atomic<unsigned> skipped_markers{};
std::array<unsigned,5> skipped_stage{};
std::atomic<unsigned> retained{},released_refs{},backpressure{},in_place_frames{},in_place_returns{};
std::atomic<unsigned> last_packet{},order_errors{},replays{};

using Build=uintptr_t(*)(uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
using Init=uintptr_t(*)(uintptr_t,uintptr_t,uintptr_t,uintptr_t);
using Process=uintptr_t(*)(uintptr_t,uintptr_t);
std::atomic<Build> build{};
std::atomic<Init> init{};
std::atomic<Process> compose_process{},material_process{},tone_main{},tone_alt{},alias_a{},alias_b{};
std::atomic<bool> armed{};
uintptr_t image_base{};
// Read the same playback state as the pinned MoviePlayer IsMovieCurrentlyPlaying
// implementation. The object owns an interface at +0x10. Never follow or
// modify the synchronization object itself, which can disappear at movie end.
bool movie_layout{};
bool PlayingMovie() noexcept {
  if(!movie_layout)return false;
  const auto player=ReadWord(image_base+0x6acc600).value_or(0);
  return player>=65536&&player<0x00007fffffffe000ULL&&
    ReadWord(player+0x10)==image_base+0x4f652e0&&
    ReadWord(player+0xa0).value_or(0)!=0;
}
struct Row {
  uint64_t aa{},origin{},end{},jitter{},projection{},state{};
  std::array<uint64_t,3> extent{},metadata{};
  unsigned initialized{},valid{},bound{},texture_mask{},object_mask{};
  uint64_t unscaled{},unscaled_origin{};
  std::array<uintptr_t,3> objects{},native{};
  EngineEvaluation::SceneInputs data{};
  bool decoded{},queued{},view_read{},dispatched{},published{},consumed{};
  uintptr_t producer{},output{},execution{};
  uint64_t command_rva{},prior_size{};
  unsigned publication_stage{};
  Graph::Route route{};
  bool seeded{};
  bool planned{},toned{},restored{};
  unsigned forwarded{},returned{};
  uint64_t tone_input{},tone_target{},tone_before{},tone_users{},tone_bound{};
  Graph::SceneEdge edge{};
  uintptr_t composed{},desc{},candidate_table{},source_extent{},color_ref{};
  uintptr_t pending_alias{},scene_owner{},scene_pool{};
  unsigned boundary{};
  uintptr_t tone_chain[10]{},blocked_pass{};
  unsigned scene_format{};
  bool sample_ok{};
  uintptr_t velocity_pool{},depth_ref{},motion_ref{};
};
using Ticket=Graph::LiveTicket;
struct Slot { Row row; std::atomic<bool> ready{}; Ticket ticket; };
std::array<Slot,Ticket::capacity> slots{};
std::atomic<unsigned> cursor{},published_frames{},ring_busy{};
struct Scope {Row* row;uintptr_t view;unsigned index{},token{};};
thread_local Scope current{};
uint64_t Word(uintptr_t p) noexcept {return ReadWord(p).value_or(UINT64_MAX);}
// The render thread holds COM references across the marker. Only the RHI
// consumer transfers them to a private, fence-retired evaluation slot.
struct Recording {
  uintptr_t destination{},resource{};
  uint32_t destination_state=UINT32_MAX;
  std::array<uintptr_t,3> objects{};
  std::atomic<unsigned> phase{};
  EngineEvaluation::Textures inputs{};
  Bl3SceneQueue::States states{UINT32_MAX,UINT32_MAX,UINT32_MAX};
  bool direct{},flushed{},drained{},entered_prepare{};
  LARGE_INTEGER begin{},end{},flush_begin{},flush_end{},enter{},leave{},seed_begin{};
  LONGLONG plan_ticks{};
  unsigned step{},progress{};
};
std::array<Recording,slots.size()> recordings{};
std::array<Graph::SpatialSeed,slots.size()> seeds_by_slot{};
std::atomic<bool> sampling_done{},render_retired{},no_scene{};
private_output::DeviceRuntime* runtime_device=nullptr;
FsrApi fsr_api;
FsrWarmup* fsr_warm=nullptr; // Process lifetime, like runtime_device.
// Publish a complete choice before enabling viewport changes or jitter.
std::atomic<bool> route_ready{};
std::atomic<ID3D12Device*> scene_device{};
bool fsr_active=false;
private_output::AdapterPolicy Identify(ID3D12Device* device,FILE* out,Bl3Panel* ui=nullptr){
  Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
  Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
  DXGI_ADAPTER_DESC1 desc{};
  const auto dxgi=GetModuleHandleW(L"dxgi.dll");
  const auto create=dxgi?std::bit_cast<decltype(&CreateDXGIFactory1)>(GetProcAddress(dxgi,"CreateDXGIFactory1")):nullptr;
  if(!create||FAILED(create(IID_PPV_ARGS(&factory)))||
     FAILED(factory->EnumAdapterByLuid(device->GetAdapterLuid(),IID_PPV_ARGS(&adapter)))||
     FAILED(adapter->GetDesc1(&desc))){
    if(ui)ui->Adapter(L"Unknown GPU",device->GetAdapterLuid());
    Bl3LiveSession::Log(out,"%s","adapter=unknown use SDK availability\n");
    return {true,false,false};
  }
  D3D12_FEATURE_DATA_SHADER_MODEL sm{D3D_SHADER_MODEL_6_6};
  const unsigned shader=SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL,&sm,sizeof sm))?
    unsigned(sm.HighestShaderModel):0;
  if(ui){
    ui->Adapter(desc.Description,desc.AdapterLuid);
    LARGE_INTEGER driver{};
    const auto hr=adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice),&driver);
    if(SUCCEEDED(hr))
      Bl3LiveSession::Log(out,"DXGI driver=%u.%u.%u.%u VRAM=%llu MiB\n",
        unsigned(HIWORD(driver.HighPart)),unsigned(LOWORD(driver.HighPart)),
        unsigned(HIWORD(driver.LowPart)),unsigned(LOWORD(driver.LowPart)),
        static_cast<unsigned long long>(desc.DedicatedVideoMemory>>20));
    else Bl3LiveSession::Log(out,"DXGI driver query hr=0x%08lx\n",static_cast<unsigned long>(hr));
  }
  auto policy=private_output::AdapterPolicy::Detect(desc.VendorId,desc.Description,shader,desc.DeviceId);
  Bl3LiveSession::Log(out,"adapter=%04x:%04x sm66=%u legacy=%u int8=%u name=%ls\n",desc.VendorId,desc.DeviceId,
    unsigned(shader>=0x66),unsigned(policy.legacy_rtx),unsigned(policy.allow_int8),desc.Description);
  return policy;
}
fs::path tensor_root;
// Match the D3D12 adapter, including on hybrid laptops. No CUDA context is created.
unsigned TensorArchitecture(LUID adapter){
  static const auto lib=LoadLibraryExW(L"nvcuda.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
  if(!lib)return 0;
  const auto cuda_init=std::bit_cast<int(*)(unsigned)>(GetProcAddress(lib,"cuInit"));
  const auto count=std::bit_cast<int(*)(int*)>(GetProcAddress(lib,"cuDeviceGetCount"));
  const auto get=std::bit_cast<int(*)(int*,int)>(GetProcAddress(lib,"cuDeviceGet"));
  const auto luid=std::bit_cast<int(*)(char*,unsigned*,int)>(GetProcAddress(lib,"cuDeviceGetLuid"));
  const auto attr=std::bit_cast<int(*)(int*,int,int)>(GetProcAddress(lib,"cuDeviceGetAttribute"));
  int n=0;
  if(!cuda_init||!count||!get||!luid||!attr||cuda_init(0)||count(&n))return 0;
  for(int i=0;i<n;++i){
    int dev=0,major=0,minor=0;
    LUID id{};
    unsigned mask=0;
    if(get(&dev,i)||luid(reinterpret_cast<char*>(&id),&mask,dev)||std::memcmp(&id,&adapter,sizeof id))continue;
    if(attr(&major,75,dev)||attr(&minor,76,dev))return 0;
    return unsigned(major*10+minor);
  }
  return 0;
}
bool LoadTensor(LUID adapter,unsigned height,unsigned char* data,unsigned& size){
  const auto sm=TensorArchitecture(adapter);
#ifdef BL3_STANDALONE
  struct Pack {unsigned sm,height,id,size;const char* hash;};
  static constexpr Pack packs[]={
    {86,1080,107,187920,"eab390972946d1f162dd5b853ca569c2b9929dc0639516982f281b3e6a30c7ff"},
    {86,2160,108,188304,"e06c0d2affd4db7cd936a56592fdd9b4b04bacfa4692cae68397c571e481616f"},
    {89,1080,109,187920,"6163f3aa9e6cd740e54d3907b4842e3261f2f3db42d4399d0071a3f4b579f8a5"},
    {89,2160,110,188304,"8af873914daa0dcc867e9ba8cca4698330387bef4afed622df757cd686d92f1c"},
  };
  for(const auto& pack:packs)if(sm==pack.sm&&height==pack.height&&pack.size<=size){
    size=pack.size;
    return ReadShader(pack.id,{},data,size,pack.hash);
  }
#endif
  if(sm!=120)return false;
  const bool is1080=height==1080;
  return ReadShader(is1080?103:104,tensor_root/(is1080?L"full-1080.bin":L"full-2160.bin"),data,size,
    is1080?"45a85c5c7e6dc2d957b30161ceaeaf1145a84223029b8e66fd87d0b05463eafc":
          "1cd50085b2e690e621e664f3959769592a704b987b963d7754970caa8fb458c5");
}
// Keep the verified file open without write/delete sharing through LoadLibrary.
// Stream its digest instead of allocating a second copy of the AMD runtime.
bool VerifiedProvider(HANDLE file) noexcept {
  LARGE_INTEGER length{};
  if(!GetFileSizeEx(file,&length)||length.QuadPart!=57664272)return false;
  auto block=std::unique_ptr<unsigned char[]>(new(std::nothrow) unsigned char[65536]);
  BCRYPT_HASH_HANDLE state=nullptr;
  if(!block||BCryptCreateHash(BCRYPT_SHA256_ALG_HANDLE,&state,nullptr,0,nullptr,0,0)<0)return false;
  DWORD left=length.LowPart;
  while(left){
    const DWORD count=std::min<DWORD>(left,65536);
    DWORD got=0;
    if(!ReadFile(file,block.get(),count,&got,nullptr)||got!=count||
       BCryptHashData(state,block.get(),got,0)<0)break;
    left-=got;
  }
  std::array<unsigned char,32> hash{};
  const bool ok=!left&&BCryptFinishHash(state,hash.data(),ULONG(hash.size()),0)>=0&&
    DigestMatches(hash,"aad4fccccb29084a655f9a4f9f613bd22c8c03fb4a0f8840148cc6543b4ccace");
  BCryptDestroyHash(state);
  return ok;
}
bool LoadFsr(const fs::path& root){
  if(fsr_api.create)return true;
  const auto dll=root/L"BL3Upscaler-runtime"/L"amd_fidelityfx_upscaler_dx12.dll";
  const auto file=CreateFileW(dll.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr);
  if(file==INVALID_HANDLE_VALUE)return false;
  const bool ok=VerifiedProvider(file)&&fsr_api.Load(dll.c_str());
  CloseHandle(file);
  if(ok){tensor_root=dll.parent_path();fsr_api.tensor_load=LoadTensor;}
  return ok;
}
Bl3SceneFrame::Shift SceneShift(unsigned index,uint64_t active,uint64_t display){
  const Bl3SceneFrame::Size size{uint32_t(active),uint32_t(active>>32)};
  return fsr_active?Bl3SceneFrame::FsrSample(index,size,uint32_t(display)):Bl3SceneFrame::Sample(index,size);
}
std::atomic<bool> stock_scene{};
std::atomic<unsigned> stock_reads{},viewport_stalls{};
using FractionGetter=float(*)();
std::atomic<FractionGetter> fraction_original{};
std::atomic<unsigned> requested_mode{},fraction_hits{};
std::atomic<uint64_t> observed_input{},observed_display{};
float ViewportFraction() {
  const auto stock=fraction_original.load()();
  const bool selected=armed.load()&&reinterpret_cast<uintptr_t>(_ReturnAddress())==image_base+Graph::kViewportReturn&&
    route_ready.load();
  if(selected&&PlayingMovie())return stock;
  // Other views can query the viewport without building the world.
  static thread_local unsigned last_build=0,repeat=0;
  if(selected){
    const auto frame=cursor.load(std::memory_order_relaxed);
    repeat=last_build==frame?(std::min)(repeat+1,4u):0;
    last_build=frame;
  }
  // Latch the pause until the render thread has validated a new graph.
  if(selected&&repeat>=4&&!stock_scene.exchange(true))++viewport_stalls;
  if(selected&&stock_scene.load()){
    ++stock_reads;
    return stock;
  }
  if(selected)++fraction_hits;
  return Bl3LiveSession::Fraction(stock,requested_mode.load(),selected);
}
// Keep the main viewport allocation large enough for the native loading
// capture. Shrinking it with the DLSS view rectangle forces a reallocation
// during the first Vault capture and invalidates the cached scene renderer.
// UE quantizes this size in the caller, independently of the active view.
using ExtentFn=uintptr_t(*)(uintptr_t,uintptr_t,uintptr_t);
std::atomic<ExtentFn> extent_original{};
uintptr_t OnSceneExtent(uintptr_t targets,uintptr_t out,uintptr_t family){
  const auto result=extent_original.load()(targets,out,family);
  // The scene manager is shared by the world and auxiliary views. A
  // per-view guard lets a secondary capture shrink the same allocation on
  // each frame. Keep the floor on this manager only, never on a private one.
  if(result!=out||!out||!armed.load()||!route_ready.load()||
     reinterpret_cast<uintptr_t>(_ReturnAddress())!=image_base+0x1cda62d||
     targets!=image_base+0x6a61f30)return result;
  const auto display=observed_display.load();
  if(!display||requested_mode.load()<=1)return result;
  const auto size=Word(out);
  const auto allocation=Bl3LiveSession::Allocation(size,display);
  if(allocation!=size)std::memcpy(reinterpret_cast<void*>(out),&allocation,sizeof allocation);
  return result;
}

// Marker generations never restart. The render thread tracks the last
// empty poll too, so no old RHI callback can enter a fresh stream.
unsigned cycle_base{};
std::optional<unsigned> drain_slot;
// Single-producer gate: true once an NGX evaluation has fenced out. While true,
// the native-TAA seed (backup upscale) is skipped so each frame has one writer.
std::atomic<bool> ngx_ok{};
using Model=private_output::ModelHint;
struct PrivateRun {
  PrivateRun(Model hint,FsrModel model):stream(hint,runtime_device,fsr_active?&fsr_api:nullptr,model){}
  EngineStream stream;
  std::array<std::unique_ptr<EngineEvaluation>,4> owners{};
  unsigned head{},pending{},submitted{},completed{},resets{};
  std::unique_ptr<SceneRecovery> recovery;
  unsigned recovered{},retired{};
  bool reset_after_recovery{};
  uint32_t previous{};
  uintptr_t view_state{};
  bool direct_input{};
  bool blocked{},closed{};
  bool Poll(bool drain) {
    while(pending) {
      auto& first=owners[head];
      if(!first->Finish())break;
      ngx_ok.store(true,std::memory_order_relaxed);
      ++completed;
      --pending;
      head=(head+1)%4;
    }
    if(recovery&&recovery->Complete()){++retired;recovery.reset();}
    if(!closed&&!pending&&!blocked&&!recovery&&drain) {
      for(auto& owner:owners)if(owner&&!owner->Retire()){blocked=true;return false;}
      if(!stream.Close()){blocked=true;return false;}
      for(auto& owner:owners)owner.reset();
      closed=true;
    }
    return !blocked&&!closed&&pending<4;
  }
};
PrivateRun* batch_run=nullptr;
using PoolGraph=Bl3TaauGraphBoundary;
std::optional<PoolGraph> pool_layout;
// Kept off the static destructor path. Only the creating render thread
// can drop the engine reference after RHI completion and stream closure.
struct ScenePool {
  std::atomic<DWORD> thread{};
  std::optional<PoolGraph::PooledLease> lease;
  std::atomic<unsigned> stage{};
  std::atomic<uint64_t> shape{},flags{};
  std::atomic<unsigned> native_returns{},commits{};
  std::atomic<uint32_t> state{UINT32_MAX};
};
ScenePool* output_pool=nullptr;
std::atomic_flag running=ATOMIC_FLAG_INIT;
std::atomic<unsigned> submitted{},completed{},resets{},closed{},failed{};
std::array<uint8_t,3532> shader{};
std::array<uint8_t,1676> recovery_shader{};
std::wstring cache_path,feature_path;
// Arm from an observed primary graph, never from a menu or shadow view
// guessed solely by resolution. A failed sample is not retried on other views.
struct Sampling {
  uintptr_t state{},view{};
  uint64_t active{},display{};
  unsigned next{},pending{};
};
thread_local Sampling sampling;
std::atomic<unsigned> suspended_views{},early_drains{};
std::atomic<unsigned> shifted{},projection_refused{},unmatched{};
// Diagnostic snapshot of the first sampling rejection (written once, read by the report).
uint64_t sampling_fail_jitter{},sampling_fail_projection{};
uintptr_t sampling_fail_state{},sampling_fail_rstate{};
unsigned sampling_fail_decoded{},sampling_fail_index{};
float sampling_fail_exp_px[2]{},sampling_fail_exp_clip[2]{},sampling_fail_frm[2]{};
extern "C" void Bl3ApplyProjection(uintptr_t view,uintptr_t matrices,uintptr_t state) noexcept {
  auto& s=sampling;
  if(!armed.load()||stock_scene.load()||!state||state!=s.state||s.pending||matrices!=view+0x390||PlayingMovie()||
     failed.load()||cursor.load()>=UINT32_MAX-1024||sampling_done.load())return;
  if(Word(view+0x1ab0)!=state||uint32_t(Word(view+0x1a10))||Word(view+0x1aa0)||
     Word(view+0x368)||Word(view+0x1aa8)!=s.active||Word(view+0x370)!=s.display||
     Word(view+0x28c4)||Word(view+0x8f0)||!Writable(matrices,0x570)||!Writable(view+0x28c4,8)){
    ++projection_refused;return;
  }
  using Frame=Bl3SceneFrame;
  const auto shift=SceneShift(s.next,s.active,s.display);
  Frame::Matrices scratch;
  std::memcpy(&scratch,reinterpret_cast<void*>(matrices),sizeof scratch);
  if(!Frame::Apply(scratch,shift,reinterpret_cast<float*(*)(float*,float*)>(image_base+0x1c7e6e0),
                    reinterpret_cast<void(*)(float*)>(image_base+0x1c90d50))){
    ++projection_refused;return;
  }
  std::memcpy(reinterpret_cast<void*>(matrices),&scratch,sizeof scratch);
  std::memcpy(reinterpret_cast<void*>(view+0x28c4),shift.pixels.data(),8);
  s.view=view;s.pending=++s.next;
  ++shifted;
}

void RunPrivate(Recording& r,const Row& row,uintptr_t c) noexcept {
  if(!route_ready.load()||!batch_run||running.test_and_set())return;
  auto& run=*batch_run;
  struct Guard {
    PrivateRun& value;
    ~Guard(){
      submitted=value.submitted;completed=value.completed;resets=value.resets;
      closed=unsigned(value.closed);failed=unsigned(value.blocked);
      running.clear();
    }
  } guard{run};
  if(!run.Poll(!r.destination)||!r.inputs[0]||!r.inputs[1]||!r.inputs[2])return;
  r.step=1;
  for(unsigned i=0;i<3;++i)
    if(Word(r.objects[i]+0x18)!=row.native[i]||
       reinterpret_cast<uintptr_t>(r.inputs[i].Get())!=row.native[i])return;
  r.step=2;
  const auto pos=Bl3SceneQueue::Drain(image_base,c,ReadWord,[&](uintptr_t context){
    r.flushed=true;
    reinterpret_cast<void(*)(uintptr_t)>(image_base+Bl3D3D12DispatchBoundary::kFlush)(context);
  },&r.progress);
  if(!pos)return;
  r.drained=true;
  r.step=3;
  for(unsigned i=0;i<3;++i)
    r.states[i]=Bl3SceneQueue::PlaneZero(r.objects[i],row.native[i],ReadWord).value_or(UINT32_MAX);
  if(!EngineEvaluation::SupportedSceneStates(r.states))return;
  r.step=4;
  r.destination_state=Bl3SceneQueue::PlaneZero(r.resource,r.destination,ReadWord).value_or(UINT32_MAX);
  output_pool->state=r.destination_state;
  if(r.destination_state==UINT32_MAX||Word(r.resource+0x18)!=r.destination)return;
  auto* queue=reinterpret_cast<ID3D12CommandQueue*>(pos->queue);
  auto& owner=run.owners[(run.head+run.pending)%4];
  if(!owner)owner.reset(new(std::nothrow) EngineEvaluation({},&run.stream));
  const auto& data=row.data;
  // Recovery is only needed on paths without a native seed. Never run
  // a second writer after ExecuteCommandLists, even on a failed Signal.
  const auto recover=[&]() noexcept {
    if(run.recovery)return false;
    auto backup=std::unique_ptr<SceneRecovery>(new(std::nothrow) SceneRecovery);
    if(!backup||!backup->Prepare(queue,r.inputs[0].Get(),
        reinterpret_cast<ID3D12Resource*>(r.destination),data.frame,r.states[0],
        r.destination_state,recovery_shader))return false;
    run.recovery=std::move(backup);
    if(!run.recovery->Submit())return false;
    ++run.recovered;
    run.reset_after_recovery=true;
    r.step=7;
    return true;
  };
  // The engine spatial draw already precedes this packet. A refusal
  // leaves the same-frame seed in place. Never overwrite after submission.
  const bool direct=!row.composed;
  const bool reset=direct!=run.direct_input||run.reset_after_recovery||data.frame.cut||!run.submitted||run.previous+1u!=data.frame.number||row.state!=run.view_state;
  r.entered_prepare=true;
  if(!owner||!owner->PrepareAfterDrain(queue,r.inputs,data,shader,cache_path.c_str(),feature_path.c_str(),
      reset,r.states,true,false)){
    if constexpr(async_scene){if(!row.seeded)recover();}
    run.blocked=true;return;
  }
  r.step=5;
  if(!owner->BindSceneOutput(reinterpret_cast<ID3D12Resource*>(r.destination),
      D3D12_RESOURCE_STATES(r.destination_state))){run.blocked=true;return;}
  // Drain verified that previous scene work was submitted and the next
  // engine list is empty. Submit on the same queue before returning to RHI.
  // Never replay recovery after ExecuteCommandLists, even if Signal failed.
  if(!owner->SubmitPrivate(queue,reinterpret_cast<ID3D12CommandList*>(pos->successor))){
    if constexpr(async_scene){if(!row.seeded&&!owner->Executed())recover();}
    run.blocked=true;
    return;
  }
  r.step=6;
  run.reset_after_recovery=false;
  ++run.pending;++run.submitted;
  run.previous=data.frame.number;
  run.view_state=row.state;
  run.direct_input=direct;
  if(owner->ResetRequested())++run.resets;
}
void ObserveRecording(uintptr_t packet,uintptr_t stream,uintptr_t) noexcept;
const PacketCall scene_marker=&ObserveRecording;
void ObserveRecording(uintptr_t packet,uintptr_t stream,uintptr_t) noexcept {
  using Rhi=Bl3D3D12DispatchBoundary;
  if(reinterpret_cast<uintptr_t>(_ReturnAddress())!=image_base+0x01ec487b||
     Word(packet)!=reinterpret_cast<uintptr_t>(&scene_marker))return;
  const auto tag=Word(packet+16);
  if(!tag||tag>UINT32_MAX)return;
  const auto index=Ticket::Index(unsigned(tag));
  if(!slots[index].ticket.Claim(unsigned(tag))){++replays;return;}
  auto& r=recordings[index];
  unsigned expected=1;
  if(!r.phase.compare_exchange_strong(expected,2)){++replays;return;}
  if constexpr(async_scene){
    // Tags are monotonic within this one-shot batch. Never feed an older
    // scene into the history after a newer packet has claimed the stream.
    auto prior=last_packet.load();
    if(tag<=prior||!last_packet.compare_exchange_strong(prior,unsigned(tag))){
      ++order_errors;
      r.inputs={};
      r.phase.store(3,std::memory_order_release);
      return;
    }
  }
  const auto c=Word(stream+0x20);
  if(c&&c<0x00007fffffffe000ULL&&Word(c)==image_base+Rhi::kContextTable) {
    const auto list=Word(c+Rhi::kListHandle);
    if(list&&list<0x00007fffffffe000ULL&&Word(list+Rhi::kNativeList)&&
       Word(list+Rhi::kNativeList)!=UINT64_MAX) {
      r.direct=true;
      RunPrivate(r,slots[index].row,c);
    }
  }
  r.inputs={};
  r.phase.store(3,std::memory_order_release);
}
void Texture(Row& r,unsigned i,uintptr_t pooled) noexcept {
  if(pooled<65536||pooled>0x00007fffffffe000ULL||
     Word(pooled)!=image_base+0x04e34798)return;
  r.extent[i]=Word(pooled+0x7c);
  r.metadata[i]=Word(pooled+0x90);
  r.valid|=1u<<i;
  const auto good=[](uintptr_t p){return p>=65536&&p<0x00007fffffffe000ULL&&!(p&7);};
  const auto texture=Word(pooled+0x10);
  if(!good(texture)||Word(texture)!=image_base+0x04db40e8)return;
  r.texture_mask|=1u<<i;
  const auto object=Word(texture+0x90);
  if(!good(object))return;
  r.object_mask|=1u<<i;
  const auto native=Word(object+0x18);
  if(!good(native)||!good(Word(native)))return;
  r.objects[i]=object;
  r.native[i]=native;
  r.bound|=1u<<i;
}
void ReleaseSceneRefs(Row& row){
  for(auto* ref:{&row.color_ref,&row.depth_ref,&row.motion_ref})
    if(*ref)pool_layout->StockPoolMethods().assign(ref,0);
}
void CollectCompletedScenes(){
  if constexpr(async_scene){
    outstanding.Collect([](unsigned i){return recordings[i].phase.load(std::memory_order_acquire)==3;},
      [](unsigned i){
        // Phase 3 was acquired above. Count only known pre-prepare exits,
        // never a recorded, rejected or unfinished GPU submission.
        const auto& rec=recordings[i];
        if(rec.destination&&!rec.entered_prepare&&rec.step<skipped_stage.size()){
          ++skipped_stage[rec.step];
          ++skipped_markers;
        }
        ReleaseSceneRefs(slots[i].row);++released_refs;
      });
  }
}

// Discovery runs only during startup. The controller disables this one
// existing hook after capture, on activation, or on timeout. No game resource
// survives the callback except a reference to its owning device.
struct StartupView {
  std::atomic<bool> requested{};
  std::atomic<ID3D12Device*> device{};
  std::atomic_flag reading{};
  std::atomic<unsigned> views{},missing_motion{};
  Row scratch{};
  uint64_t active{},display{};
  std::atomic<uint64_t> lastView{};
  void Capture(uintptr_t view,uintptr_t velocity){
    if(!requested.load()||device.load()||reading.test_and_set())return;
    if(requested.load()&&view>=65536&&view<0x00007fffffff0000ULL&&
       !Word(view+0x368)&&!Word(view+0x1aa0)&&Bl3SceneQueue::Pointer(Word(view+0x1ab0))){
      const auto pool=velocity?Word(velocity):0;
      ++views;
      if(!pool)++missing_motion;
      const auto input=Word(view+0x1aa8),output=Word(view+0x370);
      auto extent=[](uint64_t size){
        return uint32_t(size)>=320&&uint32_t(size)<=16384&&(size>>32)>=180&&(size>>32)<=16384;
      };
      lastView=output;
      if(extent(input)&&extent(output)&&Graph::MainGeometry(input,output,overlay::OutputSize())){
        const auto aa=uint32_t(Word(view+0x1a10));
        if(aa<=3)native_aa_seen.store(aa!=0);
        scratch.valid=scratch.texture_mask=scratch.object_mask=scratch.bound=0;
        Texture(scratch,2,pool);
        if(scratch.bound==4&&uint32_t(scratch.extent[2])>=uint32_t(input)&&
           (scratch.extent[2]>>32)>=(input>>32)){
          auto* motion=reinterpret_cast<ID3D12Resource*>(scratch.native[2]);
          ID3D12Device* owner=nullptr;
          if(SUCCEEDED(motion->GetDevice(IID_PPV_ARGS(&owner)))&&owner){
            active=input;display=output;
            device.store(owner);
          }
        }
      }
    }
    reading.clear();
  }
};
StartupView startup_view;
using MotionQuery=bool(*)(uintptr_t);
std::atomic<MotionQuery> motion_query{};
std::atomic<unsigned> motion_requests{},scene_dxgi{};
bool NeedsSceneMotion(uintptr_t renderer){
  if(motion_query.load()(renderer))return true;
  if((!armed.load()&&!startup_view.requested.load())||PlayingMovie())return false;
  const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress())-image_base;
  if((caller!=0x1b1007b&&caller!=0x1e0634d)||!uint8_t(Word(image_base+0x64ca400))||
     !Graph::MotionView(renderer,ReadWord))return false;
  ++motion_requests;
  return true;
}
// Only the render owner writes these measurements. Pass values to the
// controller by copy, never retain graph pointers after the build.
struct StockView {
  unsigned token{},init{},valid{},bound{},boundary{},format{};
  bool decoded{},state{},compose{},depth{},motion{};
  uint64_t active{},display{},extent{},candidate{},blocked{},chain[10]{};
};
std::atomic_flag view_lock{};
StockView stock_view{};
unsigned missed_builds{};
void ObserveStockView(const Row& r,unsigned token){
  if(view_lock.test_and_set(std::memory_order_acquire))return;
  stock_view={token,r.initialized,r.valid,r.bound,r.boundary,r.scene_format,
    r.decoded,!!r.state,!!r.composed,!!r.depth_ref,!!r.motion_ref,
    r.end,r.unscaled,r.source_extent,r.candidate_table,r.blocked_pass};
  for(unsigned i=0;i<10;++i)stock_view.chain[i]=r.tone_chain[i];
  view_lock.clear(std::memory_order_release);
}
uintptr_t OnBuild(uintptr_t self,uintptr_t cmd,uintptr_t view,uintptr_t velocity,uintptr_t renderer) {
  const auto generation=scene_start.state.load();
  if(!current.row&&!sampling_done.load()&&PlayingMovie())
    return build.load()(self,cmd,view,velocity,renderer);
  if(startup_view.requested.load()&&reinterpret_cast<uintptr_t>(_ReturnAddress())==image_base+0x01b12379)
    startup_view.Capture(view,velocity);
  const auto saved=current;
  current={};
  Slot* slot=nullptr;
  // After device discovery leave stock frames alone until activation or cancellation.
  if(armed.load()&&(route_ready.load()||!scene_device.load()||sampling_done.load())&&
     reinterpret_cast<uintptr_t>(_ReturnAddress())==image_base+0x01b12379&&
     view>=65536&&view<0x00007fffffff0000ULL) {
    // Check geometry before accepting motion. Auxiliary views can have
    // velocity even while the main view is using native AA.
    const auto aa=uint32_t(Word(view+0x1a10));
    const auto vel=velocity?Word(velocity):0;
    DWORD owner=0;
    const DWORD tid=GetCurrentThreadId();
    // A loading view may precede the game viewport. Never lock to its dimensions.
    const auto viewport=overlay::OutputSize();
    startup_view.lastView=Word(view+0x370);
    const bool mainView=!Word(view+0x368)&&!Word(view+0x1aa0)&&
      Bl3SceneQueue::Pointer(Word(view+0x1ab0))&&
      Graph::MainGeometry(Word(view+0x1aa8),Word(view+0x370),viewport?viewport:startup_view.display);
    if(mainView&&aa<=3){
      native_aa_seen.store(aa!=0);
      if(aa&&route_ready.load())stock_scene=true;
    }
    // A native-AA frame can carry the empty retirement marker after a
    // previously accepted scene. Never use its color or motion for evaluation.
    const bool retiring=(generation&1)&&sampling_done.load()&&mainView;
    if((retiring||(!aa&&mainView&&Bl3SceneQueue::Pointer(vel))) && output_pool &&
       (output_pool->thread.compare_exchange_strong(owner,tid)||owner==tid)&&scene_start.Claim(generation)) {
      const auto token=cursor.fetch_add(1)+1;
      const auto n=Ticket::Index(token);
      auto& cell=slots[n];
      auto& rec=recordings[n];
      if(!token||token>=UINT32_MAX-1024)sampling_done=true;
      const auto phase=rec.phase.load(std::memory_order_acquire);
      const auto& old=cell.row;
      if(!token||(token>slots.size()&&!Ticket::Reusable(phase,cell.ready.load(),
          old.color_ref||old.depth_ref||old.motion_ref||cell.ticket.token.load()))){
        ++ring_busy;sampling_done=true;
      }else{
        cell.ready=false;
        if(token>slots.size()){
          std::destroy_at(&cell.row);std::construct_at(&cell.row);
          std::destroy_at(&rec);std::construct_at(&rec);
        }
        slot=&cell;
        auto& r=slot->row;
        current={&r,view,n,token};
        r.aa=aa;
        r.unscaled_origin=Word(view+0x368);
        r.unscaled=Word(view+0x370);
        r.origin=Word(view+0x1aa0);
        r.end=Word(view+0x1aa8);
        r.jitter=Word(view+0x28c4);
        r.projection=Word(view+0x8f0);
        const auto state=Word(view+0x1ab0);
        r.state=Bl3SceneQueue::Pointer(state)?state:0;
        const auto uniform=Word(view+0x1ab8);
        if(uniform>=65536&&uniform<0x00007fffffffe000ULL)
          r.view_read=ReadImage(uniform,r.data.view.data(),r.data.view.size());
        if(!retiring){
          r.velocity_pool=vel;
          Texture(r,2,r.velocity_pool);
        }
      }
    }
  }
  const auto result=build.load()(self,cmd,view,velocity,renderer);
  if(slot&&pool_layout){
    auto& r=slot->row;
    // Inventory can replace the post-process graph while keeping the main view.
    // Re-arm jitter only after observing a compatible unshifted scene again.
    if(sampling.view==view&&!r.queued&&(sampling.pending||r.sample_ok)){
      sampling.state=0;
      sampling.pending=0;
      stock_scene=true;
      ++suspended_views;
    }
    if(!saved.row&&!sampling_done.load()){
      if(r.queued)missed_builds=0;
      else if(++missed_builds>=4){
        // A changed view state can bypass the projection hook entirely.
        // Do not continue reducing resolution on unprocessed views.
        if(route_ready.load()&&!r.decoded&&!stock_scene.load()){
          sampling.state=0;
          sampling.pending=0;
          stock_scene=true;
        }
        ObserveStockView(r,current.token);
      }
    }
    if(!async_scene||!r.queued||!r.color_ref)ReleaseSceneRefs(r);
  }
  current=saved;
  if(slot){
    slot->ready.store(true,std::memory_order_release);
    if(!saved.row&&!output_pool->lease&&!outstanding.count&&
       !drain_slot&&!submitted.load()&&sampling_done.load()){
      no_scene=true;sampling_done=true;closed=1;output_pool->stage=4;
    }
    if(!saved.row&&output_pool->stage.load()==4){
      sampling={};
      armed=false;
      render_retired.store(true,std::memory_order_release);
    }
  }
  return result;
}
bool QueueSceneMarker(Row& r,uintptr_t cmd,uintptr_t context,uintptr_t view){
  auto& record=recordings[current.index];
  record.phase.store(1,std::memory_order_release);
  slots[current.index].ticket.token.store(current.token,std::memory_order_release);
  r.queued=Bl3TaauGraphBoundary::AppendSceneMarker(cmd,context,view,
    reinterpret_cast<uintptr_t>(&scene_marker),current.token,ReadWord,Writable)!=0;
  if(!r.queued){slots[current.index].ticket.token=0;record.inputs={};record.phase=0;}
  return r.queued;
}
uintptr_t OnInit(uintptr_t context,uintptr_t cmd,uintptr_t graph,uintptr_t view) {
  const auto result=init.load()(context,cmd,graph,view);
  if(current.row&&current.view==view&&result==context&&
     reinterpret_cast<uintptr_t>(_ReturnAddress())==image_base+0x01c4bb0a) {
    auto& r=*current.row;
    if(r.initialized||!output_pool||!pool_layout)return result;
    auto& pool=*output_pool;
    DWORD unset=0;
    const auto tid=GetCurrentThreadId();
    if(!pool.thread.compare_exchange_strong(unset,tid)&&unset!=tid)return result;
    CollectCompletedScenes();
    if(drain_slot&&recordings[*drain_slot].phase.load(std::memory_order_acquire)==3)
      drain_slot.reset();
    if(closed.load()&&!drain_slot&&!outstanding.count&&pool.lease){
      pool.lease.reset();
      pool.stage=4;
      return result;
    }
    // An empty retirement packet needs the immediate stream, not a particular
    // scene output. Keep all fence checks and teardown on the owning RHI thread.
    if constexpr(async_scene){
      if(sampling_done.load()&&pool.lease&&!closed.load()&&!drain_slot&&
         Word(context)==image_base+Graph::kImmediate&&
         QueueSceneMarker(r,image_base+Graph::kImmediate,context,view)){
        drain_slot=current.index;
        ++early_drains;
        return result;
      }
    }
    if(sampling_done.load()||r.aa)return result;
    const auto edge=Graph::SceneEdge::Capture(context,graph,view,ReadWord);
    if(!edge)return result;
    r.command_rva=cmd-image_base;
    r.execution=graph-0x30;
    r.prior_size=Word(r.execution+0x18);
    if(!pool.stage.load())pool.stage=1;
    ++r.initialized;
    for(unsigned i=0;i<2;++i) {
      const auto producer=i?edge->depth:edge->color;
      if(producer>=65536&&producer<0x00007fffffffe000ULL)
        Texture(r,i,Word(producer+0xa8));
    }
    const auto size=[](uint64_t word){return Bl3SceneFrame::Size{uint32_t(word),uint32_t(word>>32)};};
    if(r.view_read&&!r.origin&&!r.unscaled_origin&&r.valid==7&&
       r.extent[0]==r.extent[1]&&r.extent[0]==r.extent[2]) {
      if(auto frame=Bl3SceneFrame::Decode(r.data.view,size(r.end),size(r.extent[0]),size(r.unscaled))) {
        r.decoded=true;r.data.frame=*frame;
        if(route_ready.load()&&fsr_active){
          float projection[16]{};
          if(ReadImage(view+0x390,projection,sizeof projection))
            r.data.camera=FsrCamera::Projection(projection);
          r.decoded=r.data.camera.Valid();
        }
      }
    }
    r.edge=*edge;
    if(sampling.pending&&sampling.view==view){
      const auto sindex=sampling.pending-1;
      const auto shift=SceneShift(sindex,sampling.active,sampling.display);
      r.sample_ok=r.decoded&&sampling.state==r.state&&shift.Matches(r.jitter,r.projection,r.data.frame);
      sampling.pending=0;
      if(!r.sample_ok){
        if(!unmatched.load(std::memory_order_relaxed)) {
          sampling_fail_jitter=r.jitter;sampling_fail_projection=r.projection;
          sampling_fail_state=sampling.state;sampling_fail_rstate=r.state;
          sampling_fail_decoded=unsigned(r.decoded);sampling_fail_index=sindex;
          sampling_fail_exp_px[0]=shift.pixels[0];sampling_fail_exp_px[1]=shift.pixels[1];
          sampling_fail_exp_clip[0]=shift.clip[0];sampling_fail_exp_clip[1]=shift.clip[1];
          sampling_fail_frm[0]=r.data.frame.jitter.x;sampling_fail_frm[1]=r.data.frame.jitter.y;
        }
        ++unmatched;sampling.state=0;sampling_done=true;
      }
    }
    if(r.decoded&&r.bound==7&&!closed.load()&&!failed.load()){
      // These inputs must survive all reduced-size passes before the marker.
      const auto assign=pool_layout->StockPoolMethods().assign;
      assign(&r.depth_ref,Word(edge->depth+0xa8));
      assign(&r.motion_ref,r.velocity_pool);

    }
  }
  return result;
}
void AfterNativeScene(uintptr_t pass,uintptr_t execution,bool composition) {
  if(!current.row||!pool_layout||!output_pool)return;
  auto& r=*current.row;
  if(!r.initialized||execution!=r.execution||Word(execution+0x28)!=pass||r.queued)return;
  auto& pool=*output_pool;
  const auto* edge=&r.edge;
  const auto view=edge->view,context=edge->context,cmd=Word(context);
  if(composition){r.composed=pass;++pool.native_returns;}
  const auto owner=r.scene_owner;
  if(owner){
    if(pass!=r.pending_alias)return;
    r.pending_alias=0;
    ++in_place_returns;
  }else if(r.boundary>=2)return;
  r.boundary=1;
  const auto candidate=Word(execution-0x50);
  if(Bl3SceneQueue::Pointer(candidate))r.candidate_table=Word(candidate)-image_base;
  if(candidate!=(owner?owner:pass))return;
  r.boundary=2;
  const auto desc=Graph::Output(image_base,execution,pass,r.composed,ReadWord,owner,edge->color);
  if(!desc)return;
  r.boundary=3;
  const auto source=Word(desc+0x50);
  if(!Bl3SceneQueue::Pointer(source)||Word(source)!=image_base+PoolGraph::kPooledTable)return;
  if(owner&&(source!=r.scene_pool||desc!=r.desc))return;
  r.source_extent=Word(source+0x7c);
  r.scene_format=uint32_t(Word(source+0x94));
  if(r.source_extent!=r.extent[0]||Word(desc+0x14)!=r.source_extent||
     (r.scene_format!=10&&r.scene_format!=9)||Word(execution+0x10)!=r.end||
     Word(execution+0x40)!=cmd||cmd!=image_base+Graph::kImmediate)return;
  r.boundary=4;
  r.bound&=~1u;r.valid&=~1u;
  Texture(r,0,source);
  if(r.aa||!r.state||r.bound!=7||r.native[0]==r.native[1]||
     r.native[1]==r.native[2]||r.native[0]==r.native[2])return;
  const auto colorFormat=reinterpret_cast<ID3D12Resource*>(r.native[0])->GetDesc().Format;
  scene_dxgi.store(unsigned(colorFormat),std::memory_order_relaxed);
  if(colorFormat!=DXGI_FORMAT_R16G16B16A16_FLOAT&&
     !(r.scene_format==9&&colorFormat==DXGI_FORMAT_R11G11B10_FLOAT))return;
  r.boundary=5;
  if(!route_ready.load()){
    if(!scene_device.load()&&!sampling_done.load()&&r.decoded&&
       pool_layout->NativeTexture(Word(source+0x10),ReadWord)==r.native[0]){
      ID3D12Device* device=nullptr;
      auto* texture=reinterpret_cast<ID3D12Resource*>(r.native[0]);
      if(FAILED(texture->GetDevice(IID_PPV_ARGS(&device))))sampling_done=true;
      else {
        observed_input=r.end;observed_display=r.unscaled;
        scene_device.store(device); // Publish geometry with the retained device.
      }
    }
    return;
  }
  if(fsr_active&&!r.data.camera.Valid())r.decoded=false;
  // Menus may build thousands of views without a compatible scene. Keep
  // stock resolution until the game supplies a usable route again.
  if(stock_scene.load()){
    // The first post-load frame may be native even with a reduced-size lease.
    // Preserve the lease dimensions, but discard the old projection binding.
    sampling.state=0;
    sampling.pending=0;
    Graph::Route probe;
    if(!sampling_done.load()&&r.decoded&&r.depth_ref&&r.motion_ref&&
       (!pool.lease||sampling.display==r.unscaled)&&
       probe.Plan(image_base,edge->graph,pass,desc,r.source_extent,r.unscaled,ReadWord,Writable))
      stock_scene=false;
    else r.blocked_pass=probe.blocked;
    return;
  }
  if(!sampling.state){
    observed_input=r.end;observed_display=r.unscaled;
  }
  // Never reuse this feature or output lease at another resolution.
  if(sampling.state==r.state&&(sampling.active!=r.end||sampling.display!=r.unscaled)){
    sampling_done=true;
    r.sample_ok=false;
  }
  if(!sampling.state&&!sampling_done.load()&&!unmatched.load()&&r.decoded&&r.data.frame.Supersampling()&&
     !r.jitter&&!r.projection&&Bl3LiveSession::Matches(requested_mode.load(),r.end,r.unscaled)) {
    // A menu may expose scene color without a usable path to the tonemapper.
    // Probe only on acquisition, never on a steady-state evaluation.
    Graph::Route probe;
    if(pool.lease&&(sampling.active!=r.end||sampling.display!=r.unscaled||
       !probe.Plan(image_base,edge->graph,pass,desc,r.source_extent,r.unscaled,ReadWord,Writable)))return;
    sampling.state=r.state;sampling.active=r.end;sampling.display=r.unscaled;
  }
  auto& record=recordings[current.index];
  record.objects=r.objects;
  if(r.depth_ref&&r.motion_ref&&
     pool_layout->NativeTexture(Word(r.depth_ref+0x10),ReadWord)==r.native[1]&&
     pool_layout->NativeTexture(Word(r.motion_ref+0x10),ReadWord)==r.native[2]&&
     r.sample_ok&&r.data.frame.Supersampling()&&!failed.load()&&!closed.load()) {
    if(pool.stage.load()==1){
      pool.shape=Word(source+0x88);pool.flags=Word(source+0x98);
      pool.stage=2;
      auto lease=pool_layout->AllocateSceneOutput(cmd,source,r.unscaled,pool_layout->StockPoolMethods(),ReadWord);
      if(lease){pool.lease.emplace(std::move(*lease));pool.stage=3;}
    }
    if(pool.lease){
      const auto& t=pool.lease->Get();
      if(pool_layout->ReadTarget(t.pooled,ReadWord)==t&&Word(t.pooled+0x7c)==r.unscaled&&
         t.native!=r.native[0]&&t.native!=r.native[1]&&t.native!=r.native[2]){
        record.destination=t.native;
        record.resource=Word(t.rhi_texture+PoolGraph::kTextureResource);
        for(unsigned i=0;i<3;++i)record.inputs[i]=reinterpret_cast<ID3D12Resource*>(r.native[i]);
      }
    }
  }
  // Keep the retirement markers only while evaluations are outstanding.
  if(!record.destination&&(!sampling_done.load()||closed.load()||!pool.lease||drain_slot))return;
  if constexpr(async_scene){
    if(record.destination){
      if(!outstanding.Available()){++backpressure;record.inputs={};return;}
      const auto& t=pool.lease->Get();
      const auto flags=reinterpret_cast<ID3D12Resource*>(t.native)->GetDesc().Flags;
      if(!(flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)||!Writable(execution+8,40)||
         Word(view+0x368)||Word(view+0x370)!=r.unscaled||
         !r.route.Plan(image_base,edge->graph,pass,desc,r.source_extent,r.unscaled,ReadWord,Writable)){
        record.inputs={};return;
      }
      // Keep native depth, scene copy and viewport in the same pixel space
      // for in-place translucency. Queue the existing marker only AFTER the
      // last such writer returns. Never resize or replace the depth target.
      if(r.end!=r.unscaled){
        if(const auto tail=r.route.LastInPlace(desc)){
          record.inputs={};record.destination=0;
          if(owner)return;
          r.pending_alias=tail;r.scene_owner=pass;r.scene_pool=source;r.desc=desc;
          ++in_place_frames;
          return;
        }
      }
      pool_layout->StockPoolMethods().assign(&r.color_ref,source);
      if(r.color_ref!=source){record.inputs={};return;}
      r.planned=true;r.tone_before=Word(r.route.target+0x14);
      r.tone_users=uint32_t(Word(r.route.target+0x58));
      r.tone_bound=Word(r.route.target+0x50)!=0;
      // Single producer: record the native-TAA backup only until an NGX
      // evaluation has fenced out. On success the NGX output is the sole
      // writer, so this spatial pass is skipped every successful frame (P0).
      // DLAA (r.end==r.unscaled) has no resolution change, so the upscale
      // seed never runs. The same-resolution pass owns the output from frame zero.
      if(!ngx_ok.load(std::memory_order_relaxed)&&r.end!=r.unscaled) {
        // Use BL3's spatial pass to record a complete current scene before
        // the RHI marker. Both edges select material output zero (1c4e9f3).
        using Construct=uintptr_t(*)(uintptr_t,uintptr_t,unsigned,const float*,bool,bool);
        const auto self=reinterpret_cast<uintptr_t>(seeds_by_slot[current.index].words.data());
        constexpr float distortion[]={0.f,0.f,1.f};
        const auto ctor=reinterpret_cast<Construct>(image_base+0x1cd7400);
        if(ctor(self,view,1,distortion,true,false)!=self){record.inputs={};return;}
        if(!ReadImage(t.pooled+0x68,reinterpret_cast<void*>(self+0x30),0x50)){record.inputs={};return;}
        if(Word(self+0x44)!=r.unscaled){record.inputs={};return;}
        const auto prior=Word(cmd+0x10);
        if(uint8_t(prior)||!(prior>>32)||(prior>>32)==UINT32_MAX){record.inputs={};return;}
        r.seeded=seeds_by_slot[current.index].Record(image_base,pass,t.pooled,execution,r.end,r.unscaled,
          [](uintptr_t node,uintptr_t ctx){
            reinterpret_cast<Process>(image_base+0x01cef960)(node,ctx);
          });
        const auto next=Word(cmd+0x10);
        r.seeded=r.seeded&&!uint8_t(next)&&(next>>32)>(prior>>32)&&(next>>32)!=UINT32_MAX&&
          Word(desc+0x50)==source&&pool_layout->ReadTarget(t.pooled,ReadWord)==t;
        if(!r.seeded){record.inputs={};return;}
      }
    }
  }
  if(!QueueSceneMarker(r,cmd,context,view))return;
  if constexpr(async_scene){
    // No dispatch or wait. The original RHI stream owns ordering.
    // The packet has no graph pointers and may finish after OnBuild.
    if(record.destination){
      outstanding.Push(current.index);
      ++retained;
    }else{
      drain_slot=current.index;
      return;
    }
    if(!ngx_ok.load(std::memory_order_relaxed))return;
    r.producer=pass;r.desc=desc;r.output=pool.lease->Get().pooled;
    r.published=Graph::Publish(image_base,*edge,cmd,pass,r.composed,source,r.output,
      r.end,r.unscaled,true,ReadWord,Writable,pool_layout->StockPoolMethods().assign,owner);
    if(r.published)++published_frames;
  }else if(record.destination&&pool.lease) {
    const auto target=pool.lease->Get();
    QueryPerformanceCounter(&record.begin);
    r.dispatched=Graph::Dispatch(image_base,cmd,ReadWord,[](uintptr_t fn,uintptr_t a,uintptr_t b){
      reinterpret_cast<void(*)(uintptr_t,uintptr_t)>(fn)(a,b);
    },[&]() noexcept {
      LARGE_INTEGER start{},stop{};
      QueryPerformanceCounter(&start);
      r.planned=r.route.Plan(image_base,edge->graph,pass,desc,r.source_extent,r.unscaled,ReadWord,Writable);
      if(r.route.target){
        r.tone_before=Word(r.route.target+0x14);
        r.tone_users=uint32_t(Word(r.route.target+0x58));
        r.tone_bound=Word(r.route.target+0x50)!=0;
      }
      QueryPerformanceCounter(&stop);
      record.plan_ticks=stop.QuadPart-start.QuadPart;
    });
    QueryPerformanceCounter(&record.end);
    r.publication_stage=r.dispatched?2:1;
    if(r.dispatched&&record.phase.load(std::memory_order_acquire)==3&&record.step==6&&
       target.native==record.destination&&pool_layout->ReadTarget(target.pooled,ReadWord)==target&&
       source!=UINT64_MAX&&pool_layout->NativeTexture(Word(source+0x10),ReadWord)==r.native[0]){
      r.publication_stage=3;
      r.producer=pass;r.desc=desc;
      pool_layout->StockPoolMethods().assign(&r.color_ref,source);
      r.output=target.pooled;
      r.published=r.planned&&Graph::Publish(image_base,*edge,cmd,pass,r.composed,source,target.pooled,r.end,r.unscaled,
        !failed.load()&&record.drained,ReadWord,Writable,pool_layout->StockPoolMethods().assign);
    }
  }
  r.consumed=r.published&&Word(desc+0x50)==r.output;
  if(r.consumed){
    r.route.Apply(r.unscaled);
    r.tone_target=Word(r.route.target+0x14);
    ++pool.commits;
  }
}
uintptr_t OnCompose(uintptr_t pass,uintptr_t context) {
  const auto result=compose_process.load()(pass,context);
  AfterNativeScene(pass,context,true);
  return result;
}
uintptr_t OnMaterial(uintptr_t pass,uintptr_t context) {
  const auto result=material_process.load()(pass,context);
  AfterNativeScene(pass,context,false);
  return result;
}
// In-place passes also set a viewport from View. Limit the override to
// verified full-size scene inputs and restore before the next graph node.
template<unsigned Kind>
uintptr_t OnSceneRect(uintptr_t pass,uintptr_t context) {
  constexpr bool alias=Kind>=2;
  constexpr uintptr_t tables[]={0x4e27148,0x4e271d0,0x4e1bd50,0x4e1ccb8};
  const auto original=Kind==0?tone_main.load():Kind==1?tone_alt.load():
                      Kind==2?alias_a.load():alias_b.load();
  auto* r=current.row;
  if constexpr(alias){
    if(r&&pass&&r->pending_alias==pass&&context==r->execution&&
       Word(context+0x28)==pass&&Word(pass)==image_base+tables[Kind]){
      const auto result=original(pass,context);
      AfterNativeScene(pass,context,false);
      return result;
    }
  }
  if constexpr(!alias){
    if(r&&!r->queued&&missed_builds>=3&&context==r->execution&&Word(context+0x28)==pass){
      // Trace only verified graph members while their storage is live.
      const auto list=Word(context+0x30),sizes=Word(context+0x38);
      auto node=pass;
      if(Bl3SceneQueue::Pointer(list)&&uint32_t(sizes)<=128&&uint32_t(sizes)<=sizes>>32){
        for(auto& id:r->tone_chain){
          if(!Bl3SceneQueue::Pointer(node))break;
          bool found=false;
          for(unsigned i=0;i<uint32_t(sizes);++i)if(Word(list+i*8)==node){found=true;break;}
          if(!found)break;
          id=Word(node)-image_base;
          node=Word(node+16);
        }
      }
    }
  }
  if(!r||!r->consumed||context!=r->execution||Word(context+0x28)!=pass||
     Word(pass)!=image_base+tables[Kind])return original(pass,context);
  const auto view=current.view;
  if constexpr(alias){
    uintptr_t desc=0;
    for(unsigned i=0;i<r->route.aliases;++i)
      if(r->route.forward[i]==pass)desc=r->route.shared[i];
    if(!desc||Word(desc+0x14)!=r->unscaled)return original(pass,context);
    const auto pooled=Word(desc+0x50);
    if(!pooled||pooled>0x7ffffffff000ULL||Word(pooled+0x7c)!=r->unscaled)
      return original(pass,context);
  }else{
    if(pass!=r->route.tone||Word(pass+(Kind==0?0xe0:0xd0))!=view)return original(pass,context);
    r->tone_input=Word(r->route.input+0x14);
    if(r->tone_input!=r->unscaled||Word(r->route.target+0x14)!=r->unscaled)
      return original(pass,context);
  }
  if(!view||Word(context)!=view||Word(view+0x1aa0)||Word(view+0x368)||
     Word(view+0x1aa8)!=r->end||Word(view+0x370)!=r->unscaled||
     Word(context+0x10)!=r->unscaled||!Writable(view+0x1aa8,8))return original(pass,context);
  auto* rect=reinterpret_cast<uint64_t*>(view+0x1aa8);
  if constexpr(alias)++r->forwarded;else r->toned=true;
  const auto invoke=[&]{
    struct Restore { uint64_t* ptr; uint64_t prior; ~Restore(){*ptr=prior;} } restore{rect,*rect};
    *rect=r->unscaled;
    return original(pass,context);
  };
  const auto result=invoke();
  if constexpr(alias)r->returned+=Word(view+0x1aa8)==r->end;
  else r->restored=Word(view+0x1aa8)==r->end;
  return result;
}

bool ImageMatches(uintptr_t base) {
  IMAGE_DOS_HEADER dos{};
  IMAGE_NT_HEADERS64 pe{};
  if(!ReadImage(base,&dos,sizeof dos)||dos.e_magic!=IMAGE_DOS_SIGNATURE||
     dos.e_lfanew<=0||dos.e_lfanew>4096||
     !ReadImage(base+static_cast<unsigned>(dos.e_lfanew),&pe,sizeof pe)||
     pe.Signature!=IMAGE_NT_SIGNATURE||pe.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||
     pe.OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC)return false;
  if(!Bl3D3D12DispatchBoundary::Resolve(base,pe.OptionalHeader.SizeOfImage,pe.FileHeader.TimeDateStamp,
       ReadWord,[](auto a,auto n,auto hash){return MatchesImage(BCRYPT_SHA256_ALG_HANDLE,a,n,hash);}))return false;
  pool_layout=PoolGraph::ResolvePool(base,ReadWord,
    [](auto a,auto n,auto hash){return MatchesImage(BCRYPT_SHA256_ALG_HANDLE,a,n,hash);});
  return pool_layout&&Graph::Matches(base,pe.OptionalHeader.SizeOfImage,pe.FileHeader.TimeDateStamp,ReadWord,
    [](auto a,auto n,auto hash){return MatchesImage(BCRYPT_SHA256_ALG_HANDLE,a,n,hash);});
}

// Presentation lives across F8 cycles. Only retire hooks owned by the
// upscaler, never the DXGI factory or the active presentation path.
std::array<void*,24> renderHooks{};
unsigned renderHookCount{};
bool SetRenderHooks(bool enable){
  bool ok=true;
  for(unsigned i=0;i<renderHookCount;++i){
    const auto hr=enable?MH_QueueEnableHook(renderHooks[i]):MH_QueueDisableHook(renderHooks[i]);
    if(hr!=MH_OK)ok=false;
  }
  return MH_ApplyQueued()==MH_OK&&ok;
}
template<class T> bool Prepare(uint32_t rva,T callback,std::atomic<T>& original) {
  auto target=reinterpret_cast<void*>(image_base+rva);
  void* next=nullptr;
  if(MH_CreateHook(target,reinterpret_cast<void*>(callback),&next)!=MH_OK||!next)return false;
  if(renderHookCount>=renderHooks.size())return false;
  renderHooks[renderHookCount++]=target;
  original.store(reinterpret_cast<T>(next));
  return MH_QueueEnableHook(target)==MH_OK;
}
bool Install(FILE* out) {
  const auto status=MH_Initialize();
  if((status!=MH_OK&&status!=MH_ERROR_ALREADY_INITIALIZED)||
     MH_QueueEnableHook(reinterpret_cast<void*>(image_base+Graph::kNeedsMotion))!=MH_OK||
     !Prepare(Graph::kFraction,ViewportFraction,fraction_original)||
     (build.load()?MH_QueueEnableHook(reinterpret_cast<void*>(image_base+Graph::kBuilder))!=MH_OK:
       !Prepare(Graph::kBuilder,OnBuild,build))||
     !Prepare(0x01c40530,OnInit,init)||!Prepare(0x1c23b80,OnCompose,compose_process)||
     !Prepare(0x1c85be0,OnMaterial,material_process)||
     !Prepare(0x1c8d670,OnSceneRect<0>,tone_main)||!Prepare(0x1c8ebd0,OnSceneRect<1>,tone_alt)||
     !Prepare(0x1c54ed0,OnSceneRect<2>,alias_a)||!Prepare(0x1bb27b0,OnSceneRect<3>,alias_b))return false;
  const bool matched=MatchesImage(BCRYPT_SHA256_ALG_HANDLE,image_base+extent_rva,extent_size,extent_hash);
  const bool queued=matched&&Prepare(extent_rva,OnSceneExtent,extent_original);
  Bl3LiveSession::Log(out,"scene-allocation matched=%u queued=%u\n",unsigned(matched),unsigned(queued));
  auto* site=reinterpret_cast<void*>(image_base+0x1da4c9d);
  if((MH_CreateHook(site,reinterpret_cast<void*>(&Bl3ProjectionJoin),&Bl3ProjectionOriginal)!=MH_OK||
     !Bl3ProjectionOriginal||MH_QueueEnableHook(site)!=MH_OK))return false;
  if(renderHookCount>=renderHooks.size())return false;
  renderHooks[renderHookCount++]=site;
  return MH_ApplyQueued()==MH_OK;
}

using Live=Bl3LiveSession;
Live::Snapshot Snapshot(bool detached=false) noexcept {
  return {ngx_feature_width.load(),ngx_feature_height.load(),ngx_feature_outw.load(),
    ngx_feature_outh.load(),ngx_feature_quality.load(),cursor.load()-cycle_base,shifted.load(),
    submitted.load(),completed.load(),published_frames.load(),output_pool->commits.load(),
    resets.load(),retained.load(),released_refs.load(),ring_busy.load(),backpressure.load(),
    order_errors.load(),replays.load(),unmatched.load(),closed.load(),failed.load(),
    output_pool->stage.load(),render_retired.load(),detached,skipped_markers.load()};
}

std::wstring SettingsPath(const fs::path& root,FILE* log){
#ifdef BL3_STANDALONE
  const auto target=root/L"BL3Upscaler.ini";
  const auto plugin=root/L"Plugins"/L"BL3Upscaler.ini";
  if(GetFileAttributesW(target.c_str())==INVALID_FILE_ATTRIBUTES)
    CopyFileW(plugin.c_str(),target.c_str(),TRUE);
#else
  const auto target=root/L"Plugins"/L"BL3Upscaler.ini";
#endif
  const auto legacy=root/L"Plugins"/L"BL3DLSS.ini";
  const auto old_plugin=root/L"Plugins"/L"BL3DLSS-Private.ini";
  const auto previous=GetFileAttributesW(legacy.c_str())!=INVALID_FILE_ATTRIBUTES?legacy:
    GetFileAttributesW(old_plugin.c_str())!=INVALID_FILE_ATTRIBUTES?
    old_plugin:root/L"BL3DLSS-runtime"/L"BL3DLSS.ini";
  if(GetFileAttributesW(target.c_str())!=INVALID_FILE_ATTRIBUTES)return target.wstring();
  if(CopyFileW(previous.c_str(),target.c_str(),TRUE))return target.wstring();
  const auto error=GetLastError();
  if(error==ERROR_FILE_EXISTS)return target.wstring();
  if(error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND){
    constexpr char defaults[]="[Upscaling]\r\nEnabled=0\r\nFSR=0\r\n[DLSS]\r\nMode=2\r\nModel=Auto\r\n"
      "[Overlay]\r\nAlwaysFPS=0\r\nPosition=0\r\n"
      "[Hotkeys]\r\nEnable=119\r\nPanel=120\r\nMode=118\r\nPreset=121\r\nFPS=117\r\n";
    const auto file=CreateFileW(target.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file!=INVALID_HANDLE_VALUE){
      DWORD written{};
      const bool ok=WriteFile(file,defaults,sizeof(defaults)-1,&written,nullptr)&&written==sizeof(defaults)-1;
      CloseHandle(file);
      if(ok)return target.wstring();
    }
  }
  if(log)Bl3LiveSession::Log(log,"%s","plugin-config-unavailable, using legacy settings\n");
  return previous.wstring();
}

// The driver owns vendor pipeline caches. Persist only the plugin's
// conversion PSO, never a feature handle, history, descriptor or GPU address.
void PrimeConversion(ID3D12Device* device,FILE* out){
  using Pipeline=private_output::D3D12ConversionPipeline;
  if(Pipeline::scene_cache)return;
  constexpr DWORD limit=16*1024*1024;
  const auto luid=device->GetAdapterLuid();
  wchar_t name[96]{};
  swprintf_s(name,L"scene-8bc808a83f649c3a-v1-%08x%08x.pso",unsigned(luid.HighPart),luid.LowPart);
  const auto file=fs::path(cache_path)/name;
  auto digest=[](unsigned char* data,DWORD size,unsigned char* hash){
    return BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,data,size,hash,32)>=0;
  };
  std::unique_ptr<unsigned char[]> bytes;
  D3D12_CACHED_PIPELINE_STATE cached{};
  const auto in=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
  if(in!=INVALID_HANDLE_VALUE){
    LARGE_INTEGER size{};
    if(GetFileSizeEx(in,&size)&&size.QuadPart>32&&size.QuadPart<=limit+32){
      const DWORD count=size.LowPart;
      bytes.reset(new(std::nothrow) unsigned char[count]);
      unsigned char hash[32]{};DWORD read=0;
      if(bytes&&ReadFile(in,bytes.get(),count,&read,nullptr)&&read==count&&
         digest(bytes.get()+32,count-32,hash)&&!std::memcmp(bytes.get(),hash,32))
        cached={bytes.get()+32,count-32};
    }
    CloseHandle(in);
  }
  Pipeline prime;
  auto entry=std::make_unique<Pipeline::SceneCache>();
  if(!prime.Open(device,shader,Pipeline::InputLayout::scene_view,entry.get(),cached)){
    Bl3LiveSession::Log(out,"%s","conversion-cache unavailable\n");return;
  }
  prime.Close(true);
  auto* ready=entry.release();
  Pipeline::scene_cache=ready;
  bool saved=false;
  Microsoft::WRL::ComPtr<ID3DBlob> blob;
  if(!ready->hit&&SUCCEEDED(ready->pipeline->GetCachedBlob(&blob))&&blob&&
     blob->GetBufferSize()&&blob->GetBufferSize()<=limit){
    const DWORD count=DWORD(blob->GetBufferSize());
    unsigned char hash[32]{};
    auto* data=static_cast<unsigned char*>(blob->GetBufferPointer());
    const auto temp=file.wstring()+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
    if(digest(data,count,hash)){
      const auto target=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
      if(target!=INVALID_HANDLE_VALUE){
        DWORD n=0;
        const bool ok=WriteFile(target,hash,32,&n,nullptr)&&n==32&&
          WriteFile(target,data,count,&n,nullptr)&&n==count;
        CloseHandle(target);
        saved=ok&&MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
        if(!saved)DeleteFileW(temp.c_str());
      }
    }
  }
  Bl3LiveSession::Log(out,"conversion-cache hit=%u stored=%u\n",unsigned(ready->hit),unsigned(saved));
}
RuntimeConfig WarmSize(unsigned mode,uint64_t input,uint64_t output){
  const auto units=Live::Units(mode);
  const auto w=uint32_t(output),h=uint32_t(output>>32);
  return {units?w*units/12:uint32_t(input),units?h*units/12:uint32_t(input>>32),w,h};
}

struct Controls {
  std::wstring settings;
  Bl3Panel panel;
  Model model=Model::automatic;
  bool reopen{},refused{},cancelled{};
  ULONGLONG requested_at{};

  ULONGLONG movie_start{};
  unsigned movie_builds{},movie_sent{},movie_routed{},movie_shifts{};
  bool Movie(FILE* out,unsigned cycle) {
    const bool playing=PlayingMovie();
    if(playing==movie_observed.load())return playing;
    const auto now=GetTickCount64();
    const auto s=Snapshot();
    if(playing){
      movie_start=now;movie_builds=s.builds;movie_sent=s.submitted;
      movie_routed=s.routed;movie_shifts=s.shifted;
      movie_observed=true;
      if(armed.load())stock_scene=true;
      panel.Suspend();
      Bl3LiveSession::Log(out,"movie-start cycle=%u builds=%u submitted=%u routed=%u queue=private\n",
        cycle,s.builds,s.submitted,s.routed);
    }else{
      movie_observed=false;
      Bl3LiveSession::Log(out,"movie-end cycle=%u ms=%llu builds=%u shifted=%u submitted=%u routed=%u\n",
        cycle,now-movie_start,s.builds-movie_builds,s.shifted-movie_shifts,s.submitted-movie_sent,
        s.routed-movie_routed);
    }
    return playing;
  }

  explicit Controls(const fs::path& root,FILE* log):settings(SettingsPath(root,log)),
    panel(log,settings,reinterpret_cast<const uint32_t*>(image_base+Graph::kRenderFrame)){
    wchar_t value[32]{};
    GetPrivateProfileStringW(L"DLSS",L"Model",L"Auto",value,32,settings.c_str());
    if(!_wcsicmp(value,L"M"))model=Model::m;
    if(!_wcsicmp(value,L"L"))model=Model::l;
    if(!_wcsicmp(value,L"K"))model=Model::k;
  }
  const wchar_t* Name()const noexcept {
    return model==Model::automatic?L"Auto":model==Model::m?L"M":model==Model::l?L"L":L"K";
  }
  void Next(FILE* out) noexcept {
    const int choice=panel.TakeChoice();
    constexpr Model order[]={Model::automatic,Model::m,Model::l,Model::k};
    if(choice>=0&&unsigned(choice)<std::size(order))model=order[choice];
    else model=order[(unsigned(model)+1)%std::size(order)];
    const auto saved=WritePrivateProfileStringW(L"DLSS",L"Model",Name(),settings.c_str());
    Bl3LiveSession::Log(out,"model-request=%ls saved=%u\n",Name(),unsigned(saved!=0));
  }
  Microsoft::WRL::ComPtr<ID3D12Device> preload_device;
  RuntimeConfig preload_config{};
  ULONGLONG preload_at{},warm_at{};
  bool watch_ngx{},watch_fsr{},preload_int8{};
  FsrModel warming{};
  FsrModel SelectedModel()const{
    if(!panel.Int8())return FsrModel::automatic;
    // The full provider can dispatch without optimized tensor kernels.
    return FsrModel::full_navi2;
  }
  void Preload(ID3D12Device* device,const fs::path& root,FILE* out){
    warm_at=preload_at=GetTickCount64();
    Bl3LiveSession::Log(out,"stage=adapter\n");
    const auto policy=Identify(device,out,&panel);
    panel.Hardware(policy.nvidia,policy.legacy_rtx,policy.allow_int8);
    Bl3LiveSession::Log(out,"stage=ngx-init\n");
    const bool ngx=!panel.Fsr()&&policy.nvidia&&runtime_device->Start(device);
    const bool int8=policy.allow_int8;
    preload_int8=int8;
    const auto config=WarmSize(panel.Mode(),startup_view.active,startup_view.display);
    // Avoid loading a second GPU provider on a DLSS-only launch.
    Bl3LiveSession::Log(out,"stage=fsr-selection\n");
    const bool fsr=panel.Fsr()&&LoadFsr(root);
    panel.Support(runtime_device->Active(),fsr);
    watch_ngx=ngx;watch_fsr=fsr;warming=FsrModel::automatic;
    if(panel.Int8()&&int8)warming=FsrModel::full_navi2;
    preload_device=device;preload_config=config;
    if(fsr)fsr_warm->Start(device,fsr_api,config,warming);
    Bl3LiveSession::Log(out,"stage=conversion-cache\n");
    PrimeConversion(device,out);
    Bl3LiveSession::Log(out,"startup ngx=%u fsr=%u int8=%u config=%ux%u->%ux%u\n",
      unsigned(ngx),unsigned(fsr),unsigned(int8),config.width,config.height,config.output_width,config.output_height);
  }
  void CheckPreload(FILE* out,bool activate){
    if(runtime_device->Failed()&&watch_ngx)panel.Hardware(false,false,preload_int8);
    panel.Support(runtime_device->Active(),watch_fsr&&preload_device!=nullptr);
    panel.Preparation(watch_fsr&&fsr_warm->Running(),warming!=FsrModel::automatic,GetTickCount64()-warm_at);
    if(!preload_device)return;
    const auto elapsed=GetTickCount64()-preload_at;
    if(watch_ngx&&!runtime_device->Loading()){
      watch_ngx=false;
      Bl3LiveSession::Log(out,"startup ngx_ready=%u elapsed_ms=%llu\n",unsigned(runtime_device->Ready()),elapsed);
    }
    if(watch_fsr&&!fsr_warm->Running()){
      watch_fsr=false;
      if(warming==FsrModel::automatic){
        panel.AutoProvider(fsr_warm->Provider());
        Bl3LiveSession::Log(out,"startup fsr_auto=%s\n",fsr_warm->Provider()?fsr_warm->Provider():"unavailable");
      }
      Bl3LiveSession::Log(out,"startup fsr_ready=%u model=%u elapsed_ms=%llu create_ms=%llu record_ms=%llu\n",
        unsigned(fsr_warm->Ready()),unsigned(warming),elapsed,fsr_warm->create_ms,fsr_warm->record_ms);
      if(warming!=FsrModel::automatic&&!activate){
        warming=FsrModel::automatic;
        warm_at=GetTickCount64();
        fsr_warm->Start(preload_device.Get(),fsr_api,preload_config,warming);
        watch_fsr=true;
      }
    }
    if(activate||(!watch_fsr&&!watch_ngx))preload_device.Reset();
  }
  bool Wait(FILE* out,const fs::path* root=nullptr) {
    // Only the first wait restores user intent. A rejected start must not loop.
    bool restore=root&&panel.SavedEnabled();
    bool pending=false;
    if(root&&!restore){
      Bl3LiveSession::Log(out,"idle | UI only until first enable\n");
      panel.Deferred(true);
      while(!pending){
        if(!Movie(out,0)){
          const auto action=panel.Poll({},L"Off",Name(),true);
          if(action==Bl3Panel::Action::toggle){pending=true;requested_at=GetTickCount64();}
          else if(action==Bl3Panel::Action::preset)Next(out);
        }
        if(!pending)panel.WaitInput();
      }
      panel.Deferred(false);
    }
    auto logViewport=[&]{
      const auto size=overlay::OutputSize(),seen=startup_view.lastView.load();
      Bl3LiveSession::Log(out,"viewport=%ux%u last_view=%ux%u\n",unsigned(size),unsigned(size>>32),unsigned(seen),unsigned(seen>>32));
    };
    auto nextCheck=GetTickCount64()+5000;
    auto* builder=reinterpret_cast<void*>(image_base+Graph::kBuilder);
    if(root){
      const auto status=MH_Initialize();
      if((status!=MH_OK&&status!=MH_ERROR_ALREADY_INITIALIZED)||
         !Prepare(Graph::kNeedsMotion,NeedsSceneMotion,motion_query)||
         !Prepare(Graph::kBuilder,OnBuild,build)||MH_ApplyQueued()!=MH_OK){
        Bl3LiveSession::Log(out,"%s","startup device detection failed\n");
        return false;
      }
      startup_view.requested=true;
    }
    for(;;){
      if(Movie(out,0)){panel.WaitInput();continue;}
      // Use the device owning an actual game texture, independent of the
      // API configured for the next launch or DLLs loaded by other overlays.
      if(root&&startup_view.device.load()){
        startup_view.requested=false;
        if(MH_DisableHook(builder)!=MH_OK||
           MH_DisableHook(reinterpret_cast<void*>(image_base+Graph::kNeedsMotion))!=MH_OK)return false;
        Bl3LiveSession::Log(out,"startup motion requests=%u\n",motion_requests.load());
        while(startup_view.reading.test())Sleep(1);
        auto* device=startup_view.device.exchange(nullptr);
        logViewport();
        Preload(device,*root,out);
        device->Release();
        Bl3LiveSession::Log(out,"%s","renderer=DX12 verified=1\n");
      }
      const bool checking=root&&startup_view.requested.load();
      if(checking&&GetTickCount64()>=nextCheck){
        Bl3LiveSession::Log(out,"startup wait views=%u missing_motion=%u motion_requests=%u\n",
          startup_view.views.load(),startup_view.missing_motion.load(),motion_requests.load());
        logViewport();
        nextCheck=GetTickCount64()+15000;
      }
      const auto state=checking&&(pending||restore)?(native_aa_seen.load()?L"Turn off in-game anti-aliasing":L"Waiting for DX12 scene"):refused?L"OFF - mode unavailable":L"Off";
      const auto action=panel.Poll({},state,Name(),true);
      if(root)CheckPreload(out,false);
      if(action==Bl3Panel::Action::toggle){
        if(restore||pending){
          if(restore)panel.SaveEnabled(false);
          restore=pending=false;
        }else{
          pending=true;requested_at=GetTickCount64();
        }
      }
      if(!checking&&(pending||restore)&&Bl3Panel::Foreground()){
        if(pending)panel.SaveEnabled(true);
        if(restore){
          requested_at=GetTickCount64();
          Bl3LiveSession::Log(out,"%s","startup restore Enabled=1\n");
        }
        return true;
      }
      if(action==Bl3Panel::Action::preset)Next(out);
      panel.WaitInput();
    }
  }
};

// Called with MinHook disabled, after the render owner acknowledged release
// and every ordered marker (including the last empty one) returned phase 3.
bool Restart() {
  if(!render_retired.load(std::memory_order_acquire)||outstanding.count||drain_slot||
     output_pool->lease||running.test()||cursor.load()>=UINT32_MAX-1024)return false;
  for(unsigned i=0;i<slots.size();++i){
    const auto& cell=slots[i];
    if(!Ticket::Reusable(recordings[i].phase.load(),cell.ready.load()||i>=cursor.load(),
         cell.ticket.token.load()||cell.row.color_ref||cell.row.depth_ref||cell.row.motion_ref))return false;
  }
  // Release the already closed stream's fence. The feature and its
  // evaluations were retired by PrivateRun::Poll on the owning RHI thread.
  delete batch_run;
  batch_run=nullptr;
  cycle_base=cursor.load();stock_scene=false;stock_reads=0;viewport_stalls=0;
  output_pool->stage=0;
  output_pool->commits=0;
  output_pool->native_returns=0;
  output_pool->state=UINT32_MAX;
  ngx_feature_width=0;ngx_feature_height=0;ngx_feature_outw=0;ngx_feature_outh=0;ngx_feature_quality=0;
  in_place_frames=0;in_place_returns=0;
  skipped_markers=0;skipped_stage={};
  submitted=0;completed=0;published_frames=0;resets=0;retained=0;released_refs=0;
  shifted=0;projection_refused=0;unmatched=0;backpressure=0;ring_busy=0;order_errors=0;replays=0;
  closed=0;failed=0;ngx_ok=false;sampling_done=false;render_retired=false;
  no_scene=false;fraction_hits=0;observed_input=0;observed_display=0;
  return true;
}

bool Observe(FILE* out,unsigned cycle,Controls& control,const fs::path& root) {
  private_output::AdapterPolicy policy{};
  bool identified=false,warm_requested=false,retry_full=false;
  ULONGLONG route_time=0;
  ULONGLONG device_seen=0;
  Live report{cycle,GetTickCount64()};
  // Keep the game unhooked through cold compilation, including early F8.
  control.reopen=false;
  const auto wait_begin=GetTickCount64();
  while(control.preload_device){
    control.CheckPreload(out,false);
    if(!control.preload_device)break;
    if(!control.panel.Fsr()&&!runtime_device->Loading()){
      control.CheckPreload(out,true);break;
    }
    const auto input=control.panel.Poll({},control.watch_fsr?L"Preparing FSR":L"Loading",control.Name(),false);
    if(input==Bl3Panel::Action::toggle)control.panel.SaveEnabled(false);
    if(input==Bl3Panel::Action::toggle||
       GetTickCount64()-wait_begin>120000){
      control.cancelled=true;
      return true;
    }
    control.panel.WaitInput();
  }
  static bool prepared=false;
  Bl3LiveSession::Log(out,"activation cycle=%u stage=hooks-begin prepared=%u dx12=%u\n",
    cycle,unsigned(prepared),unsigned(GetModuleHandleW(L"d3d12.dll")!=nullptr));
  const bool installed=prepared?SetRenderHooks(true):Install(out);
  prepared=installed;
  Bl3LiveSession::Log(out,"activation cycle=%u stage=hooks-end ok=%u\n",cycle,unsigned(installed));
  if(!installed){
    SetRenderHooks(false);
    Bl3LiveSession::Log(out,"%s","hooks-refused\n");
    return false;
  }
  missed_builds=0;
  scene_start.Begin(cycle);
  armed=true;
  bool started=false,tensor_reported=false,was_paused=false;
  ULONGLONG resume_time=0,last_view_time=0;
  StockView view{};
  bool lastAA=false;
  ULONGLONG nextDiagnostic=GetTickCount64()+2000;
  control.panel.Toast();
  while(!sampling_done.load()&&!failed.load()){
    control.panel.WaitInput();
    const auto now=GetTickCount64();
    const auto snapshot=Snapshot();
    if(control.Movie(out,cycle)){resume_time=now;continue;}
    if(!route_ready.load()){
      if(auto device=scene_device.load()){
        if(!identified){
          Bl3LiveSession::Log(out,"activation cycle=%u stage=device\n",cycle);
          device_seen=now;
          policy=Identify(device,out,&control.panel);
          PrimeConversion(device,out);
          identified=true;
          control.panel.Hardware(policy.nvidia&&runtime_device->Compatible(device)&&!runtime_device->Failed(),policy.legacy_rtx,policy.allow_int8);
          if(!control.panel.Fsr()&&runtime_device->Cold())runtime_device->Start(device);
        }
        if(!control.panel.Fsr()&&runtime_device->Loading()&&now-device_seen>30000){
          Bl3LiveSession::Log(out,"%s","ngx-timeout fallback=stock\n");
          sampling_done=true;break;
        }
        if(!control.panel.Fsr()&&runtime_device->Failed()){
          Bl3LiveSession::Log(out,"%s","ngx-unavailable fallback=FSR\n");
          control.panel.Hardware(false,policy.legacy_rtx,policy.allow_int8);
        }
        if(control.panel.Fsr()||runtime_device->Ready()){
          fsr_active=control.panel.Fsr();
          auto model=retry_full?FsrModel::full:control.SelectedModel();
          if(fsr_active&&!LoadFsr(root)){
            Bl3LiveSession::Log(out,"%s","fsr-runtime-refused fallback=stock\n");
            sampling_done=true;break;
          }
          // A cancelled activation can leave a private job winding down.
          // Serialize AMD context creation without waiting on the render thread.
          if(fsr_active&&!warm_requested&&!fsr_warm->Running()){
            const auto config=WarmSize(requested_mode.load(),observed_input.load(),observed_display.load());
            control.warm_at=GetTickCount64();
            fsr_warm->Start(device,fsr_api,config,model);
            warm_requested=true;
            Bl3LiveSession::Log(out,"fsr-warm start=%ux%u->%ux%u cached=%u\n",config.width,config.height,
              config.output_width,config.output_height,unsigned(fsr_warm->Ready()));
          }
          if(!fsr_active||(warm_requested&&!fsr_warm->Running())){
            if(fsr_active){
              const bool ready=fsr_warm->Ready();
              if(model==FsrModel::automatic)control.panel.AutoProvider(fsr_warm->Provider());
              Bl3LiveSession::Log(out,"fsr-warm ready=%u create_ms=%llu record_ms=%llu elapsed_ms=%llu\n",
                unsigned(ready),fsr_warm->create_ms,fsr_warm->record_ms,GetTickCount64()-device_seen);
              if(!ready){
                if(model==FsrModel::full_navi2){
                  Bl3LiveSession::Log(out,"%s","fsr-warm retry=original-full\n");
                  retry_full=true;warm_requested=false;continue;
                }
                if(model==FsrModel::automatic){sampling_done=true;break;}
                model=FsrModel::automatic; // Fall back to the standard NVIDIA analytical path.
              }
            }
            const auto hint=policy.Hint(control.model);
            Bl3LiveSession::Log(out,"stage=runtime-create\n");
            batch_run=new PrivateRun(hint,model);
            Bl3LiveSession::Log(out,"route cycle=%u upscaler=%s model_hint=%u\n",cycle,
              model==FsrModel::full_navi2?"FSR4-Navi2":model==FsrModel::full?"FSR4-INT8":fsr_active?"FSR":"DLSS",unsigned(hint));
            route_time=GetTickCount64();
            // A device alone does not establish a usable scene in ECHO.
            stock_scene=true;
            route_ready=true;
          }
        }
      }
    }
    if(!started&&snapshot.Progress(1)){
      control.panel.Toast();
      started=true;
      control.panel.Provider(fsr_active?batch_run->stream.Provider():nullptr);
      if(fsr_active)Bl3LiveSession::Log(out,"fsr-provider=%s ready_to_route_ms=%llu\n",batch_run->stream.Provider(),now-route_time);
      Bl3LiveSession::Log(out,"scene input dxgi=%u motion_requests=%u\n",scene_dxgi.load(),motion_requests.load());
      Bl3LiveSession::Log(out,"Active | %s %ux%u -> %ux%u | cycle=%u startup=%llu ms\n",
        fsr_active?"FSR":"DLSS",snapshot.width,snapshot.height,snapshot.outw,snapshot.outh,cycle,now-control.requested_at);
    }
    if(!tensor_reported&&started&&fsr_active&&control.panel.Int8()&&snapshot.routed>=16){
      Bl3LiveSession::Log(out,"fsr-tensor-passes=%u\n",batch_run->stream.TensorPasses());
      tensor_reported=true;
    }
    const bool paused=stock_scene.load();
    if(paused!=was_paused){
      was_paused=paused;
      resume_time=now;
      Bl3LiveSession::Log(out,"scene cycle=%u ms=%llu stock=%u stock_reads=%u routed=%u\n",
        cycle,now-wait_begin,unsigned(paused),stock_reads.load(),snapshot.routed);
    }
    if(!view_lock.test_and_set(std::memory_order_acquire)){
      if(stock_view.token>cycle_base&&stock_view.token!=view.token){
        view=stock_view;
        last_view_time=now;
      }
      view_lock.clear(std::memory_order_release);
    }
    const bool bypass=(paused||!identified)&&view.token&&now-last_view_time<250&&
      cursor.load()-view.token<4;
    if(!started&&now>=nextDiagnostic){
      nextDiagnostic=now+15000;
      const auto size=overlay::OutputSize(),seen=startup_view.lastView.load();
      Bl3LiveSession::Log(out,"viewport=%ux%u last_view=%ux%u\n",unsigned(size),unsigned(size>>32),unsigned(seen),unsigned(seen>>32));
      Bl3LiveSession::Log(out,"scene wait builds=%u motion_requests=%u init=%u valid=%u bound=%u decoded=%u boundary=%u format=%u dxgi=%u blocked=%llx candidate=%llx chain=%llx,%llx,%llx,%llx\n",
        snapshot.builds,motion_requests.load(),view.init,view.valid,view.bound,unsigned(view.decoded),view.boundary,view.format,scene_dxgi.load(),view.blocked,view.candidate,view.chain[0],view.chain[1],view.chain[2],view.chain[3]);
    }
    const bool nativeAA=native_aa_seen.load();
    if(nativeAA!=lastAA){
      Bl3LiveSession::Log(out,"native AA cycle=%u enabled=%u builds=%u\n",cycle,unsigned(nativeAA),snapshot.builds);
      lastAA=nativeAA;
    }
    const auto state=nativeAA?L"Turn off in-game anti-aliasing":bypass?L"ON - upscaler paused":paused?L"ON - waiting for scene":!started?(route_ready.load()?(now>route_time+2000?L"Waiting for scene":L"Starting"):
      !identified?L"Waiting for scene":fsr_active?L"Preparing FSR":L"Loading"):L"ON";
    control.panel.Support(runtime_device->Active(),fsr_active&&warm_requested&&fsr_warm->Running());
    control.panel.Preparation(fsr_active&&fsr_warm->Running(),control.panel.Int8(),GetTickCount64()-control.warm_at);
    const auto key=control.panel.Poll(paused?Live::Snapshot{}:snapshot,state,control.Name(),started||bypass||nativeAA,bypass&&!nativeAA?view.active:0);
    if(!started&&route_time&&!paused&&now>(std::max)(route_time,resume_time)+5000){
      Bl3LiveSession::Log(out,"scene-timeout builds=%u foreground=%u\n",
        snapshot.builds,unsigned(Bl3Panel::Foreground()!=nullptr));
      sampling_done=true;
    }
    if(key!=Bl3Panel::Action::none)control.requested_at=GetTickCount64();
    if(key==Bl3Panel::Action::toggle){
      control.panel.SaveEnabled(false);
      control.cancelled=true;
      sampling_done=true;
    }else if(key==Bl3Panel::Action::preset||key==Bl3Panel::Action::mode){
      if(key==Bl3Panel::Action::preset)control.Next(out);
      control.reopen=true;
      sampling_done=true;
    }
  }
  report.Write(out,GetTickCount64(),Snapshot(),"Stopping");
  // No scene was admitted, so no RHI marker can acknowledge shutdown.
  if(scene_start.CancelEmpty(cycle)){
    armed=false;
    no_scene=true;
    closed=1;
    render_retired.store(true,std::memory_order_release);
  }
  // Only the RHI thread can drain owners. Timeout never authorizes reuse.
  const auto deadline=GetTickCount64()+10000;
  bool delayed=false;
  while(!failed.load()&&!render_retired.load()){
    control.panel.Poll({},L"Stopping",control.Name(),false);
    if(!delayed&&GetTickCount64()>=deadline){
      report.Write(out,GetTickCount64(),Snapshot(),"awaiting-rhi");
      delayed=true;
    }
    Sleep(8);
  }
  Bl3LiveSession::Log(out,"menu-guard suspended=%u early-drains=%u\n",
    suspended_views.exchange(0),early_drains.exchange(0));
  armed=false;
  const bool detached=SetRenderHooks(false);
  const auto final=Snapshot(detached);
  report.Write(out,GetTickCount64(),final,"Stopped");
  if(final.retired&&final.skipped)
    Bl3LiveSession::Log(out,"pre-prepare skips entry=%u identity=%u drain=%u inputs=%u output=%u\n",
      skipped_stage[0],skipped_stage[1],skipped_stage[2],skipped_stage[3],skipped_stage[4]);
  const bool empty=no_scene.load()&&final.retired&&final.detached&&!final.submitted&&
    !final.retained&&!final.failed&&!final.busy&&!final.order&&!final.replays&&!final.unmatched;
  if(empty)control.refused=!control.cancelled&&!control.reopen;
  if(!(final.CanRestart()||empty)||!Restart())return false;
  route_ready=false;
  if(auto* device=scene_device.exchange(nullptr))device->Release();
  control.panel.Preparation(false,false,0);
  control.panel.ClearProvider();
  return true;
}

DWORD WINAPI Start(void*) noexcept {
  try {
    wchar_t exe[MAX_PATH]{};
    const auto n=GetModuleFileNameW(nullptr,exe,MAX_PATH);
    if(!n||n>=MAX_PATH)return 1;
    const auto path=fs::path(exe).parent_path()/L"BL3Upscaler.log";
    image_base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    wchar_t temp[MAX_PATH+1]{};
    const DWORD len=GetTempPathW(MAX_PATH+1,temp);
    FILE* out=Bl3LiveSession::OpenLog(path.parent_path(),len&&len<=MAX_PATH?temp:L"");

    std::unique_ptr<FILE,decltype(&std::fclose)> log_owner(out,&std::fclose);
    Bl3LiveSession::Log(out,"startup stage=image-check\n");
    if(!ImageMatches(image_base)){Bl3LiveSession::Log(out,"%s","image-refused\n");return 1;}
    overlay::Install(out);
    movie_layout=MatchesImage(BCRYPT_SHA256_ALG_HANDLE,image_base+0x2011690,48,
      "caa54244e7c32762b63cc285c8dd9395437e8c8fa27249a7dea3c4786deb9c91")&&
      MatchesImage(BCRYPT_SHA256_ALG_HANDLE,image_base+0x2013540,12,
      "8cb47702461775169432661115aa9089139d30c72122a0e57809ebbda9250885")&&
      ReadWord(image_base+0x4f652e0+0x60)==image_base+0x2013540;
    const auto root=path.parent_path();
    Bl3LiveSession::Log(out,"stage=settings\n");
    Controls control(root,out);
    unsigned previous=0;
    for(;;){
      const auto api=Graph::Renderer(image_base,ReadWord);
      if(api!=previous){
        previous=api;
        control.panel.Renderer(api);
        Bl3LiveSession::Log(out,"renderer=DX%u options=%s\n",api,api==12?"enabled":"locked");
      }
      if(api==12)break;
      if(PlayingMovie())control.panel.MovieSuspend();
      else control.panel.Poll({},L"Off",control.Name(),false);
      control.panel.WaitInput();
    }
#ifdef BL3_STANDALONE
    Bl3LiveSession::Log(out,"stage=runtime-extraction\n");
    if(!PrepareRuntime(root/L"BL3Upscaler-runtime")){
      Bl3LiveSession::Log(out,"runtime extraction failed error=%lu\n",GetLastError());
      return 1;
    }
#endif
    cache_path=(root/L"BL3Upscaler-cache").wstring();
    feature_path=(root/L"BL3Upscaler-runtime").wstring();
    if(!ReadShader(101,root/L"BL3Upscaler-runtime"/L"convert_compute_taau.cso",shader.data(),3532,
       "8bc808a83f649c3a1f0fc5edec83c70ea29a8bbb17d4b032aa1f501783a1dc48")) {
      Bl3LiveSession::Log(out,"%s","shader-refused\n");return 1;
    }
    if(!ReadShader(102,root/L"BL3Upscaler-runtime"/L"scene_recovery.cso",recovery_shader.data(),1676,
       "bc46b14e93f409f574ebfbe42244e9a70d6594a28fb49529a13604ce2f0f3156")){
      Bl3LiveSession::Log(out,"%s","recovery-shader-refused\n");return 1;
    }
    fsr_warm=new FsrWarmup;
    runtime_device=new private_output::DeviceRuntime(cache_path.c_str(),feature_path.c_str());
    output_pool=new ScenePool;
    CreateDirectoryW(cache_path.c_str(),nullptr);
    if(!control.Wait(out,&root)){return 1;}
    for(unsigned cycle=1;;++cycle){
      if(!ImageMatches(image_base)){Bl3LiveSession::Log(out,"%s","image-refused\n");break;}
      requested_mode=control.panel.Mode();
      control.refused=false;control.cancelled=false;
      Bl3LiveSession::Log(out,"live-start cycle=%u upscaler=%s preset_hint=%ls mode=%u warm=%u\n",
        cycle,control.panel.Int8()?"FSR4-INT8":control.panel.Fsr()?"FSR":"DLSS",control.panel.Fsr()?L"-":control.Name(),requested_mode.load(),unsigned(runtime_device->Ready()));
      const bool restart=Observe(out,cycle,control,root);
      if(restart&&(control.cancelled||control.reopen))
        Bl3LiveSession::Log(out,"switch cycle=%u drain_ms=%llu\n",cycle,GetTickCount64()-control.requested_at);
      Bl3LiveSession::Log(out,"%s",restart?"stock ready\n":"restart-refused\n");
      if(!restart){Beep(440,300);break;}
      if(control.reopen&&Bl3Panel::Foreground())continue;
      control.panel.Toast();
      control.Wait(out);
    }

    return 0;
  }catch(...){return 1;}
}
}

} // namespace

BOOL WINAPI DllMain(HINSTANCE module,DWORD reason,LPVOID) {
  if(reason!=DLL_PROCESS_ATTACH)return TRUE;
  wchar_t host[MAX_PATH]{},path[MAX_PATH]{};
  const auto n=GetModuleFileNameW(nullptr,host,MAX_PATH);
  const auto m=GetModuleFileNameW(module,path,MAX_PATH);
  if(n>=MAX_PATH||m>=MAX_PATH||!bl3::ngx::Bl3LiveSession::PluginPath(host,n,path,m))return TRUE;
  HMODULE retained=nullptr;
  if(GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
      reinterpret_cast<LPCWSTR>(module),&retained)) {
    if(auto thread=CreateThread(nullptr,0,noaa::Start,nullptr,0,nullptr))CloseHandle(thread);
  }
  return TRUE;
}
