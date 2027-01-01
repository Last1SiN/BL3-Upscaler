#pragma once

#include "bl3_d3d12_dispatch_boundary.hpp"
#include <cstddef>
#include <cstring>

namespace bl3::ngx {

// Exact shipping renderer layout. These identities are borrowed from one
// engine graph invocation. The render/RHI owners must pin them separately.
struct Bl3TaauGraphBoundary {
  static constexpr uint32_t kPassTable = 0x04e270c0, kProcess = 0x01c8afa0, kOutput = 0x01c7d080;
  static constexpr uint32_t kMotionTable=0x04dd5388,kMotionProcess=0x01b0cb70;
  static constexpr uint32_t kVelocity=0x01e06320,kVelocityReturn=0x01b110e8;
  static constexpr uint32_t kDirectVelocity=0x01e066d0,kDirectVelocityReturn=0x01e064c3;
  static constexpr uint32_t kVelocityBeginPacket=0x044d5488;
  static constexpr uint32_t kPacketTable = 0x04e1b878, kPacketThunk = 0x01c49940;
  static constexpr uint32_t kPooledTable = 0x04e34798, kTexture2DTable = 0x04db40e8;
  static constexpr uint32_t kPool = 0x064c2560, kFindFree = 0x01ce20b0, kAssign = 0x01c40ad0;
  static constexpr uint32_t kOutputDescription = 0x40, kGraphReference = 0x90, kHistoryPointer = 0x200;
  static constexpr uint32_t kInputHistoryPointer=0x1f8,kViewState=0x1ab0,kViewHistory=0x2e50;
  static constexpr uint32_t kPreviousHistory=0xa60,kOutputHistory=0x10a0,kHistorySize=0x30;
  static constexpr uint32_t kAssignHistory=0x01d8bbb0,kSetComputeTexture=0x01a5cdf0,kSetComputeTextureSlot=7;
  static constexpr uint32_t kComputeExposureSrv=0x1720,kComputeHistorySrv=0x1728,kComputeSrvDirty=0xcf8;
  static constexpr uint32_t kBlackDummy=0x064c3318,kSystemTexturesReady=0x064c338c;
  static constexpr uint32_t kTextureSrv=0x110,kSrvCpuDescriptor=0x28;
  static constexpr uint32_t kAssetName = 0x40, kRenderCommandList = 0x40, kActivePass = 0x28;
  static constexpr uint32_t kPooledFlags = 0x98;
  static constexpr uint32_t kPoolCount = 0x60, kPoolNoCount = 0xb8;
  static constexpr uint64_t kTransient = (1ull << 31) | (1ull << 63);
  static constexpr uint32_t kTargetable = 0x08, kShaderResource = 0x10, kUnorderedView = 0x18;
  static constexpr uint32_t kPacketTexture = 0x10, kPacketContext = 0x20;
  static constexpr uint32_t kTextureResource = 0x90, kNativeResource = 0x18;
  static constexpr uint32_t kDispatchPacketTable = 0x04d8df50, kCopyPacketTable = 0x03f489f0;
  static constexpr uint32_t kDispatchPacketThunk = 0x019ec3e0;
  static constexpr uint32_t kCopyPacketThunk = 0x00469560;
  static constexpr uint32_t kPoolReusePacketTable=0x03f59470,kPoolReusePacketThunk=0x0049f9a0;
  static constexpr uint32_t kLink = 8, kOwnerCount = 0x10, kCursor = 0x30, kEnd = 0x38;
  static constexpr uint32_t kReleaseReturn = 0x01cf292a, kOutputUsers = 0x58;
  static constexpr uint32_t kRunPacketReturn = 0x01ec487b;
  static constexpr uint32_t kReadTransition = 0x01a5dc00, kFlushBarriers = 0x01a72770;
  static constexpr uint32_t kReadTransitionSlot = 25, kBarrierOwner = 0x460;
  static constexpr uint32_t kPendingBarriers = 0xf8, kPendingCount = 0x100;
  static constexpr uint32_t kFindRecordingResource = 0x01080b30, kTransitionTracked = 0x01a60fb0;
  using Signature = Bl3D3D12DispatchBoundary::Signature;
  static constexpr std::array kMotionSignatures{
    Signature{kMotionProcess,0x159,"b33fb2378d3e5c8063ef705d4b1fd62fd278f08205260b9dcb7a7f17178ab9ed"},
    Signature{0x01af7be0,0x3c0,"d7db14d98555e08b68f02af8d1522ccd38b2d85579de73c6ea4e5d4197272141"},
    Signature{0x01af7fa0,0x23c,"5048b1dd5423e3429eed6f38d233c9040cb7fb80fe891183790604ab9a731fa0"},
  };
  static constexpr std::array kSignatures{
    Signature{kOutput, 0x1b, "7ab9eb8614faf173aacd2e52a47dbd8975e44bb4d344e873315c61ebcb239167"},
    Signature{0x01c8c853, 0xe8, "ccde7037a8f6d061b259e0b1bcebecb74d7f0f3548356ca7bff518a34ff2ff21"},
    Signature{0x01ec34f0, 0x15, "3a02633cc40f892811b933bcd1ba861abc89e03627f1e3b21b6ef3ca5a7532bc"},
    Signature{kPacketThunk, 5, "8f2b51a71562b1008129bcfad2c5b5b554f62993541aa7dc40b5abf076ebc067"},
    Signature{0x00437760, 3, "b6cbececf1b07e74f37d57710c68c31f0b92cb08d51093252b321b07542e177b"},
    Signature{kDispatchPacketThunk, 5, "b2ef3f039b0f6010b0045e3234939ee29e0ec359101bd6248775dd1407d6cb12"},
    Signature{0x01ec26c0, 0x1a, "1e4df10b09cb570f4469b81e3fcb5dd6684d0ab359daad2f9e98fb9a24088677"},
    Signature{kReadTransition, 0xeb, "bcca160fb24442bd105d91615cbe40c8069e64180963cdc82b1d3122f54b603d"},
    Signature{kFlushBarriers, 0x38, "0bee0b45733700d453d602e398249c39fa1fbd6fd30cc7348d39bbb7a111e431"},
    Signature{kFindRecordingResource, 0x112, "ba4cd0e4f3ab6843c7c1e28e99640ff7fd9026ff53b84f7cda6fad30ee470cfb"},
    Signature{kTransitionTracked, 0x19b, "46eb3798bd31bc89b77c604a3e8173ba296e095a5feaf5c5e576b3568c7ff985"},
    Signature{0x01a55b20, 0x9e, "37986a4e5e45dd50ea6cbdb55d23252a163f46ab99617e13b1034d37e13e8b0b"},
    Signature{0x01a87c50, 0x28, "e69bf2f97e8666718e47b59ad163b1dc4c19a3f7eaf3671225c131454f662e0b"},
    Signature{0x01a4f5b0, 0x95, "0281feac6d7a2d518c1e7909854d9910d5c57114a6e4e51adca3a03e1dc73159"},
    Signature{0x01a91e10, 0xe0, "f752b2a0b40a6794dba1766176687f8e229c86ad91bd6f9d51dc9475b0b5713a"},
    Signature{0x01a4f530, 0x64, "775b48b9e0fe30f970d12301aba73b5b4f3a50678a44c6f320104963e55fc4ec"},
    Signature{0x01a73860, 0x2a0, "6bdebf35d3cecaaacb89dd0b8eb68d22422e106c2b9246313be960ca437dea3c"},
    Signature{0x01a710e4, 0x2b, "77eafdb44f780c4bc9cb5486af828ce7e9d0e216be72cb4367e6f71eb87e7141"},
    Signature{0x01a718b5, 0x102, "6f6eb3b671e84f294cbb02bf593ac2e400369977d7686d2eeff0e42094da7463"},
    Signature{0x01a71b01, 0xba, "6769b63fb7a3e479a502c63c1e93f246b8d9d3162282aedaf7f956b47729d553"},
    Signature{kFindFree, 0xd9, "1a3f3a1af1291eb99fd3de4cf734e04789dd7ace0a1eef8b0b354cc5106a0839"},
    Signature{0x01cf3e03, 0x40, "02589627bb5ce0f65d398229c7ceb18539ae7687160fa66139def1ca7e424b3a"},
    Signature{0x01ce24f0, 0xb5, "2ce96096f4507dffd0bb515a3ec3b6c78dcaeaeafc22c05dfdcf08c8cfea4378"},
    Signature{kAssign, 0x3d, "3d6e10479fca7a45228202f2b7e0885cdc86d39da12ee9bbde93dd4c5d207165"},
    Signature{0x01a87b40, 0x12, "475c7ae50f26ef3fadbacf2243499db4df6bb7b9cdf546c9ce33d4e7cf499e3e"},
    Signature{0x01a30dd0, 0xe, "fb8952fa8c4e974795bfaaff440b140c87330adb6126ce989a6c70017baf4412"},
    Signature{0x01a82008, 0x20, "7d1e5e476524b8a76a4a3f3b45c1610af9b7ab8ca8dc2978d1f15f7bb7f20e3d"},
    Signature{0x01c8d4a4, 0x1f, "9a39a1b71dc0548d25fd0d1acb8dd47b2228fe30dea2a40debe978675608bad6"},
    Signature{0x01cf28e9, 0x7a, "1487df469519b4a8c359324050b83db98c291b78495cb5ff9688798fc1bc2cbc"},
    Signature{0x01ec4830, 0xf2, "c25c8fe0176a8c423d346bf321edda769e12e9d458281e72560a313ac56ee1d2"},
    Signature{0x01ce22b6, 0x7a, "e3f2ea9b014860fecf71c2d6d236f1aa9bd3e120f077007a22bb6206dae89041"},
    Signature{0x00585c70, 5, "9b2a1ccc666b0b11ef4693c98fd0ef10a99e817cd98035fabcdf1f08106e0be0"},
    Signature{0x01cd9740, 0x18, "bd7a2f544569c9d87df25ef3e0189106a0dc9df7f2474c54f50ae421f01b3a66"},
    Signature{0x01cf2980, 0xc1, "c5fd605cb6447ed945e12facc4f866484861c8d23e11b26a801fabdc0354e857"},
    Signature{0x019eaa10, 0x9a, "b91aef2e1588651e4507d78e1725f935b946a7e5d4aa0d74d909f2c3a98f75ac"},
    Signature{0x01ec3280, 0x1d, "ec21f480ea61be59814bbb9fd6650b3eb51c03e9831d44bb04803d9f98c152ff"},
    Signature{kCopyPacketThunk, 5, "29a14f52565ea4b834bfa49eee5fd39e7c3b788d7137cc2179a0e4de00586b1f"},
    Signature{kPoolReusePacketThunk,5,"86b0ee1290a9bdbe529506bc5ac57f99f51b5430cf42c44c55e54365afbfb1ac"},
    Signature{0x01ec3720,0x2f,"59396aa75dab051a24b17625dbe09719b6dd116068994f4d79bb33de0894a4f0"},
    Signature{0x01a7631a, 0x88, "13712eb2cbe28520d6ed366526a2a67c0c7338fc335aa35028e8d5a050becb53"},
    Signature{0x01c8cf0f, 0x12d, "ba7f08703945e7d2c83345a8a4d3a4cc986ebf4ce2ab403f15f40ed3825912bd"},
    Signature{0x01a75a30, 0x4c, "63a47af5779a18a45245b207fc09d73785e303a52f24504b9dcf5cd1f168a3fb"},
    Signature{0x01c445c8,0x69,"e033a6dcfaa10767bcfc64759d10c06a6460533a49d21da0b84e61c5dead3055"},
    Signature{0x01c76460,0x20,"303c5fca9a22c9f68b9c599fd4131e7fcbb6d053afe2b1fd99e0622208c1074a"},
    Signature{0x01da44fe,7,"5fb688abe8b0eeedac69c88b7597e011dad1b422d3d542cea13a1046f7dccf6c"},
    Signature{0x01da5164,0x28,"03f25a7ca106040bda4341e5c276487b70472ab2df171745bac7949529aa4532"},
    Signature{kAssignHistory,170,"b31558866c70d7dacbd5d8557f16467e4f8cf48af0dc48f4e39d7967086f74b7"},
    Signature{kSetComputeTexture,71,"83ead4781fdd65db356965e68c1a7dc569b1dee643c9d83ae9590c9b7b8c01e8"},
    Signature{0x01a654b0,299,"7b6c9aeb7d363901b5122e845fb9231ae4b8fccb6cd9efdb2dd5e6cf311ce979"},
    Signature{0x01c8b888,0x18,"635691469cae6c9092950f482eb1212ab1bc67315fb7ec974d85382c6e050906"},
    Signature{0x01b0ed84,0xf,"b35f2ca9daf1ed36cefc3eaa8b067c447c978b9dcfdd005bec4b055e25f6338f"},
    Signature{0x01dd3b70,0x1e8,"c6a2ac36a1f4b9d181d6fd1421c778372e64f3d181d091be38f2c54aece25afa"},
    Signature{0x064c9cb8,0x14,"21fc3f955c14305ed66b2f6064de082e8447f29048da3ab7c5c01090c1b722ab"},
    Signature{0x01a71aea,0x17,"0193ba4fedbf4152735bdeb73a70ccb97a3c2b87cc095d153aaac0e85424d1f1"}
  };

