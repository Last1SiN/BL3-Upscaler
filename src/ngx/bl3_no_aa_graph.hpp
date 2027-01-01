#pragma once

#include "bl3_d3d12_dispatch_boundary.hpp"
#include <cstring>
#include <atomic>

namespace bl3::ngx {

// Static identification only. No temporal pass, history or dispatch required.
// The two spatial constructors are downstream landmarks, not DLSS inputs.
struct Bl3NoAaGraph {
  using Image=Bl3D3D12DispatchBoundary;
  using Signature=Image::Signature;
  static constexpr uint32_t kBuilder=0x01c4b9d0,kSelector=0x01c4ccdd,kJoin=0x01c4cf00;
  static constexpr uint32_t kSpatialTable=0x04e34830;
  // Legacy screen percentage driver used by the game viewport. The same
  // getter has other callers (including UI), which must retain stock behavior.
  static constexpr uint32_t kFraction=0x2526000,kViewportReturn=0x247acc1;
  // The pinned game obtains its active API name from GDynamicRHI slot 4.
  // Read its identity, never call a game method from the panel thread.
  template<class Read>
  static unsigned Renderer(uintptr_t base,Read read) noexcept {
    const auto rhi=read(base+0x6ab6358).value_or(0);
    if(rhi<65536||rhi>=0x00007fffffffe000ULL||(rhi&7))return 0;
    const auto table=read(rhi).value_or(0);
    if(table==base+0x4da1250&&read(table+32)==base+0x1a30290)return 11;
    if(table==base+0x4daa7b8&&read(table+32)==base+0x1a73370)return 12;
    return 0;
  }
  // Reject auxiliary captures when tracking changes to the main view's AA.
  static bool MainGeometry(uint64_t active,uint64_t display,uint64_t expected) noexcept {
    const auto w=uint32_t(active),h=uint32_t(active>>32);
    const auto dw=uint32_t(display),dh=uint32_t(display>>32);
    if(!w||!h||dw>16384||dh>16384||w>dw||h>dh||
       (expected&&display!=expected))return false;
    const auto a=w*dh,b=h*dw;
    return (a>b?a-b:b-a)<(dw>dh?dw:dh);
  }
  // Both the main renderer and its separate velocity pass ask this question.
  static constexpr uint32_t kNeedsMotion=0x1e0b970;
  template<class Read>
  static bool MotionView(uintptr_t renderer,Read read){
    const auto valid=[](uintptr_t p){return p>=65536&&p<0x00007fffffff0000ULL&&!(p&7);};
    if(!valid(renderer)||uint32_t(read(renderer+0xc8).value_or(0))!=1)return false;
    const auto v=read(renderer+0xc0).value_or(0);
    if(!valid(v)||!valid(read(v+0x1ab0).value_or(0))||read(v+0x368)!=0||read(v+0x1aa0)!=0||
       uint32_t(read(v+0x1a10).value_or(1))||uint8_t(read(v+0x11f4).value_or(1)))return false;
    const auto size=read(v+0x370).value_or(0);
    return uint32_t(size)>=320&&uint32_t(size)<=16384&&(size>>32)>=180&&(size>>32)<=16384;
  }
  static constexpr uint32_t kRenderFrame=0x64aaa90;
  static constexpr std::array kSignatures{
    Signature{kNeedsMotion,0x1bb,"7546b81ec0b0b3b4e6082cccc7159423ba2e9e152db49b28432ad30539178991"},
    Signature{0x1b10073,12,"878f7d154cc0fe7a51cd0f28e2869ca851bcc7720cc206851711714e6b994e9c"},
    Signature{0x1e06345,16,"f50930bda59345950bdd3b5ad10d0a7642a42982266fa7d4089212c80762ca43"},
    Signature{0x2526000,0x10a,"71a0db7f7dd6c7c2416aaebbdd613737e2e128814feb38177cbb86d30fb424e5"},
    Signature{0x247aca0,0x61,"1344b32bcf03bf8602301fad4e88941f51ea6d447a703eabe5860d9b4e8a4407"},
    Signature{0x2511360,0x26,"6a2a3ac62cadb9b9076c91298529da430f8ac77d1fcf61b6b2fe388875dc62d5"},
    Signature{0xc6bdac,0x17,"1540b648b0e16b970c6c26052750d3dd216b8f2118481930b4c1b0a89814eae9"},
    Signature{0x43c2460,0x5c,"3d23cdc8dc0d65dbd7b796ca513948305a276afcbadc6898d1a81babe726c0ab"},
    Signature{0x1cd7400,0x1a0,"3f16a507b29b92c782a3a241ef441d3fb1fb1f52d15e7f96d5e167ef27980e38"},
    Signature{0x1cef960,0x400,"cea713ebec7f26b5dfeccad7f9c6cdbe7c2cd6e8683aac74a256de1674126533"},
    Signature{0x1cefd60,0x298,"0e039fa920cd0cd2d0369bce67b64980870986e3f7a4cd2d25e865b4e4946fe8"},
    Signature{0x1cf3cd0,0x170,"da3c0cfedc09f696484022d2a03afbd98d83cd1f7530bacb97c311e61c53fb84"},
    Signature{0x1abcae0,0x16,"6772f8156d704a66da2ca1e84e22cad6cc09e1cbae77704ff97fdb16d2bc2415"},
    Signature{0x1b9c5e0,0x21,"20584b97d0a1810aec2f1f0abbc6a88bdeeac69957d81701679ce2c39d3a556c"},
    Signature{0x1ce52e0,0x18,"3a59de345dcafdc0ab99432d9eb8e7808fc4a9a56a0e23d3ff41b45dbfad84a3"},
    Signature{0x1c54ed0,0x120,"c6131820c11d65f6c84bc0cb38d17a4a66426fe89f36df1358e9443d9c792de7"},
    Signature{0x1bb27b0,0xd0,"e5656227183f0d10f99ecac7ef79cfe781bd8a5049324da46fa40e500bb36174"},
    Signature{0x1abcc70,0x60,"b9c7626f0482fb357b8ab7cf588b4385452f61d4f638efeee57318d7be6fe969"},
    Signature{0x1c1c450,0x1b,"aafb690b0f0a827af988a0104706e1975d2907f4bbc593a85a19d2d98136382c"},
    Signature{0x1c7d0a0,0x1e,"04a97588795e2a087afe900ef0816afcff87d29d51b90655f1a0872f4742df43"},
    Signature{0x1c8d670,0x160,"92a18f7aa58b2e08524375e25c45f57839edf8e2c5020bab36dabce3a21a73e4"},
    Signature{0x1c8ebd0,0x120,"630f618b6ffe8fd514e782489c28a03f5d8ce7073207b1d2054622993a01689c"},
    Signature{0x1da45f1,0x66,"731b39c13a61300bbab8ed25ec94cf84e5accfbaba97b2789cbb888f5ab8f502"},
    Signature{0x1da4b0b,0x211,"7b82f36ef38bf50b9349568ed8d497f84c9e8e05b62eac12cd0717ea32e1a9c0"},
    Signature{0x1c7e6e0,0x17b,"a9f0c16d5cfbd2292b454648682a47fea112acabf3e444a9dad74df610c589af"},
    Signature{0x1c90d50,0x400,"7b65bbc2388cf99cb8cc48e87f90adf72950a908347c67d88da7461eb5e5f511"},
    Signature{0x1c91150,0x400,"21d1fa3216bd510e7206a71716e4e7546558d81825798bf08228093262551f2b"},
    Signature{0x1c91550,0x108,"47447d6c304c65b80f53f8dbab55988f9ff96224c4cb36feb91dc96ac0e7ec2d"},
    Signature{0x1c23b80,0x15a,"62f36d8fe9c86db47818cb9eb91057a5d099c79eac946383c60a8711eebbd90e"},
    Signature{0x1c4c442,0x9c,"78bc0fbe4b4b9b513d33c726c0481109a66966f212cfc77d41103011c30adb13"},
    Signature{0x1c85be0,0x110,"1c34ec57805a22c8111f26fdf3a296e3403f246bb8c0526fb51235e7cc9f05ef"},
    Signature{0x1c7d0a0,0x1b,"afccb14e93358f4aa1bdc1f5fb82241c38bc334b7c7cd3c8421ff5be8c1552ea"},
    Signature{0x1c1c450,0x1b,"aafb690b0f0a827af988a0104706e1975d2907f4bbc593a85a19d2d98136382c"},
    Signature{0x1cf28e9,0x70,"b88b9005c609a909da646171c1194dd97ff631efc28bdc76f00513ee26772cb3"},
    Signature{0x1ce4f00,0x2d,"e169b0bec1ca07222f0d90d63092d01a3a9b562be376eabdaccb179622a4b3e9"},
    Signature{0x1abcc70,0x1b,"55a854a0f29dd51b1067b22708906287ec37ee2a0d5b24931053c4f8c0a21c6c"},
    Signature{0x1ec607c,0x4f,"d387cdcb91214c81efc0d27c96bc2c7cf768fcf68e926d00494a57f564b7ba65"},
    Signature{0x1ec3e80,0x80,"0fdfc56522afc26758d3f7605ae9289a55bc5645d56a236c25f866a2923c2335"},
    Signature{0x1ed93a0,0x70,"a2421b74a0664638144eeb4ce474748099b891f17727354f65b02d358cbcd25f"},
    Signature{0x1ed95a0,0x70,"129a830acb33003c52a725848caaae4576b86a53791fa350dffe7c9613c5ce19"},
    Signature{0x1ed99b0,0x70,"989c1a864c574753db0b01eb16a4e7161c4a516aab78079384635bcef2c18db9"},
    Signature{0x1cd7760,0x6a,"b4c239c7578c47b858d110ddefa9b13a1f6ecb82f27e3bf3f7ad80904d938a73"},
    Signature{0x1c4badd,0x16,"53f0947e604a92e50c527bb368083e33c9d1168d92e7dcd4fb4f498939dd0779"},
    Signature{0x1c847c0,0x3d,"3d1eb803c80cf7d7831ddb1f7502ebad8e5a71faa2e721fea7cb706c09e45314"},
    Signature{0x1c784a0,0x40,"d601c042b7f003888cc981ec25df38a5702be770067ed8c5811c2cffe82207e2"},
    Signature{0x1c8d544,0x30,"00e3c3ae4dacc2c91a38ab0d6b0bd226b6bcff1d54b062ff7829c784fd5589d4"},
    Signature{0x01c43d40,0x320,"81a11d221b334f2111b03ebab75228bc45e5c92cc6600ed63ae618b3d781a0ef"},
    Signature{0x01a87c50,0x24,"57b700c9fdf75b97431ee7577423f1e564e94d43a8fb0ad90fc35a9159ca44a7"},
    Signature{0x01a70af0,0x204,"03ecdf2bf690a74b9e825b312b698e3c8bc46e5e9aafca9a166c7dc4911b9389"},
    Signature{0x01a55210,0x140,"a371a1970e0cbec5c3f1ebf71b136a208191c800aeec49d4fb50e57de0db6d9b"},
    Signature{0x01a73860,0x2a0,"6bdebf35d3cecaaacb89dd0b8eb68d22422e106c2b9246313be960ca437dea3c"},
    Signature{0x01a71080,0x400,"bfb01078c5034ccc9ddfe4f3ee4662df64b7aab68dd966b8fa3ffafa00f1c42f"},
    Signature{0x01a71480,0x400,"6387bb1e5655425530cb7e31a39f9bd47d1cdeee568ec5c1341a75b1c639eac3"},
    Signature{0x01a71880,0x400,"afe1756133502dd2cbad6dc24c3f9b0bd622666018fbcb2010402151ae90fd57"},
    Signature{0x01a71c80,0x184,"76e86ff76008adafc1a35fec139b13b87e8f2f9a58bd607ff20d03b72160550e"},
    Signature{0x01c4e67d,0xc8,"b698ff641c9fd5ffe294c155a829a474c9194a83ec151962110e5f69eaf2b5b2"},
    Signature{0x01d6ae56,0x61,"8d281430b4cea76cb11214bfc45c9784b320aabb402efaa4263172f740731cd0"},
    Signature{0x0275d6f3,0xa4,"6ad0cbb84481033cd84c8a1df34de726cb3f56a0d011784b53df1d3f0474e4dd"},
    Signature{0x0275dd17,0x95,"46a93e6acc64b96966d2f27a10872586d0ee41a5830cf3fcbad5addfa0988a94"},
    Signature{0x0275e3d7,0x70,"c5ab133add6511b494716ae61c0d53489b6ee440d274ea9e9a9f7eafa4a1e345"},
    Signature{0x01ec4830,0xf2,"c25c8fe0176a8c423d346bf321edda769e12e9d458281e72560a313ac56ee1d2"},
    Signature{0x01ec26c0,0x1a,"1e4df10b09cb570f4469b81e3fcb5dd6684d0ab359daad2f9e98fb9a24088677"},
    Signature{0x01b12350,0x33,"c1e28c97b21f0430b8097ada3c0bca7a9f5ed704d3c2015605c00edd4c6c8ea6"},
    Signature{0x01c4baf3,0x17,"afc398f9ed1379a35e064b0ec44eefaf71b9e1534ffd5c09781b546cf4ac800c"},
    Signature{0x01ce254f,0x400,"592986ac83339a7da495bf2e60b634180849d60afc6818ca9e307e032293eb9e"},
    Signature{0x01ce294f,0x2d0,"14876efb5c469712e6f09d8535bafeef9fca68da2b5a6b8dcea60aa02c440d7f"},
    Signature{0x01c40530,0x1a0,"ffbc7ded2c0503c85be38c39a15581793ce94bf117f0d6f3d6d386ab7c7ffff0"},
    Signature{0x01c75ce0,0xa3,"6851de6ae615ad6c8f6588fb1f53485f16a7794ed0ed5176351af0127a6fadba"},
    Signature{0x01c4bde1,0xaf,"65022b26d3e79f688bd09e402a43c561f301adcd1622c640edccc549f9883d75"},
    Signature{0x01cd7500,0x98,"67c625cbcb58e8e532b84f3d895c6210b8ce55f4b489ddcc7b11d40f2af8dcdd"},
    Signature{0x01c4b9d0,0x20,"5960ccd272242ca95226f12bda7053358f71f9d9f246ff486b8fec107e244329"},
    Signature{0x01c4c4d5,0x1b,"52a236990efc0b5579ac893cc88c39ebb2eaa148a6f004227dd55ce7a39d2984"},
    Signature{0x01c4ccdd,0x10,"1ee694b3dfb5ac61886d28cf0987423bb0a48c460ec5e14ae2cdd9dac2ea3e36"},
    Signature{0x01c4cea6,0xa,"e76130a288d076a3c0d8e3f4d77aac64a22cdb23903c4b3901d5309c148802c6"},
    Signature{0x01c4cf00,0x1a,"fb0ba6dc1d82def32324832cea4e151d4f09893f47a85e847530aaa23cccfc1d"},
    Signature{0x01c4e7fa,0x52,"57652b4dc329ad7f4f14add7c7eb50ff52d841d4c513a3d585bf0d64fb45e08b"},
    Signature{0x01c4e9c2,0x52,"1efeb99728ef7ee6fa53470a87816e410b6863b35cb16c9053e9c8cbd808ece6"},
    Signature{0x01cd7400,0x100,"a066744c60383d7a6378be03a05bb377acefb721abd65e8b53e4a35fd6099259"},
    Signature{0x01ce0320,0xa7,"da27acb67237df2cb792b4ef3fdf18549c8fcc68727b5eba1304178327ab5621"},
    Signature{0x01cef960,0x60,"534732edcf043d8ecf03d517262af01f903589309d84c22db11f7a9d7ff93f80"},
  };

  template<class Read,class Match>
  static bool Matches(uintptr_t base,uint32_t size,uint32_t stamp,Read read,Match match) {
    if(!base||size!=Image::kImageSize||stamp!=Image::kImageTimestamp||
       base>std::numeric_limits<uintptr_t>::max()-size)return false;
    for(auto table:{0x4e1bd50,0x4e1ccb8})
      if(read(base+table+16)!=base+0x1abcae0||read(base+table+56)!=base+0x1b9c5e0||
         read(base+table+40)!=base+(table==0x4e1bd50?0x1c54ed0:0x1bb27b0))return false;
    if(read(base+0x4e27148+40)!=base+0x1c8d670||read(base+0x4e27148+56)!=base+0x1abccb0||
       read(base+0x4e271d0+40)!=base+0x1c8ebd0||read(base+0x4e271d0+56)!=base+0x1c1c450)return false;
    if(read(base+kSpatialTable+5*8)!=base+0x01cef960||
       read(base+kSpatialTable+14*8)!=base+0x01ce0320)return false;
    if(read(base+kInputTable+5*8)!=base+0x1c847c0||
       read(base+kInputTable+7*8)!=base+0x1abcc70||
       read(base+kInputTable+14*8)!=base+0x1c784a0)return false;
    if(read(base+kCompose+40)!=base+0x1c23b80||read(base+kCompose+56)!=base+0x1c1c450||
       read(base+kMaterial+40)!=base+0x1c85be0||read(base+kMaterial+56)!=base+0x1c7d0a0)return false;
    for(const auto& s:kSignatures)
      if(!match(base+s.rva,s.size,s.sha256))return false;
    return true;
  }