  struct Target {
    uintptr_t pooled = 0, rhi_texture = 0, rhi_uav = 0, native = 0;
    bool operator==(const Target&) const = default;
  };
  struct Stock {
    uintptr_t pass = 0, context = 0, command_stream = 0;
    uintptr_t output_reference = 0, history_reference = 0, description = 0, name = 0;
    Target target{};
    bool operator==(const Stock&) const = default;
  };
  static constexpr uint32_t kMaterialTable=0x04e26c80,kMaterialProcess=0x01c85be0;
  static constexpr uint32_t kPipelinePacket=0x04edafe0;
  static constexpr uint32_t kIndexedDrawPacket=0x03f489d0;
  struct MaterialScope {
    uintptr_t pass,context,view,stream,link,owner;
  };
  struct MaterialOutput {
    uintptr_t native,pipeline_ref;
  };

  template<class Read,class Digest>
  bool MatchesMaterialImage(Read&& read,Digest&& digest) const {
    constexpr std::array sites{
      Signature{kMaterialProcess,0x400,"4d0e27594916ecc24482d32aa47280090141a5bc686921323c6abbb87f361419"},
      Signature{kMaterialProcess+0x400,0x400,"a78aad89a0f3a7d8db7659a2d13b0e91ec2fe4411749ab34ac70b8ca843f58df"},
      Signature{kMaterialProcess+0x800,0x2dd,"9fa48a6e2b38d77593d97775cfaf4c353234a8f9031b9e600d01790696027db7"},
      Signature{0x1c8b2a1,0xf9,"51cc901034db334df38343853e4ab84afa79abe16a4df4f6c73a85261496feaa"},
      Signature{0x1c8b619,0x237,"5665a6801e007bd00c1c91712773370c66e5cafb8399d5fe7c283415dd35e5f9"},
      Signature{0x1ca7ac6,0x14e,"6ee3f7e7822bd797d49e3787653dd57266a45c0304ee3be2ce9e8b13619453d8"},
      Signature{0x469570,5,"18c7289c53e5edaf98270a3b963fc3f021ad70c859c496f54a30890897258435"},
      Signature{0x1ec32c0,0x50,"ed7b13e281275cc8fbb728838aaf8a310f9ca8b1c22b1618252b7e944c47ca81"},
      Signature{0x1a730ac,0x25,"bc85b5b00b7bb4993900833988294b78d98b5b4d563065fd7a296d9b92420a51"},
      Signature{0x1a5b952,0x25,"2a3677f8e6ab0ac2bdea11a2a6682c76328e51199f2ac4680adbf85b7a99ad05"},
      Signature{0x1a5bb82,0x26,"60a1cd64cac684bd8aa28e3055dc9d2cd1fd00e2fd7ecc5e7dc84e5baaebe654"},
      Signature{0x1ec39b0,0x45,"3361f49963f61f464f0c43523c14756adfa8f4cda278c0de806f1ff87913a6c5"}
    };
    for(const auto& site:sites)
      if(!digest(base_+site.rva,site.size,site.sha256))return false;
    return read(base_+kMaterialTable+40)==base_+kMaterialProcess&&
      read(base_+kIndexedDrawPacket)==base_+0x00469570&&
      read(base_+kPipelinePacket)==base_+0x01ec39b0&&
      read(base_+Bl3D3D12DispatchBoundary::kContextTable+0x168)==base_+0x01a5b7e0;
  }

  template<class Read>
  std::optional<MaterialScope> StartMaterial(uintptr_t pass,uintptr_t context,Read&& read) const {
    if(Field(read,pass,0)!=base_+kMaterialTable||Field(read,context,kActivePass)!=pass)return {};
    const auto view=Field(read,context,0),stream=Field(read,context,kRenderCommandList);
    const auto link=Field(read,stream,kLink);
    const auto owner=Address(stream,kOwnerCount)?read(stream+kOwnerCount):std::nullopt;
    if(!view||!link||!owner||static_cast<uint8_t>(*owner)||read(link)!=0)return {};
    return MaterialScope{pass,context,view,stream,link,*owner};
  }

  enum class WriterKind { material,depth_fix };

  template<class Read>
  std::optional<MaterialOutput> RasterWriter(const MaterialScope& scope,WriterKind kind,Read&& read) const {
    const bool depth=kind==WriterKind::depth_fix;
    if(Field(read,scope.pass,0)!=base_+(depth?kPassTable:kMaterialTable))return {};
    if(Field(read,scope.context,0)!=scope.view||Field(read,scope.context,kActivePass)!=scope.pass||
       Field(read,scope.context,kRenderCommandList)!=scope.stream)return {};
    const auto owner=Field(read,scope.stream,kOwnerCount);
    const auto first=scope.owner>>32,last=owner>>32;
    if(static_cast<uint32_t>(scope.owner)!=static_cast<uint32_t>(owner)||last<=first||last-first>256)return {};
    uintptr_t link=scope.link,texture=0,pipeline=0;
    bool drawn=false,resolved=false;
    for(auto i=first;i<last;++i) {
      const auto packet=Field(read,link,0),table=Field(read,packet,0);
      if(!table||!Address(packet,kLink))return {};
      if(table==base_+kVelocityBeginPacket) {
        if(texture||static_cast<uint32_t>(Field(read,packet,0xd0))!=1)return {};
        if(depth) {
          if(!Address(packet,0x1a8)||read(packet+0x10)!=0||read(packet+0x1a8)!=0x200010000ull)return {};
          texture=Field(read,packet,0x1a0);
        } else {
          texture=Field(read,packet,0x10);
        }
        if(!texture)return {};
      } else if(table==base_+kPipelinePacket) {
        if(!texture||pipeline)return {};
        pipeline=Field(read,packet,0x10);
        if(!pipeline)return {};
      } else if(table==base_+kIndexedDrawPacket) {
        if(!pipeline||drawn||!Field(read,packet,0x10)||(!Address(packet,0x18)||read(packet+0x18)!=0))return {};
        const auto vertices=Field(read,packet,0x20);
        const auto indices=Field(read,packet,0x28);
        // BL3 draws the rectangle as a single triangle or an indexed quad.
        const bool triangle=vertices==(uint64_t{3}<<32)&&indices==((uint64_t{1}<<32)|6);
        const bool quad=vertices==(uint64_t{4}<<32)&&indices==(uint64_t{2}<<32);
        if((!triangle&&!quad)||static_cast<uint32_t>(Field(read,packet,0x30))!=1)return {};
        drawn=true;
      } else if(table==base_+kDispatchPacketTable) {
        if(!depth||!drawn||resolved)return {};
        resolved=true;
      } else if(table==base_+kCopyPacketTable) {
        if(depth)return {};
        if(!drawn||resolved||Field(read,packet,0x40)!=texture||Field(read,packet,0x48)!=texture)return {};
        resolved=true;
      }
      link=packet+kLink;
    }
    const auto native=NativeTexture(texture,read);
    if(!resolved||!native||link!=Field(read,scope.stream,kLink)||read(link)!=0)return {};
    return MaterialOutput{native,pipeline};
  }