  // Render thread only, directly after 1c406ba. The helper at 1c43d40
  // copies context+28 into xmm6 before binding input zero at 1c44049.
  // Never publish an ID3D12Resource here. Only a graph-owned producer with
  // output zero and an independent fallback may replace the edge.
  struct SceneEdge {
    uintptr_t context,graph,view,color,depth;
    template<class Read>
    static std::optional<SceneEdge> Capture(uintptr_t c,uintptr_t g,uintptr_t v,Read read) {
      auto valid=[](uintptr_t a){return a>=65536&&a<0x00007fffffffd000ULL&&!(a&7);};
      if(!valid(c)||!valid(g)||!valid(v)||c==g||c==v||v==g||
         read(c+8)!=g||read(c+16)!=v||uint32_t(read(v+0x1a10).value_or(1))||
         uint32_t(read(c+0x30).value_or(1)))return {};
      auto a=read(c+0x18).value_or(0),b=read(c+0x20).value_or(0);
      if(!valid(a)||!valid(b)||a==b||read(c+0x28)!=a)return {};
      const auto data=read(g).value_or(0),sizes=read(g+8).value_or(0);
      const auto n=uint32_t(sizes);
      if(!valid(data)||n<2||n>1024||n>uint32_t(sizes>>32)||
         read(data+8*(n-2))!=a||read(data+8*(n-1))!=b)return {};
      return SceneEdge{c,g,v,a,b};
    }
  };

  static constexpr uintptr_t kImmediate=0x6ab6e78,kInputTable=0x4e269d8;
  // Private storage outlives packet playback. Borrow the existing output
  // lease, then restore the graph context before deciding whether to publish.
  struct alignas(16) SpatialSeed {
    std::array<uintptr_t,28> words{};
    template<class Process>
    bool Record(uintptr_t base,uintptr_t producer,uintptr_t destination,
                uintptr_t execution,uint64_t active,uint64_t display,Process process){
      auto* ctx=reinterpret_cast<uintptr_t*>(execution);
      if(!ctx||!producer||!destination||!active||!display||active==display||
         words[0]!=base+kSpatialTable||words[16]||words[2]||words[4]||
         ctx[5]!=producer||ctx[1]||ctx[2]!=active)return false;
      uint64_t expected{};
      std::memcpy(&expected,reinterpret_cast<const char*>(words.data())+0xcc,8);
      if(expected!=display)return false;
      words[2]=words[4]=producer;
      words[16]=destination; // borrowed from the retained pool lease
      words[17]=1;
      const auto self=reinterpret_cast<uintptr_t>(words.data());
      const auto prior=ctx[3];
      ctx[5]=self;
      process(self,execution);
      const bool ok=ctx[5]==self&&!ctx[1]&&ctx[2]==display&&ctx[3]==display&&words[16]==destination;
      ctx[1]=0;ctx[2]=active;ctx[3]=prior;ctx[5]=producer;
      return ok;
    }
  };