  template<class Read,class Match>
  bool MatchesWriterShader(uintptr_t pipeline,WriterKind kind,Read&& read,Match&& match) const {
    if(!pipeline)return false;
    const auto shader=Field(read,pipeline,0x38);
    if(!shader)return false;
    // BL3 copies the 16-byte D3D12_SHADER_BYTECODE at shader + 0x48
    // directly into the PS field of its graphics pipeline descriptor.
    const bool depth=kind==WriterKind::depth_fix;
    const uint32_t size=depth?336:6580;
    const auto digest=depth?"74886687d3157331250d5af78bdb43f109acfb40dff0901f0a9606b3972b947c":
      "a3ee89e75e8aa47a81f2012fae1f42624c8eea349923ec7d1afe6dc9d1da8dab";
    if(Field(read,shader,0x50)!=size)return false;
    const auto data=Field(read,shader,0x48);
    return data&&data<=UINTPTR_MAX-size&&
      match(data,size,digest);
  }

  template<class Read,class Writable>
  uintptr_t MarkMaterial(const MaterialScope& scope,uintptr_t table,uint64_t token,Read&& read,Writable&& writable) const {
    if(!table||!token)return 0;
    return AppendObservationPacket(scope.stream,scope.pass,0x110,scope.context,table,token,read,writable);
  }

  struct MotionCorrection {
    uintptr_t pass,context,stream,view,link,pooled,texture,native;
    uint64_t owner_count;
  };
  struct VelocityScope {
    uintptr_t renderer,stream,output,link;
    uint64_t owner_count;
  };
  struct VelocityTarget {
    uintptr_t pooled,texture,native;
  };
  struct PrimaryHistory {
    uintptr_t view_state=0,view_input=0,persistent_input=0,persistent_output=0;
    bool operator==(const PrimaryHistory&) const = default;
  };
  using AssignHistoryFn=uintptr_t (*)(uintptr_t,const uintptr_t*);
  using SetComputeTextureFn=void (*)(uintptr_t,uintptr_t,uint32_t,uintptr_t);
  struct ZeroHistoryTexture {
    uintptr_t pooled=0,texture=0,native=0,srv=0,cpu_descriptor=0;
    bool operator==(const ZeroHistoryTexture&) const = default;
  };

  // FindFreeElement's boolean describes the allocator outcome. The real
  // out-reference, including its AddRef, is the lifetime authority.
  using FindFreeFn = bool (*)(uintptr_t pool, uintptr_t command_stream, uintptr_t desc,
      uintptr_t* out_reference, uintptr_t name, bool flag1, bool flag2);
  using AssignFn = uintptr_t* (*)(uintptr_t* reference, uintptr_t pooled);
  struct PoolMethods {
    FindFreeFn find = nullptr;
    AssignFn assign = nullptr;
  };
  using TransitionFn = void (*)(uintptr_t context,uint32_t access,const uintptr_t* textures,uint32_t count,bool tracked);
  using FlushBarriersFn = void (*)(uintptr_t barrier_owner);
  struct BarrierMethods { TransitionFn transition; FlushBarriersFn flush; };
  struct BarrierBatch { uintptr_t handle=0,entries=0; uint32_t count=0; };
  struct DeferredBarrier { uintptr_t object; uint32_t state,subresource; };
  static_assert(sizeof(DeferredBarrier)==0x10);
  using FindRecordingResourceFn = int32_t* (*)(uintptr_t map,int32_t* index,uintptr_t object);
  using TransitionTrackedFn = void (*)(uintptr_t barrier_owner,uintptr_t object,uint32_t state,uint32_t subresource);
  struct TrackedBarrierMethods { FindRecordingResourceFn find; TransitionTrackedFn transition; FlushBarriersFn flush; };
  class PooledLease {
   public:
    PooledLease(const PooledLease&) = delete;
    PooledLease& operator=(const PooledLease&) = delete;
    PooledLease(PooledLease&& other) noexcept
      : assign_(other.assign_), reference_(std::exchange(other.reference_, 0)), target_(other.target_) {}
    // Engine reference release. This lease belongs to the render thread.
    ~PooledLease() { if (reference_) assign_(&reference_, 0); }
    const Target& Get() const noexcept { return target_; }
    // Preserve the actual engine reference when retirement cannot be proven.
    void Abandon() noexcept { reference_ = 0; }

   private:
    friend struct Bl3TaauGraphBoundary;
    explicit PooledLease(AssignFn assign) noexcept : assign_(assign) {}
    AssignFn assign_;
    uintptr_t reference_ = 0;
    Target target_{};
  };
  struct PooledPair {
    PooledLease stock;
    PooledLease detached;
    void Abandon() noexcept { stock.Abandon(); detached.Abandon(); }
  };

  template<class ReadWord, class MatchesDigest>
  static std::optional<Bl3TaauGraphBoundary> Resolve(uintptr_t base, uint32_t size, uint32_t timestamp,
      ReadWord&& read, MatchesDigest&& matches) {
    using Rhi = Bl3D3D12DispatchBoundary;
    if (!base || size != Rhi::kImageSize || timestamp != Rhi::kImageTimestamp ||
        base > std::numeric_limits<uintptr_t>::max() - size)
      return {};
    if (read(base + kDispatchPacketTable) != base + kDispatchPacketThunk ||
        read(base + kCopyPacketTable) != base + kCopyPacketThunk ||
        read(base + kPoolReusePacketTable) != base + kPoolReusePacketThunk ||
        read(base + Rhi::kContextTable + 23*8) != base + 0x01a75a30 ||
        read(base + Rhi::kContextTable + kSetComputeTextureSlot*8) != base + kSetComputeTexture ||
        read(base + Rhi::kContextTable + kReadTransitionSlot*8) != base + kReadTransition ||
        read(base + kPassTable + 5*8) != base + kProcess || read(base + kPassTable + 7*8) != base + kOutput ||
        read(base + kPacketTable) != base + kPacketThunk ||
        read(base + kPooledTable + 2*8) != base + 0x00585c70 ||
        read(base + kPooledTable + 5*8) != base + 0x01cd9740 ||
        read(base + kPooledTable + 6*8) != base + 0x01cf2980 ||
        read(base + kTexture2DTable + 7*8) != base + 0x01a87b40 ||
        read(base + kTexture2DTable + 9*8) != base + 0x01a30dd0 ||
        read(base + Rhi::kContextTable + 40*8) != base + 0x00437760)
      return {};
    for (const auto& sig : kSignatures)
      if (!matches(base + sig.rva, sig.size, sig.sha256))
        return {};
    return Bl3TaauGraphBoundary{base};
  }

  // Only the known single-texture path is accepted. Distinct renderable and
  // sampleable RHI textures require an additional authenticated resolve.
  template<class ReadWord>
  std::optional<Target> ReadTarget(uintptr_t pooled, ReadWord&& read) const {
    if (!Address(pooled, kPooledFlags) || Field(read, pooled, 0) != base_ + kPooledTable)
      return {};
    // Both descriptor flag words can flow into resource creation. The
    // render-target pool can assign transient backing even for a new object.
    const auto flags = read(pooled + kPooledFlags);
    if (!flags || (*flags & kTransient))
      return {};
    const auto texture = Field(read, pooled, kTargetable);
    const auto uav = Field(read, pooled, kUnorderedView);
    if (!texture || !uav || Field(read, pooled, kShaderResource) != texture)
      return {};
    const auto native = NativeTexture(texture, read);
    if (!native)
      return {};
    return Target{pooled, texture, uav, native};
  }

  template<class ReadWord>
  uintptr_t NativeTexture(uintptr_t texture, ReadWord&& read) const {
    if (Field(read, texture, 0) != base_ + kTexture2DTable)
      return 0;
    return Field(read, Field(read, texture, kTextureResource), kNativeResource);
  }

  // The primary graph constructor supplies these exact two history arguments.
  // A shared graph vtable alone cannot identify the owning view.
  template<class ReadWord>
  std::optional<PrimaryHistory> ReadPrimaryHistory(uintptr_t pass,uintptr_t context,ReadWord&& read) const {
    if(Field(read,pass,0)!=base_+kPassTable||Field(read,context,kActivePass)!=pass)return {};
    const auto view=Field(read,context,0),state=Field(read,view,kViewState);
    if(!Address(view,kViewHistory+kHistorySize)||!Address(state,kOutputHistory+kHistorySize))return {};
    const PrimaryHistory primary{state,view+kViewHistory,state+kPreviousHistory,state+kOutputHistory};
    if(Field(read,pass,kInputHistoryPointer)!=primary.view_input||Field(read,pass,kHistoryPointer)!=primary.persistent_output||
       Intersects(primary.view_input,kHistorySize,primary.persistent_input,kHistorySize)||
       Intersects(primary.view_input,kHistorySize,primary.persistent_output,kHistorySize))return {};
    return primary;
  }