  // Cancellation and the first scene reservation must have a single winner.
  // A callback delayed across F8 cycles cannot claim a later generation.
  struct SceneStart {
    std::atomic<uint64_t> state{};
    void Begin(unsigned cycle){state.store(uint64_t(cycle)<<1);}
    bool Claim(uint64_t ticket){
      if(!ticket)return false;
      const auto claimed=ticket|1ull;
      return state.compare_exchange_strong(ticket,claimed)||ticket==claimed;
    }
    bool CancelEmpty(unsigned cycle){
      auto waiting=uint64_t(cycle)<<1;
      return state.compare_exchange_strong(waiting,0);
    }
  };

  // Render-thread FIFO. A completed RHI packet has either transferred its
  // COM inputs into a fenced evaluation or declined the work.
  struct PendingScene {
    std::array<unsigned,4> slots{};
    unsigned head{},count{};
    bool Available()const{return count<slots.size();}
    bool Push(unsigned index){
      if(!Available())return false;
      slots[(head+count++)%slots.size()]=index;
      return true;
    }
    template<class Ready,class Release>
    void Collect(Ready ready,Release release){
      while(count&&ready(slots[head])){
        release(slots[head]);
        head=(head+1)%slots.size();--count;
      }
    }
  };
  // One render producer per view. A replay must not claim a later
  // generation even when its physical slot is the same.
  struct LiveTicket {
    static constexpr unsigned capacity=128;
    static constexpr unsigned Index(unsigned token){return (token-1)%capacity;}
    std::atomic<unsigned> token{};
    bool Claim(unsigned value){
      return value&&token.compare_exchange_strong(value,0,std::memory_order_acq_rel);
    }
    static bool Reusable(unsigned phase,bool returned,bool held){
      return returned&&!held&&(phase==0||phase==3);
    }
  };
  // Synchronous validation window only. Mirror 1ec607c..1ec60cb up to,
  // but excluding, the unrelated RHI operation. The marker must independently
  // acknowledge its submission. A return from dispatch alone proves nothing.
  template<class Read,class Invoke,class Plan>
  static bool Dispatch(uintptr_t base,uintptr_t cmd,Read read,Invoke invoke,Plan plan) {
    if(cmd!=base+kImmediate)return false;
    const auto owner=read(cmd+0x10);
    if(!owner||uint8_t(*owner)||!(*owner>>32)||(*owner>>32)==UINT32_MAX)return false;
    invoke(base+0x1ec3e80,base+0x6ab6e68,cmd);
    // Inspect only the render thread's graph. Do not write to descriptors
    // or touch RHI-owned resources until the marker and waits complete.
    plan();
    invoke(base+0x1ed93a0,cmd,0);
    const auto threaded=read(base+0x6ab6383);
    if(!threaded)return false;
    if(uint8_t(*threaded))invoke(base+0x1ed95a0,cmd,0);
    invoke(base+0x1ed99b0,cmd,1);
    return true;
  }

  static constexpr uintptr_t kCompose=0x4e1c768,kMaterial=0x4e26c80;

  // 1c23c83 divides the scene buffer width by its input width. Publishing
  // at the initial producer made that quotient zero (1440 / 1920).
  // Select only the completed native result returned at 1c4c4d2, after
  // every instance of that width-sensitive pass has run at stock size.
  template<class Read>
  static uintptr_t Output(uintptr_t base,uintptr_t execution,uintptr_t pass,
                          uintptr_t completed,Read read,uintptr_t owner=0,uintptr_t color=0) {
    if(!execution||!pass||(!completed&&!color)||read(execution+0x28)!=pass||
       read(execution-0x50)!=(owner?owner:pass)||uint32_t(read(execution-0x48).value_or(1)))return 0;
    const auto list=read(execution+0x30).value_or(0),size=read(execution+0x38).value_or(0);
    if(!list||list>0x7fffffffe000ULL||uint32_t(size)>128||uint32_t(size)>(size>>32))return 0;
    // A completed in-place pass still owns no surface. Follow only verified
    // input-zero aliases back to the original graph-selected descriptor.
    if(owner){
      unsigned depth=0;
      do{
        if(!pass||++depth>16||uint32_t(read(pass+24).value_or(1)))return 0;
        const auto table=read(pass);
        if(table!=base+0x4e1bd50&&table!=base+0x4e1ccb8)return 0;
        unsigned matches=0;
        for(unsigned j=0;j<uint32_t(size);++j)matches+=read(list+j*8)==pass;
        if(matches!=1)return 0;
        pass=read(pass+16).value_or(0);
      }while(pass!=owner);
    }
    unsigned found=0,compositions=0;
    for(unsigned i=0;i<uint32_t(size);++i){
      const auto node=read(list+8*i).value_or(0);
      if(!node||!read(node))return 0;
      if(read(node)==base+kCompose){
        if(node!=completed)return 0;
        ++compositions;
      }
      if(node==pass)++found;
    }
    if(found!=1)return 0;
    // ECHO feeds scene color directly to the material. No width-sensitive
    // compose pass may exist, even on a sibling branch. Validate the observed
    // input-zero chain again when publishing through the in-place alias.
    if(!completed){
      if(compositions||!color||read(color)!=base+kInputTable||
         read(pass)!=base+kMaterial||read(pass+16)!=color||
         uint32_t(read(pass+24).value_or(1)))return 0;
      uintptr_t tone=0;
      unsigned inputs=0;
      for(unsigned i=0;i<uint32_t(size);++i){
        const auto node=read(list+8*i).value_or(0);
        inputs+=node==color;
        if(read(node)==base+0x4e27148){
          if(tone)return 0;
          tone=node;
        }
      }
      if(inputs!=1||!tone||uint32_t(read(tone+24).value_or(1)))return 0;
      const auto alias=read(tone+16).value_or(0);
      if(!alias||read(alias)!=base+0x4e1bd50||read(alias+16)!=pass||
         uint32_t(read(alias+24).value_or(1)))return 0;
      unsigned aliases=0;
      for(unsigned i=0;i<uint32_t(size);++i)aliases+=read(list+8*i)==alias;
      return aliases==1?pass+0x80:0;
    }
    if(compositions!=1)return 0;
    if(pass==completed)return pass+0x40;
    if(read(pass)==base+kMaterial&&read(pass+0x10)==completed&&
       uint32_t(read(pass+0x18).value_or(1))==0)return pass+0x80;
    return 0;
  }