  // Called before a successor's original graph Process on its owning render
  // thread. The preceding output stays pinned by the caller. Preserve the
  // engine-authored shape/exposure metadata and all neighbouring histories.
  template<class ReadWord,class Writable>
  bool ClearPrimaryHistory(uintptr_t pass,uintptr_t context,uintptr_t expected_state,const PooledLease& preceding,
      AssignHistoryFn assign,ReadWord&& read,Writable&& writable) const {
    const auto primary=ReadPrimaryHistory(pass,context,read);
    if(!assign||!primary||primary->view_state!=expected_state||!preceding.reference_||
       ReadTarget(preceding.target_.pooled,read)!=preceding.target_)return false;
    const std::array records{primary->view_input,primary->persistent_input};
    std::array<std::array<uintptr_t,kHistorySize/sizeof(uintptr_t)>,2> copies{};
    for(size_t i=0;i<records.size();++i) {
      if(!writable(records[i],kHistorySize))return false;
      for(size_t j=0;j<copies[i].size();++j) {
        const auto word=read(records[i]+j*sizeof(uintptr_t));
        if(!word)return false;
        copies[i][j]=*word;
      }
      if(copies[i][0]!=preceding.target_.pooled||
         (copies[i][1]&&copies[i][1]!=preceding.target_.pooled))return false;
      copies[i][0]=copies[i][1]=0;
    }
    for(size_t i=0;i<records.size();++i)assign(records[i],copies[i].data());
    for(const auto record:records)
      if(read(record)!=uintptr_t{0}||read(record+sizeof(uintptr_t))!=uintptr_t{0})return false;
    return true;
  }

  // This clears the engine cache entry on its active RHI recording. The
  // native descriptor table still needs an independent typed-null witness.
  template<class ReadWord>
  bool ClearComputeHistory(uintptr_t context,uintptr_t list,uintptr_t shader,SetComputeTextureFn set,ReadWord&& read) const {
    using Rhi=Bl3D3D12DispatchBoundary;
    const Rhi rhi{base_+Rhi::kContextTable,0,0};
    if(!shader||!set||!rhi.OwnsCurrentList(context,list,read)||!Address(context,kComputeHistorySrv)||
       read(rhi.table+kSetComputeTextureSlot*8)!=base_+kSetComputeTexture)return false;
    const auto exposure=read(context+kComputeExposureSrv),history=read(context+kComputeHistorySrv);
    if(!exposure||!history||!read(context+kComputeSrvDirty))return false;
    set(context,shader,5,0);
    const auto dirty=read(context+kComputeSrvDirty);
    return rhi.OwnsCurrentList(context,list,read)&&read(context+kComputeExposureSrv)==exposure&&
      read(context+kComputeHistorySrv)==uintptr_t{0}&&dirty&&(!*history||(*dirty&(1ull<<5)));
  }

  // Load the sampleable side of the engine-owned 1x1 transparent black
  // texture. Its render-target side can be a different RHI allocation.
  template<class ReadWord>
  std::optional<ZeroHistoryTexture> ReadZeroHistoryTexture(ReadWord&& read) const {
    const auto ready=Field(read,base_,kSystemTexturesReady);
    const auto pooled=Field(read,base_,kBlackDummy);
    if(static_cast<uint8_t>(ready)!=1||Field(read,pooled,0)!=base_+kPooledTable)return {};
    const auto texture=Field(read,pooled,kShaderResource);
    const auto native=NativeTexture(texture,read),srv=Field(read,texture,kTextureSrv);
    const auto cpu_descriptor=Field(read,srv,kSrvCpuDescriptor);
    if(!native||!cpu_descriptor)return {};
    return ZeroHistoryTexture{pooled,texture,native,srv,cpu_descriptor};
  }

  // Run on the mandatory stock dispatch packet's RHI owner after the
  // game's parameter packets. The caller authenticates the native SRV and
  // pins the engine recording/texture through execution.
  template<class ReadWord>
  bool BindZeroComputeHistory(uintptr_t context,uintptr_t list,uintptr_t shader,uintptr_t expected_history,
      const ZeroHistoryTexture& zero,SetComputeTextureFn set,ReadWord&& read) const {
    using Rhi=Bl3D3D12DispatchBoundary;
    const Rhi rhi{base_+Rhi::kContextTable,0,0};
    if(!shader||!expected_history||expected_history==zero.srv||!set||
       !rhi.OwnsCurrentList(context,list,read)||!Address(context,kComputeHistorySrv)||
       read(rhi.table+kSetComputeTextureSlot*8)!=base_+kSetComputeTexture||
       ReadZeroHistoryTexture(read)!=zero)return false;
    const auto exposure=read(context+kComputeExposureSrv);
    if(!exposure||!*exposure||*exposure==zero.srv||
       read(context+kComputeHistorySrv)!=expected_history||!read(context+kComputeSrvDirty))return false;
    set(context,shader,5,zero.texture);
    const auto dirty=read(context+kComputeSrvDirty);
    return rhi.OwnsCurrentList(context,list,read)&&read(context+kComputeExposureSrv)==exposure&&
      read(context+kComputeHistorySrv)==zero.srv&&dirty&&(*dirty&(1ull<<5));
  }

  // The caller has just forwarded the stock Process on the render thread.
  // The history object owns a separate reference to the exact original pool
  // target. Nothing may retarget the graph before this snapshot is checked.
  template<class ReadWord>
  std::optional<Stock> CaptureAfterProcess(uintptr_t pass, uintptr_t context, ReadWord&& read) const {
    if (!Address(pass, kHistoryPointer) || Field(read, pass, 0) != base_ + kPassTable ||
        Field(read, context, kActivePass) != pass)
      return {};
    const auto graph = pass + kGraphReference;
    const auto history = Field(read, pass, kHistoryPointer);
    const auto stream = Field(read, context, kRenderCommandList);
    const auto name = Field(read, pass + kOutputDescription, kAssetName);
    const auto target = ReadTarget(Field(read, graph, 0), read);
    if (!target || !stream || !name || !history || history == graph || Field(read, history, 0) != target->pooled)
      return {};
    return Stock{pass, context, stream, graph, history, pass + kOutputDescription, name, *target};
  }

  // Compare to the resource independently captured from native TAAU u0 and
  // to the native list on which that exact dispatch was recorded.
  template<class ReadWord>
  bool MatchesOutputPacket(const Stock& stock, uintptr_t packet, uintptr_t executing_stream,
      uintptr_t observed_stock_uav, uintptr_t observed_list, ReadWord&& read) const {
    using Rhi = Bl3D3D12DispatchBoundary;
    if (executing_stream != stock.command_stream || !observed_stock_uav || !observed_list ||
        stock.target.native != observed_stock_uav || ReadTarget(stock.target.pooled, read) != stock.target ||
        Field(read, packet, 0) != base_ + kPacketTable ||
        Field(read, packet, kPacketTexture) != stock.target.rhi_texture)
      return false;
    const auto context = Field(read, executing_stream, kPacketContext);
    return Rhi{base_ + Rhi::kContextTable, 0, 0}.OwnsCurrentList(context, observed_list, read);
  }

  // The stock allocator returns a retained engine object. Keep the graph
  // and stock history untouched until a separate engine owner proves the
  // fallback copy can run before the first graph consumer.
  template<class ReadWord>
  std::optional<Target> DetachedTarget(const Stock& stock, uintptr_t pooled, ReadWord&& read) const {
    if (CaptureAfterProcess(stock.pass, stock.context, read) != stock)
      return {};
    const auto target = ReadTarget(pooled, read);
    if (!target || target->pooled == stock.target.pooled || target->rhi_texture == stock.target.rhi_texture ||
        target->rhi_uav == stock.target.rhi_uav || target->native == stock.target.native)
      return {};
    return target;
  }

  // Preflight while the render thread still owns the graph invocation.
  // This operation can allocate native RHI resources. It deliberately leaves
  // the graph reference and the history reference untouched.
  template<class ReadWord>
  std::optional<PooledLease> AllocateDetached(const Stock& stock, PoolMethods methods, ReadWord&& read) const {
    if (!methods.find || !methods.assign || CaptureAfterProcess(stock.pass, stock.context, read) != stock)
      return {};
    PooledLease lease(methods.assign);
    methods.find(base_ + kPool, stock.command_stream, stock.description, &lease.reference_, stock.name, true, true);
    const auto target = DetachedTarget(stock, lease.reference_, read);
    if (!target || PooledCount(lease.reference_, read).value_or(0) < 2)
      return {};
    lease.target_ = *target;
    return std::optional{std::move(lease)};
  }

  template<class Read,class Match>
  static std::optional<Bl3TaauGraphBoundary> ResolvePool(uintptr_t base,Read read,Match match) {
    if(!base||base>UINTPTR_MAX-Bl3D3D12DispatchBoundary::kImageSize||
       read(base+kPooledTable+5*8)!=base+0x01cd9740||
       read(base+kPooledTable+6*8)!=base+0x01cf2980||
       read(base+kTexture2DTable+7*8)!=base+0x01a87b40||
       read(base+kTexture2DTable+9*8)!=base+0x01a30dd0)return {};
    unsigned sites=0;
    for(const auto& sig:kSignatures)if(sig.rva==kFindFree||sig.rva==kAssign){
      if(!match(base+sig.rva,sig.size,sig.sha256))return {};
      ++sites;
    }
    if(sites!=2)return {};
    return Bl3TaauGraphBoundary{base};
  }

  // AA-off pool request. Clone only the description, never the object's
  // reference count, graph links or texture pointers. The caller retains
  // the source and owns the returned lease on the render thread.
  template<class Read>
  std::optional<PooledLease> AllocateSceneOutput(uintptr_t stream,uintptr_t source,
      uint64_t display,PoolMethods methods,Read read) const {
    if(!stream||!methods.find||!methods.assign||!PooledCount(source,read)||
       uint32_t(display)>16384||display>>32>16384)return {};
    const auto original=NativeTexture(Field(read,source,kShaderResource),read);
    if(!original)return {};
    alignas(16) std::array<uint32_t,20> desc{};
    for(unsigned i=0;i<10;++i){
      auto w=read(source+0x68+8*i);
      if(!w)return {};
      desc[2*i]=uint32_t(*w);desc[2*i+1]=uint32_t(*w>>32);
    }
    if(!desc[5]||!desc[6]||desc[5]>uint32_t(display)||desc[6]>display>>32||
       desc[7]||desc[9]!=0x10000||uint16_t(desc[10])!=1||(desc[11]!=9&&desc[11]!=10)||
       ((desc[12]|desc[13])&0x80000000u))return {};
    desc[5]=uint32_t(display);desc[6]=uint32_t(display>>32);
    desc[11]=10; // Always give NGX/FSR a separate RGBA16F output.
    desc[13]|=0x10000; // FindFree + 0xb00 builds the per-mip UAVs
    static constexpr wchar_t name[]=L"BL3UpscalerScene";
    const auto label=reinterpret_cast<uintptr_t>(name);
    desc[16]=uint32_t(label);desc[17]=uint32_t(label>>32);
    PooledLease lease(methods.assign);
    methods.find(base_+kPool,stream,reinterpret_cast<uintptr_t>(desc.data()),
                 &lease.reference_,label,true,true);
    const auto out=lease.reference_;
    const auto target=ReadTarget(out,read);
    if(!target||out==source||target->native==original||PooledCount(out,read)!=2||
       read(out+0x7c)!=display||uint32_t(read(out+0x94).value_or(0))!=10)return {};
    lease.target_=*target;
    return std::optional{std::move(lease)};
  }

  class BeforeProcess {
   private:
    friend struct Bl3TaauGraphBoundary;
    uintptr_t pass = 0, context = 0, stream = 0, link = 0, owner_count = 0;
  };

  template<class ReadWord>
  std::optional<BeforeProcess> StartProcess(uintptr_t pass, uintptr_t context, ReadWord&& read) const {
    if (Field(read, pass, 0) != base_ + kPassTable || Field(read, context, kActivePass) != pass)
      return {};
    BeforeProcess prefix;
    prefix.pass = pass;
    prefix.context = context;
    prefix.stream = Field(read, context, kRenderCommandList);
    prefix.link = Field(read, prefix.stream, kLink);
    if (!Address(prefix.stream, kEnd) || !Address(prefix.link, 0))
      return {};
    const auto end = read(prefix.link);
    const auto owner = read(prefix.stream + kOwnerCount);
    if (!end || *end || !owner)
      return {};
    prefix.owner_count = *owner;
    return prefix;
  }

  template<class Read>
  std::optional<MaterialOutput> DepthFix(const BeforeProcess& prefix,uintptr_t view,Read&& read) const {
    return RasterWriter({prefix.pass,prefix.context,view,prefix.stream,prefix.link,prefix.owner_count},
                        WriterKind::depth_fix,read);
  }

  // The no-op texture packet exists on both engine paths. Walk only the
  // commands added within the current Process and require a single matching
  // compute dispatch followed by its output-zero texture packet.
  template<class ReadWord>
  bool AuthoredDirectCompute(const BeforeProcess& prefix, const Stock& stock,
      const std::array<uint32_t, 3>& groups, ReadWord&& read, uintptr_t* output_packet = nullptr,
      uintptr_t* producer_packet = nullptr, uintptr_t* producer_link = nullptr) const {
    if (output_packet) *output_packet = 0;
    if (producer_packet) *producer_packet = 0;
    if (producer_link) *producer_link = 0;
    if (!prefix.link || prefix.pass != stock.pass || prefix.context != stock.context ||
        prefix.stream != stock.command_stream || !Address(prefix.stream, kEnd) ||
        !groups[0] || !groups[1] || groups[2] != 1 || CaptureAfterProcess(stock.pass, stock.context, read) != stock)
      return false;
    const auto owner = read(prefix.stream + kOwnerCount);
    const auto count_before = static_cast<uint32_t>(prefix.owner_count >> 32);
    if (!owner || static_cast<uint32_t>(*owner) != static_cast<uint32_t>(prefix.owner_count))
      return false;
    const auto count_after = static_cast<uint32_t>(*owner >> 32);
    if (count_after <= count_before || count_after - count_before > 256)
      return false;
    uintptr_t dispatch = 0;
    uintptr_t dispatch_link = 0;
    uintptr_t output = 0;
    uintptr_t link = prefix.link;
    for (uint32_t i = count_before; i < count_after; ++i) {
      const auto packet = Field(read, link, 0);
      const auto table = Field(read, packet, 0);
      if (!Address(packet, kPacketTexture) || !table || table == base_ + kCopyPacketTable)
        return false;
      if (table == base_ + kDispatchPacketTable) {
        const auto xy = read(packet + 0x10);
        const auto z = read(packet + 0x18);
        if (dispatch || !xy || *xy != ((uint64_t(groups[1]) << 32) | groups[0]) ||
            !z || static_cast<uint32_t>(*z) != groups[2])
          return false;
        dispatch = packet;
        dispatch_link = link;
      }
      if (table == base_ + kPacketTable && Field(read, packet, kPacketTexture) == stock.target.rhi_texture) {
        if (!dispatch || output)
          return false;
        output = packet;
      }
      link = packet + kLink;
    }
    if (!dispatch || !output || link != Field(read, prefix.stream, kLink) || read(link) != 0)
      return false;
    if (output_packet) *output_packet = output;
    if (producer_packet) *producer_packet = dispatch;
    if (producer_link) *producer_link = dispatch_link;
    return true;
  }

  bool FromRhiIterator(uintptr_t caller) const noexcept {return caller==base_+kRunPacketReturn;}

  template<class ReadWord,class MatchesDigest>
  bool MatchesMotionImage(ReadWord&& read,MatchesDigest&& matches) const {
    if(Field(read,base_+kMotionTable,5*8)!=base_+kMotionProcess)return false;
    for(const auto& site:kMotionSignatures)
      if(!matches(base_+site.rva,site.size,site.sha256))return false;
    return true;
  }

  template<class ReadWord,class MatchesDigest>
  bool MatchesVelocityImage(ReadWord&& read,MatchesDigest&& matches) const {
    constexpr std::array sites{
      Signature{kVelocity,0x353,"4a941c26d88327eb6d932b4cd2c53d7bf214c8ebe1501b483ad672e84f84fe85"},
      Signature{kVelocityReturn-5,5,"bba913aae2af5210fdf07118bd2a8b19b6ddd058a1cb6cfbf8dca89e9fc206fe"},
      Signature{kDirectVelocity,0x300,"040fadb267db186dcb6172b0f8e28744ef8f9bc7a3932a6f39575425122dd770"},
      Signature{kDirectVelocity+0x300,0x140,"306b69b1ce618a8784e35c3a997bc73d9e3b423039d7f301eaaa10568c418f49"},
      Signature{0x01dfa037,0x35,"b662b587f8af3fa717197dcd5ce2eec63df0c64cac973a7a42c7da7b217bc6d8"},
      Signature{0x00c72610,0x15,"7234d9fb4e5309e60d8ae8f68196917ac87ce61276f11044df25af65e1b7e085"},
      Signature{0x01ec35a0,0x15,"bbc502a70a44675fb49274754d893eceaa430e9d669b1b3e4c2ce786f0298641"},
      Signature{0x01ec3280,0x18,"5d52ff94182d07fb79bc91a20f07836ee2adfe11e8844ad4a34432f4d0db8580"},
      Signature{0x00c63b80,0x310,"0b9f97d646a890fbb5226e706d38cb81adc95803c79021f1c5137b390c379175"},
      Signature{0x00c63680,0x17e,"a2d30961c690529f6ee0b44a7e8ce9aeb65efd7324fa78d380bb39b029f33ba7"}
    };
    if(read(base_+kVelocityBeginPacket)!=base_+0x00c72610)return false;
    for(const auto& site:sites)
      if(!matches(base_+site.rva,site.size,site.sha256))return false;
    return true;
  }

  template<class ReadWord>
  std::optional<VelocityScope> StartVelocity(uintptr_t caller,uintptr_t renderer,uintptr_t stream,
      uintptr_t output,ReadWord&& read) const {
    if(caller!=base_+kVelocityReturn||!renderer||!output||read(output)!=0)return {};
    const auto link=Field(read,stream,kLink);
    const auto owner=Address(stream,kOwnerCount)?read(stream+kOwnerCount):std::nullopt;
    if(!owner||static_cast<uint8_t>(*owner)||!link||read(link)!=0)return {};
    return VelocityScope{renderer,stream,output,link,*owner};
  }

  // The direct writer runs synchronously between the clear-and-bind and the
  // outer function's resolve. Parallel and scene-owned velocity need their own proof.
  template<class ReadWord>
  std::optional<VelocityTarget> ReadDirectVelocity(const VelocityScope& scope,uintptr_t caller,
      uintptr_t renderer,uintptr_t stream,uintptr_t output,ReadWord&& read) const {
    if(caller!=base_+kDirectVelocityReturn||renderer!=scope.renderer||stream!=scope.stream||output!=scope.output)return {};
    const auto pooled=Field(read,output,0);
    const auto flags=Address(pooled,kPooledFlags)?read(pooled+kPooledFlags):std::nullopt;
    const auto texture=Field(read,pooled,kTargetable);
    const auto native=NativeTexture(texture,read);
    if(Field(read,pooled,0)!=base_+kPooledTable||!flags||(*flags&kTransient)||!native||
       Field(read,pooled,kShaderResource)!=texture)return {};
    const auto count=Field(read,stream,kOwnerCount);
    const auto start=scope.owner_count>>32,end=count>>32;
    if(static_cast<uint32_t>(scope.owner_count)!=static_cast<uint32_t>(count)||end<=start||end-start>32)return {};
    auto link=scope.link;
    uintptr_t clear=0;
    for(auto i=start;i<end;++i) {
      const auto packet=Field(read,link,0);
      const auto table=Field(read,packet,0);
      if(!table||!Address(packet,kLink))return {};
      if(table==base_+kVelocityBeginPacket) {
        const auto actions=Field(read,packet,0xd0);
        if(clear||Field(read,packet,0x10)!=texture||static_cast<uint8_t>(Field(read,packet,0x20))!=2||
           static_cast<uint32_t>(actions)!=1||static_cast<uint8_t>(actions>>32)!=1)return {};
        clear=packet;
      }
      link=packet+kLink;
    }
    if(!clear||link!=Field(read,stream,kLink)||read(link)!=0)return {};
    return VelocityTarget{pooled,texture,native};
  }