  template<class Read,class Writable,class Assign>
  static bool Publish(uintptr_t base,const SceneEdge& edge,uintptr_t cmd,
      uintptr_t pass,uintptr_t completed,uintptr_t source,uintptr_t output,
      uint64_t active,uint64_t display,bool accepted,Read read,Writable writable,Assign assign,uintptr_t owner=0) {
    if(!accepted||!source||!output||source==output||cmd!=base+kImmediate||
       edge.graph<0x10080||!uint32_t(active)||!(active>>32)||
       uint32_t(active)>uint32_t(display)||(active>>32)>(display>>32))return false;
    const auto execution=edge.graph-0x30;
    const auto desc=Output(base,execution,pass,completed,read,owner,edge.color);
    if(!desc||read(edge.context)!=cmd||read(execution)!=edge.view||read(execution+0x40)!=cmd||
       read(execution+8)!=0||read(execution+0x10)!=active||
       read(edge.view+0x1aa8)!=active||read(edge.view+0x370)!=display||
       read(desc+0x50)!=source||read(desc+0x14)!=read(source+0x7c)||
       !uint32_t(read(desc+0x58).value_or(0))||read(output+0x7c)!=display||
       !writable(desc+0x50,8)||!writable(desc+0x14,8)||!writable(execution+0x10,16))return false;
    const bool packed=uint32_t(read(source+0x94).value_or(0))==9;
    if(packed&&(uint32_t(read(output+0x94).value_or(0))!=10||
       uint32_t(read(desc+0x2c).value_or(0))!=9||!writable(desc+0x2c,4)))return false;
    assign(reinterpret_cast<uintptr_t*>(desc+0x50),output);
    if(packed){
      const uint32_t format=10;
      std::memcpy(reinterpret_cast<void*>(desc+0x2c),&format,sizeof format);
    }
    std::memcpy(reinterpret_cast<void*>(desc+0x14),&display,sizeof(display));
    auto* geometry=reinterpret_cast<uint64_t*>(execution+0x10);
    geometry[0]=display;geometry[1]=display;
    return true;
  }