  template<class ReadWord,class Writable>
  uintptr_t MarkVelocity(const VelocityScope& scope,const VelocityTarget& target,uintptr_t writer_link,
      uintptr_t marker_table,uint64_t epoch,ReadWord&& read,Writable&& writable) const {
    if(!marker_table||!epoch||Field(read,scope.output,0)!=target.pooled||
       Field(read,target.pooled,kTargetable)!=target.texture||Field(read,target.pooled,kShaderResource)!=target.texture||
       NativeTexture(target.texture,read)!=target.native)return 0;
    const auto resolve=Field(read,writer_link,0);
    if(Field(read,resolve,0)!=base_+kCopyPacketTable||Field(read,resolve,0x40)!=target.texture||
       Field(read,resolve,0x48)!=target.texture||!Address(resolve,kLink)||
       Field(read,scope.stream,kLink)!=resolve+kLink||read(resolve+kLink)!=0)return 0;
    return AppendObservationPacket(scope.stream,scope.output,sizeof(uintptr_t),scope.renderer,marker_table,epoch,read,writable);
  }

  // This is the partial raster correction. It provides no evidence about
  // the existing pixels the draw discards or the lifetime of those writes.
  template<class ReadWord>
  std::optional<MotionCorrection> StartMotionCorrection(uintptr_t pass,uintptr_t context,ReadWord&& read) const {
    if(Field(read,pass,0)!=base_+kMotionTable||Field(read,context,kActivePass)!=pass)return {};
    const auto view=Field(read,context,0);
    if(static_cast<uint32_t>(Field(read,view,0x1a10))!=2||
       !static_cast<uint32_t>(Field(read,base_,0x064c17c4)))return {};
    const auto pooled=Field(read,pass,0xa8);
    const auto flags=Address(pooled,kPooledFlags)?read(pooled+kPooledFlags):std::nullopt;
    const auto texture=Field(read,pooled,kTargetable);
    if(Field(read,pooled,0)!=base_+kPooledTable||!flags||(*flags&kTransient)||
       !texture||Field(read,pooled,kShaderResource)!=texture)return {};
    const auto native=NativeTexture(texture,read);
    const auto stream=Field(read,context,kRenderCommandList);
    const auto link=Field(read,stream,kLink);
    const auto owner=Address(stream,kOwnerCount)?read(stream+kOwnerCount):std::nullopt;
    if(!native||!owner||!link||read(link)!=0)return {};
    return MotionCorrection{pass,context,stream,view,link,pooled,texture,native,*owner};
  }

  template<class ReadWord,class Writable>
  uintptr_t MarkMotionCorrection(const MotionCorrection& before,uintptr_t marker_table,uint64_t epoch,
      ReadWord&& read,Writable&& writable) const {
    constexpr uint32_t kRenderTargetsPacket=0x03f59440;
    if(!marker_table||!epoch||Field(read,before.context,0)!=before.view||
       Field(read,before.context,kRenderCommandList)!=before.stream||
       Field(read,before.context,kActivePass)!=before.pass||Field(read,before.pass,0xa8)!=before.pooled||
       Field(read,before.pooled,kTargetable)!=before.texture||Field(read,before.pooled,kShaderResource)!=before.texture||
       NativeTexture(before.texture,read)!=before.native)return 0;
    const auto count=Field(read,before.stream,kOwnerCount);
    const auto first=before.owner_count>>32;
    const auto last=count>>32;
    if(static_cast<uint32_t>(before.owner_count)!=static_cast<uint32_t>(count)||last<=first||last-first>256)return 0;
    auto link=before.link;
    bool selected=false;
    for(auto i=first;i<last;++i) {
      const auto packet=Field(read,link,0);
      const auto table=Field(read,packet,0);
      if(!table||!Address(packet,kLink))return 0;
      if(table==base_+kRenderTargetsPacket&&static_cast<uint32_t>(Field(read,packet,0x10))==2&&
         Field(read,packet,0x30)==before.texture) {
        if(selected||i==last-1)return 0;
        selected=true;
      }
      link=packet+kLink;
    }
    if(!selected||link!=Field(read,before.stream,kLink))return 0;
    return AppendObservationPacket(before.stream,before.pass,0xb0,before.context,marker_table,epoch,read,writable);
  }

  template<class ReadWord>
  uintptr_t ExecutingPacketTexture(uintptr_t packet, ReadWord&& read) const {
    return Field(read, packet, 0) == base_ + kPacketTable ? Field(read, packet, kPacketTexture) : 0;
  }

  // The caller has already run its consumer Process. The following stock
  // instructions will decrement this output's final authoring dependency.
  template<class ReadWord, class Writable>
  uintptr_t AppendTerminal(const Stock& stock, uintptr_t caller, uintptr_t pass, uint32_t index,
      uintptr_t output, uintptr_t marker_table, uint64_t epoch, ReadWord&& read, Writable&& writable) const {
    return AppendGraphTerminal(stock,stock.target.pooled,caller,pass,index,output,marker_table,epoch,read,writable);
  }

  template<class ReadWord, class Writable>
  uintptr_t AppendDetachedTerminal(const Stock& stock,const PooledPair& pair,uintptr_t caller,uintptr_t pass,
      uint32_t index,uintptr_t output,uintptr_t marker_table,uint64_t epoch,ReadWord&& read,Writable&& writable) const {
    if(pair.stock.target_!=stock.target||Field(read,stock.history_reference,0)!=stock.target.pooled||
       ReadTarget(pair.stock.reference_,read)!=pair.stock.target_||
       ReadTarget(pair.detached.reference_,read)!=pair.detached.target_)return 0;
    return AppendGraphTerminal(stock,pair.detached.reference_,caller,pass,index,output,marker_table,epoch,read,writable);
  }

 private:
  template<class ReadWord, class Writable>
  uintptr_t AppendGraphTerminal(const Stock& stock,uintptr_t graph_reference,uintptr_t caller,uintptr_t pass,
      uint32_t index,uintptr_t output,uintptr_t marker_table,uint64_t epoch,ReadWord& read,Writable& writable) const {
    if (caller != base_ + kReleaseReturn || pass != stock.pass || index || !marker_table || !epoch ||
        output != pass + kOutputDescription || Field(read, output, kOutReference) != graph_reference ||
        Field(read, stock.context, kRenderCommandList) != stock.command_stream ||
        !Field(read, stock.context, kActivePass) || Field(read, stock.context, kActivePass) == pass)
      return 0;
    const auto uses = read(output + kOutputUsers);
    if (!uses || static_cast<uint32_t>(*uses) != 1)
      return 0;
    return AppendObservationPacket(stock, marker_table, epoch, read, writable);
  }

 public:
  // Replace the stock dispatch in place in the packet chain. The new packet
  // forwards the original and can record the copy before the iterator advances.
  template<class ReadWord, class Writable>
  uintptr_t TagDispatch(const BeforeProcess& prefix,const Stock& stock,
      const std::array<uint32_t,3>& groups,uintptr_t dispatch_table,uint64_t epoch,
      ReadWord&& read,Writable&& writable) const {
    uintptr_t dispatch=0, predecessor=0;
    if(!dispatch_table||!epoch||
       !AuthoredDirectCompute(prefix,stock,groups,read,nullptr,&dispatch,&predecessor))return 0;
    const auto stream=stock.command_stream;
    const auto owner=read(stream+kOwnerCount);
    const auto cursor=Field(read,stream,kCursor),end=Field(read,stream,kEnd),tail=Field(read,stream,kLink);
    const auto next=Field(read,dispatch,kLink);
    if(!owner||static_cast<uint8_t>(*owner)||!cursor||cursor>UINTPTR_MAX-7||
       !next||!predecessor||predecessor%alignof(uintptr_t))return 0;
    const auto tagged=(cursor+7)&~uintptr_t{7};
    constexpr auto bytes=sizeof(TaggedDispatchPacket);
    if(tagged>end||end-tagged<bytes||Intersects(tagged,bytes,stream,kEnd+sizeof(uintptr_t))||
       Intersects(tagged,bytes,predecessor,sizeof(uintptr_t))||Intersects(tagged,bytes,tail,sizeof(uintptr_t))||
       Intersects(tagged,bytes,dispatch,kDispatchEpoch)||
       Intersects(tagged,bytes,stock.pass,kHistoryPointer+sizeof(uintptr_t))||
       Intersects(tagged,bytes,stock.context,kRenderCommandList+sizeof(uintptr_t))||
       !writable(tagged,bytes)||!writable(stream+kCursor,sizeof(uintptr_t))||
       !writable(predecessor,sizeof(uintptr_t)))return 0;
    Store(tagged,TaggedDispatchPacket{dispatch_table,next,groups,0,epoch});
    Store(stream+kCursor,tagged+bytes);
    Store(predecessor,tagged);
    return tagged;
  }

  template<class ReadWord>
  bool MatchesTaggedDispatch(uintptr_t caller,uintptr_t packet,uintptr_t table,uint64_t epoch,ReadWord&& read) const {
    return FromRhiIterator(caller)&&packet&&table&&epoch&&Field(read,packet,0)==table&&
      Field(read,packet,kDispatchEpoch)==epoch;
  }

 private:
  template<class ReadWord, class Writable>
  uintptr_t AppendObservationPacket(const Stock& stock, uintptr_t marker_table, uint64_t epoch,
      ReadWord& read, Writable& writable) const {
    return AppendObservationPacket(stock.command_stream,stock.pass,kHistoryPointer+sizeof(uintptr_t),stock.context,
      marker_table,epoch,read,writable);
  }

  template<class ReadWord,class Writable>
  static uintptr_t AppendObservationPacket(uintptr_t stream,uintptr_t pass,size_t pass_size,uintptr_t context,
      uintptr_t marker_table,uint64_t epoch,ReadWord& read,Writable& writable) {
    if (!Address(stream, kEnd))
      return 0;
    const auto owner = read(stream + kOwnerCount);
    const auto link = Field(read, stream, kLink);
    const auto cursor = Field(read, stream, kCursor);
    const auto end = Field(read, stream, kEnd);
    if (!owner || static_cast<uint8_t>(*owner) || (*owner >> 32) == UINT32_MAX ||
        !link || link % alignof(uintptr_t) || read(link) != 0 || !cursor || cursor > UINTPTR_MAX - 7)
      return 0;
    const auto packet = (cursor + 7) & ~uintptr_t{7};
    if (packet > end || end - packet < sizeof(TerminalPacket) ||
        Intersects(packet, sizeof(TerminalPacket), stream, kEnd + sizeof(uintptr_t)) ||
        Intersects(packet, sizeof(TerminalPacket), link, sizeof(uintptr_t)) ||
        Intersects(packet,sizeof(TerminalPacket),pass,pass_size)||
        Intersects(packet,sizeof(TerminalPacket),context,kRenderCommandList+sizeof(uintptr_t))||
        !writable(packet, sizeof(TerminalPacket)) || !writable(stream + kCursor, sizeof(uintptr_t)) ||
        !writable(stream + kLink, 2 * sizeof(uintptr_t)) || !writable(link, sizeof(uintptr_t)))
      return 0;

    Store(packet, TerminalPacket{marker_table, 0, epoch});
    Store(stream + kCursor, packet + sizeof(TerminalPacket));
    Store(stream + kLink, packet + kLink);
    Store(stream + kOwnerCount, *owner + (1ull << 32));
    Store(link, packet);
    return packet;
  }

 public:
  template<class Read,class Write>
  static uintptr_t AppendSceneMarker(uintptr_t stream,uintptr_t context,uintptr_t view,
      uintptr_t table,uint64_t token,Read read,Write writable) {
    if(!table||!token||!view||!context||!stream||stream%8||!Address(context,0x30)||
       !Address(view,0x30d0)||read(context)!=stream||read(context+0x10)!=view||
       !Field(read,context,0x18)||!Field(read,context,0x20))return 0;
    return AppendObservationPacket(stream,view,0x30d0,context,table,token,read,writable);
  }

  template<class ReadWord>
  bool MatchesObservationPacket(uintptr_t caller, uintptr_t packet, uintptr_t table, uint64_t epoch, ReadWord&& read) const {
    return caller == base_ + kRunPacketReturn && packet && table && epoch &&
      Field(read, packet, 0) == table && Field(read, packet, kPacketTexture) == epoch;
  }

  template<class ReadWord>
  std::optional<PooledLease> RetainStock(const Stock& stock, PoolMethods methods, ReadWord&& read) const {
    if (!methods.assign || CaptureAfterProcess(stock.pass, stock.context, read) != stock)
      return {};
    const auto before = PooledCount(stock.target.pooled, read);
    if (!before)
      return {};
    PooledLease lease(methods.assign);
    methods.assign(&lease.reference_, stock.target.pooled);
    if (lease.reference_ != stock.target.pooled || PooledCount(stock.target.pooled, read) != *before + 1)
      return {};
    lease.target_ = stock.target;
    return std::optional{std::move(lease)};
  }

  template<class ReadWord>
  std::optional<PooledPair> PinPair(const Stock& stock, PoolMethods methods, ReadWord&& read) const {
    auto retained = RetainStock(stock, methods, read);
    if (!retained)
      return {};
    auto detached = AllocateDetached(stock, methods, read);
    if (!detached)
      return {};
    return PooledPair{std::move(*retained), std::move(*detached)};
  }

  // The render-thread owner must keep both leases until the final native
  // execution fence. Writable verifies the command arena and reference pages.
  // This only authors the stock fallback, which precedes any graph retarget.
  template<class ReadWord, class Writable>
  bool QueueFallbackAndRetarget(const BeforeProcess& prefix, const Stock& stock,
      const std::array<uint32_t, 3>& groups, const PooledLease& retained_stock, const PooledLease& detached,
      ReadWord&& read, Writable&& writable) const {
    if (retained_stock.reference_ != stock.target.pooled || retained_stock.target_ != stock.target ||
        !detached.reference_ || retained_stock.assign_ != detached.assign_ ||
        !AuthoredDirectCompute(prefix, stock, groups, read) ||
        DetachedTarget(stock, detached.reference_, read) != detached.target_)
      return false;

    const auto stream = stock.command_stream;
    const auto cursor = Field(read, stream, kCursor);
    const auto end = Field(read, stream, kEnd);
    const auto link = Field(read, stream, kLink);
    const auto owner = read(stream + kOwnerCount);
    if (!cursor || cursor > UINTPTR_MAX - 7 || !owner || (*owner >> 32) == UINT32_MAX || !link)
      return false;
    const auto packet = (cursor + 7) & ~uintptr_t{7};
    if (packet > end || end - packet < sizeof(CopyPacket) ||
        Intersects(packet, sizeof(CopyPacket), stream, kEnd + sizeof(uintptr_t)) ||
        Intersects(packet, sizeof(CopyPacket), link, sizeof(uintptr_t)) ||
        Intersects(packet, sizeof(CopyPacket), stock.output_reference, sizeof(uintptr_t)) ||
        Intersects(packet, sizeof(CopyPacket), stock.history_reference, sizeof(uintptr_t)) ||
        !writable(packet, sizeof(CopyPacket)) || !writable(stream + kCursor, sizeof(uintptr_t)) ||
        !writable(stream + kLink, 2 * sizeof(uintptr_t)) || !writable(link, sizeof(uintptr_t)) ||
        !writable(stock.output_reference, sizeof(uintptr_t)))
      return false;

    const auto copy=FallbackCopy(stock.target,detached.target_,0);
    const auto next = packet + kLink;
    const auto next_cursor = packet + sizeof(CopyPacket);
    const uint64_t next_owner = *owner + (1ull << 32);
    Store(packet, copy);
    Store(stream + kCursor, next_cursor);
    Store(stream + kLink, next);
    Store(stream + kOwnerCount, next_owner);
    Store(link, packet);
    detached.assign_(reinterpret_cast<uintptr_t*>(stock.output_reference), detached.reference_);
    return true;
  }

  struct DetachedPublication {
    uintptr_t dispatch=0,copy=0;
    bool reused_detached=false;
  };

  // Both engine calls live in one iterator entry. The dispatch callback
  // must forward the original copy even when replacement is refused.
  template<class ReadWord, class Writable>
  std::optional<DetachedPublication> AuthorDetachedPublication(const BeforeProcess& prefix,const Stock& stock,
      const std::array<uint32_t,3>& groups,const PooledPair& pair,uintptr_t dispatch_table,
      uint64_t epoch,ReadWord&& read,Writable&& writable) const {
    uintptr_t output=0,dispatch=0,predecessor=0;
    if(!dispatch_table||!epoch||
       pair.stock.reference_!=stock.target.pooled||pair.stock.target_!=stock.target||
       pair.detached.assign_!=pair.stock.assign_||
       DetachedTarget(stock,pair.detached.reference_,read)!=pair.detached.target_||
       !AuthoredDirectCompute(prefix,stock,groups,read,&output,&dispatch,&predecessor))return {};

    const auto stream=stock.command_stream;
    const auto owner=read(stream+kOwnerCount);
    const auto cursor=Field(read,stream,kCursor),end=Field(read,stream,kEnd);
    const auto tail=Field(read,stream,kLink),next=Field(read,dispatch,kLink);
    const auto reuse=tail==output+kLink?0:Field(read,output,kLink);
    if(!owner||static_cast<uint8_t>(*owner)||
       !cursor||cursor>UINTPTR_MAX-7||!next||!predecessor||predecessor%alignof(uintptr_t)||
       (tail!=output+kLink&&(!reuse||tail!=reuse+kLink||
         !MatchesDetachedPoolReuse(reuse,pair.detached.target_.rhi_texture,read)))||
       tail%alignof(uintptr_t)||tail==predecessor)return {};
    const auto tagged=(cursor+7)&~uintptr_t{7};
    constexpr size_t bytes=sizeof(TaggedDispatchPacket)+sizeof(CopyPacket);
    if(tagged>end||end-tagged<bytes||
       Intersects(tagged,bytes,stream,kEnd+sizeof(uintptr_t))||
       Intersects(tagged,bytes,stock.pass,kHistoryPointer+sizeof(uintptr_t))||
       Intersects(tagged,bytes,stock.context,kRenderCommandList+sizeof(uintptr_t))||
       Intersects(tagged,bytes,stock.history_reference,kHistorySize)||
       Intersects(tagged,bytes,output,kPacketTexture+sizeof(uintptr_t))||
       (reuse&&(Intersects(tagged,bytes,reuse,0x28)||
         Intersects(tagged,bytes,Field(read,reuse,0x18),sizeof(uintptr_t))))||
       Intersects(tagged,bytes,dispatch,kDispatchEpoch)||
       Intersects(tagged,bytes,predecessor,sizeof(uintptr_t))||Intersects(tagged,bytes,tail,sizeof(uintptr_t))||
       !writable(tagged,bytes)||!writable(predecessor,sizeof(uintptr_t))||!writable(stream+kCursor,sizeof(uintptr_t))||
       !writable(stock.output_reference,sizeof(uintptr_t)))return {};

    const DetachedPublication publication{tagged,DetachedCopyAddress(tagged),reuse!=0};
    Store(publication.dispatch,TaggedDispatchPacket{dispatch_table,next,groups,0,epoch});
    Store(publication.copy,FallbackCopy(stock.target,pair.detached.target_,0));
    Store(stream+kCursor,tagged+bytes);
    Store(predecessor,publication.dispatch);
    pair.detached.assign_(reinterpret_cast<uintptr_t*>(stock.output_reference),pair.detached.reference_);
    return publication;
  }