  // Walk only input zero of the stock tonemap branch. The graph gathered
  // output descriptors before Process. Do not resize siblings (bloom, depth),
  // already allocated surfaces, or a chain we cannot prove ends at producer.
  struct Route {
    uintptr_t tone{},input{},target{},blocked{};
    unsigned count{},aliases{};
    std::array<uintptr_t,16> fields{},forward{},shared{};
    template<class Read,class Writable>
    bool Plan(uintptr_t base,uintptr_t graph,uintptr_t producer,uintptr_t desc,
              uint64_t backing,uint64_t display,Read read,Writable writable) {
      *this={};
      const auto list=read(graph).value_or(0),size=read(graph+8).value_or(0);
      // DLAA (backing==display) is a valid same-resolution pass: no grow, so
      // the tonemap chain is already at native size. Reject only downscale.
      if(!list||!producer||!desc||!backing||!display||
         uint32_t(backing)>uint32_t(display)||(backing>>32)>(display>>32)||
         uint32_t(size)>128||uint32_t(size)>(size>>32))return false;
      for(unsigned i=0;i<uint32_t(size);++i){
        auto node=read(list+8*i).value_or(0);
        if(!node)return false;
        const auto table=read(node);
        if(table==base+0x4e27148||table==base+0x4e271d0){
          if(tone)return false;
          tone=node;
          target=node+(table==base+0x4e27148?0x50:0x40);
        }
      }
      if(!tone)return false;
      // PID 36952 gathered a reduced tonemap surface. Only change the
      // request before allocation, never the description of a live texture.
      const auto pending=[&](uintptr_t out){
        return read(out+0x50)==0&&uint32_t(read(out+0x58).value_or(0))&&
               read(out+0x14)==backing&&writable(out+0x14,8);
      };
      const bool grow=read(target+0x14)!=display;
      if(grow&&!pending(target))return false;
      const auto outputOf=[&](uintptr_t pass)->uintptr_t{
        const auto table=read(pass).value_or(0);
        if(table<base+0x3ec7000||table>=base+0x61f6000)return 0;
        const auto getter=read(table+0x38).value_or(0)-base;
        const unsigned offset=getter==0x1abcc70?0x20:getter==0x1abcc90?0x30:
          getter==0x1c1c450?0x40:getter==0x1abccb0?0x50:getter==0x1c7d0a0?0x80:0;
        return offset?pass+offset:0;
      };
      auto node=tone;
      while(node!=producer){
        if(uint32_t(read(node+0x18).value_or(1)))return false;
        node=read(node+0x10).value_or(0);
        if(node==producer)break;
        if(!node||node==tone||count==fields.size())return false;
        bool found=false;
        for(unsigned i=0;i<uint32_t(size);++i)if(read(list+8*i)==node)found=true;
        if(!found)return false;
        const auto table=read(node).value_or(0);
        if(table<base+0x3ec7000||table>=base+0x61f6000)return false;
        blocked=table-base;
        // These GetOutput(0) implementations return input zero's descriptor.
        // Never treat their pass storage as a separate allocation request.
        if(blocked==0x4e1bd50||blocked==0x4e1ccb8){
          if(aliases==forward.size())return false;
          for(unsigned i=0;i<aliases;++i)if(forward[i]==node)return false;
          forward[aliases++]=node;
          continue;
        }
        const auto out=outputOf(node);
        if(!out||!pending(out))return false;
        for(unsigned i=0;i<aliases;++i)if(!shared[i])shared[i]=out;
        fields[count++]=out+0x14;
      }
      const auto source=count?fields[0]-0x14:desc;
      if(grow){
        if(count==fields.size())return false;
        fields[count++]=target+0x14;
        // Continue through a unique full-scene successor. Stop at a fanout,
        // resolution change or external destination. No side branch writes.
        auto parent=tone;
        while(count<fields.size()){
          uintptr_t next=0,field=0;
          for(unsigned i=0;i<uint32_t(size);++i){
            const auto child=read(list+8*i).value_or(0);
            if(!child||child==tone||child==producer||read(child+16)!=parent||
               uint32_t(read(child+24).value_or(1)))continue;
            const auto out=outputOf(child);
            if(!out||!pending(out))continue;
            if(next){next=0;break;}
            next=child;field=out+0x14;
          }
          if(!next)break;
          for(unsigned i=0;i<count;++i)if(fields[i]==field)return false;
          fields[count++]=field;
          parent=next;
        }
      }
      for(unsigned i=0;i<aliases;++i)if(!shared[i])shared[i]=desc;
      input=source;
      blocked=0;
      return true;
    }
    uintptr_t LastInPlace(uintptr_t desc)const{
      // Plan walks backwards from tonemap. Stop before any independently
      // allocated intermediate, even if its dimensions match the scene.
      for(unsigned i=0;i<aliases;++i)if(shared[i]==desc)return forward[i];
      return 0;
    }
    void Apply(uint64_t display) const {
      if(input)for(unsigned i=0;i<count;++i)
        std::memcpy(reinterpret_cast<void*>(fields[i]),&display,8);
    }
  };

  // Snapshot at kSelector only. RBP = RSP + 0x100. The graph context
  // starts at RSP + 0x68. The color edge is a producer and output index,
  // not a texture. Keep missing input 2 distinct from a valid motion edge.
  struct Edges { uintptr_t view,color,input2; };
  template<class Read>
  static std::optional<Edges> Inspect(uintptr_t rsp,uint32_t selector,Read read) {
    constexpr auto valid=[](uintptr_t p) {
      return p>=65536&&p<=0x00007fffffffdfffULL&&!(p&7);
    };
    if(selector!=0||!valid(rsp)||(rsp&15))return {};
    const auto view=read(rsp+0x78),color=read(rsp+0x90),motion=read(rsp+0x150);
    if(!view||!valid(*view)||!color||!valid(*color)||*color==*view||!motion||
       (*motion&&(!valid(*motion)||*motion==*color||*motion==*view)))return {};
    const auto mode=read(*view+0x1a10),index=read(rsp+0x98);
    if(!mode||uint32_t(*mode)!=0||!index||uint32_t(*index)!=0)return {};
    if(*motion) {
      const auto slot=read(rsp+0x158);
      if(!slot||uint32_t(*slot)!=0)return {};
    }
    return Edges{*view,*color,*motion};
  }
};
}