 private:
  // FindFreeElement appends this packet when it returns a recycled pooled
  // target. On the signed primary DIRECT context access 1 with flag zero
  // returns before transitions. Leave the original reuse node in the stream.
  template<class ReadWord>
  bool MatchesDetachedPoolReuse(uintptr_t packet,uintptr_t texture,ReadWord& read) const {
    if(!Address(packet,0x20)||!texture||Field(read,packet,0)!=base_+kPoolReusePacketTable)return false;
    const auto count=read(packet+0x10),flags=read(packet+0x20);
    return count&&static_cast<uint32_t>(*count)==1&&flags&&
      static_cast<uint32_t>(*flags)==1&&static_cast<uint8_t>(*flags>>32)==0&&
      Field(read,Field(read,packet,0x18),0)==texture;
  }

 public:

  static uintptr_t DetachedCopyAddress(uintptr_t dispatch) noexcept {
    return Address(dispatch,sizeof(TaggedDispatchPacket)+sizeof(CopyPacket))?dispatch+sizeof(TaggedDispatchPacket):0;
  }

  template<class ReadWord>
  bool MatchesDetachedCopy(const DetachedPublication& publication,const PooledPair& pair,
      uintptr_t caller,uintptr_t dispatch,uintptr_t table,uint64_t epoch,ReadWord&& read) const {
    const auto packet=DetachedCopyAddress(dispatch);
    return dispatch==publication.dispatch&&packet&&packet==publication.copy&&
      MatchesTaggedDispatch(caller,dispatch,table,epoch,read)&&
      Field(read,packet,0)==base_+kCopyPacketTable&&read(packet+kLink)==0&&
      Field(read,packet,offsetof(CopyPacket,source))==pair.stock.target_.rhi_texture&&
      Field(read,packet,offsetof(CopyPacket,destination))==pair.detached.target_.rhi_texture;
  }

  PoolMethods StockPoolMethods() const noexcept {
    return {reinterpret_cast<FindFreeFn>(base_ + kFindFree), reinterpret_cast<AssignFn>(base_ + kAssign)};
  }

  BarrierMethods StockBarrierMethods() const noexcept {
    return {reinterpret_cast<TransitionFn>(base_+kReadTransition),reinterpret_cast<FlushBarriersFn>(base_+kFlushBarriers)};
  }

  TrackedBarrierMethods StockTrackedBarrierMethods() const noexcept {
    return {reinterpret_cast<FindRecordingResourceFn>(base_+kFindRecordingResource),
      reinterpret_cast<TransitionTrackedFn>(base_+kTransitionTracked),
      reinterpret_cast<FlushBarriersFn>(base_+kFlushBarriers)};
  }

  // Find uses UE's read-only lookup. Do not use the find-or-create state
  // helper: a newly allocated entry can defer an initial transition to submit.
  template<class ReadWord>
  std::optional<std::pair<uintptr_t,uint32_t>> ReadTrackedState(uintptr_t handle,const Target& target,
      FindRecordingResourceFn find,ReadWord&& read) const {
    const auto object=Field(read,target.rhi_texture,kTextureResource);
    const auto mode=Address(object,0xb4)?read(object+0xb4):std::nullopt;
    const auto subs=Address(object,0x7e)?read(object+0x7e):std::nullopt;
    constexpr uintptr_t map_offset=0xa8,entry_size=0x38;
    if(!find||!mode||static_cast<uint8_t>(*mode)!=1||!subs||static_cast<uint16_t>(*subs)!=1||
       ReadTarget(target.pooled,read)!=target||!Address(handle,map_offset+0x48))return {};
    const auto map=handle+map_offset;
    const auto data=Field(read,map,0);
    const auto shape=read(map+8),free_count=read(map+0x34),hash_size=read(map+0x48);
    if(!data||!shape||!free_count||!hash_size)return {};
    const auto count=static_cast<uint32_t>(*shape),free=static_cast<uint32_t>(*free_count);
    const auto buckets=static_cast<uint32_t>(*hash_size);
    if(!count||count>16384||free>=count||!buckets||buckets>32768||(buckets&(buckets-1))||
       !Address(data,count*entry_size))return {};
    int32_t index=-1;
    if(find(map,&index,object)!=&index||index<0||static_cast<uint32_t>(index)>=count)return {};
    const auto entry=data+static_cast<uint32_t>(index)*entry_size;
    const auto header=read(entry+8),subresources=read(entry+0x28);
    if(read(entry)!=object||!header||!subresources||static_cast<uint32_t>(*subresources)!=1)return {};
    const auto packed=static_cast<uint32_t>(*header);
    // Single-subresource uniform entries have bit 31 set. The remaining
    // bits encode the exact state; all-ones lower bits are UE's unknown value.
    if(!(packed&0x80000000u)||(packed&0x7fffffffu)==0x7fffffffu)return {};
    return std::pair{object,packed&0x7fffffffu};
  }

  template<class ReadWord>
  std::optional<BarrierBatch> ReadBarrierBatch(uintptr_t context,uintptr_t list,ReadWord&& read) const {
    using Rhi = Bl3D3D12DispatchBoundary;
    const auto table=base_+Rhi::kContextTable;
    if(!list||Field(read,context,0)!=table||Field(read,table,kReadTransitionSlot*8)!=base_+kReadTransition)
      return {};
    const auto handle=Field(read,context,Rhi::kListHandle);
    if(!Address(handle,kPendingCount)||Field(read,handle,Rhi::kNativeList)!=list)return {};
    const auto count=read(handle+kPendingCount);
    if(!count)return {};
    return BarrierBatch{handle,Field(read,handle,kPendingBarriers),static_cast<uint32_t>(*count)};
  }

  template<class ReadWord>
  static std::optional<BarrierBatch> ReadDeferredBarriers(uintptr_t handle,ReadWord&& read) {
    if(!Address(handle,0xa0))return {};
    const auto shape=read(handle+0xa0);
    if(!shape)return {};
    const auto count=static_cast<uint32_t>(*shape),capacity=static_cast<uint32_t>(*shape>>32);
    const auto entries=Field(read,handle,0x98);
    if(count>4096||count>capacity||(count&&!Address(entries,count*sizeof(DeferredBarrier))))return {};
    return BarrierBatch{handle,entries,count};
  }

  template<class ReadWord>
  bool CanPrepareDetachedRead(const Target& target,ReadWord&& read) const {
    const auto object=Field(read,target.rhi_texture,kTextureResource);
    // The non-depth branch of the tracked transition selects PS|NPS SRV.
    const auto depth_mode=Address(object,0xb5)?read(object+0xb5):std::nullopt;
    return depth_mode&&static_cast<uint8_t>(*depth_mode)==0&&
      Field(read,base_+kTexture2DTable,9*8)==base_+0x01a30dd0&&ReadTarget(target.pooled,read)==target;
  }

 private:
  template<class ReadWord>
  std::optional<uint32_t> PooledCount(uintptr_t pooled, ReadWord& read) const {
    if (!Address(pooled, kPoolNoCount) || Field(read, pooled, 0) != base_ + kPooledTable)
      return {};
    const auto flag = read(pooled + kPoolNoCount);
    const auto count = read(pooled + kPoolCount);
    if (!flag || static_cast<uint8_t>(*flag) || !count)
      return {};
    const auto value = static_cast<uint32_t>(*count);
    if (!value || value == UINT32_MAX)
      return {};
    return value;
  }
  static constexpr uint32_t kOutReference = kGraphReference - kOutputDescription;
  struct TerminalPacket { uintptr_t table, next; uint64_t epoch; };
  static_assert(sizeof(TerminalPacket) == 0x18);
  struct TaggedDispatchPacket {uintptr_t table,next;std::array<uint32_t,3> groups;uint32_t padding;uint64_t epoch;};
  static constexpr uint32_t kDispatchEpoch=0x20;
  static_assert(offsetof(TaggedDispatchPacket,epoch)==kDispatchEpoch&&sizeof(TaggedDispatchPacket)==0x28);
  struct CopyPacket {
    uintptr_t table, next;
    std::array<uint32_t, 12> resolve;
    uintptr_t source, destination;
  };
  static_assert(sizeof(CopyPacket) == 0x50);

  CopyPacket FallbackCopy(const Target& stock,const Target& detached,uintptr_t next) const noexcept {
    return {base_+kCopyPacketTable,next,
      {0,UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX,0,0,0},
      stock.rhi_texture,detached.rhi_texture};
  }

  static bool Intersects(uintptr_t a, uintptr_t a_size, uintptr_t b, uintptr_t b_size) noexcept {
    return a <= b ? b - a < a_size : a - b < b_size;
  }

  template<class T> static void Store(uintptr_t address, const T& value) noexcept {
    std::memcpy(reinterpret_cast<void*>(address), &value, sizeof(value));
  }

  explicit Bl3TaauGraphBoundary(uintptr_t base) noexcept : base_(base) {}

  static bool Address(uintptr_t address, uintptr_t offset) noexcept {
    return address && address <= std::numeric_limits<uintptr_t>::max() - offset - sizeof(uintptr_t);
  }
  template<class ReadWord>
  static uintptr_t Field(ReadWord& read, uintptr_t address, uintptr_t offset) {
    return Address(address, offset) ? read(address + offset).value_or(0) : 0;
  }

  uintptr_t base_;
};

} // namespace bl3::ngx
