#pragma once
#include "bl3_live_session.hpp"
#include "bl3_overlay.hpp"
#include "bl3_model_preset.hpp"
#include <windows.h>
#include <windowsx.h>
#include <array>
#include <algorithm>
#include <cwchar>
#include <string>
#include <utility>

namespace bl3::ngx {

class Bl3Panel {
  friend struct PanelSmoke;
 public:
  using Snapshot=Bl3LiveSession::Snapshot;
  enum class Action { none,toggle,preset,mode };
 private:
  static constexpr const wchar_t* labels[]={L"Enable / disable",L"Show overlay",L"Next mode",L"Next model",L"Show FPS"};
  static constexpr const wchar_t* modes[]={L"Game scale",L"DLAA  (100%)",L"Quality  (66.7%)",L"Balanced  (58.3%)",L"Performance  (50%)",L"Ultra Performance  (33.3%)"};
  static constexpr const wchar_t* positions[]={L"Top left",L"Top center",L"Top right",L"Right center",L"Bottom right",L"Bottom center",L"Bottom left",L"Left center"};
  static constexpr const wchar_t* presets[]={L"Auto",L"M",L"L",L"K"};
  static constexpr const wchar_t* preset_labels[]={
    L"Automatic (NVIDIA)",L"M   /   Balanced",L"L   /   Quality first",L"K   /   Performance first"};
  static constexpr const wchar_t* preset_help[]={
    L"Automatic follows NVIDIA recommendations for each mode.",
    L"DLSS 4.5   /   Balances detail and speed in Performance mode.",
    L"DLSS 4.5   /   Tuned for 3x upscaling in Ultra Performance.",
    L"DLSS 4   /   Lower GPU cost for DLAA, Quality and Balanced."};
  static_assert(std::size(preset_labels)==std::size(presets)&&std::size(preset_help)==std::size(presets));
  static constexpr unsigned defaults[]={VK_F8,VK_F9,VK_F7,VK_F10,VK_F6};
  static constexpr const wchar_t* options[]={L"Enable",L"Panel",L"Mode",L"Preset",L"FPS"};
  overlay::Image panelImage_,fpsImage_,cursorImage_;
  unsigned firstDraw_{},reportedChains_{};
  HRESULT lastError_{};
  bool awaitingDraw_{};
  ULONGLONG checkAfter_{};
  FILE* log_{};
  std::wstring ini_;
  const uint32_t* frame_{};
  Bl3LiveSession::Rate rate_{};
  std::array<unsigned,5> keys_{};
  std::array<bool,256> up_{};
  std::array<wchar_t,112> resolution_{};
  const wchar_t* state_=L"OFF";
  const wchar_t* hint_=L"Auto";
  const wchar_t* notice_=L"";
  private_output::ModelHint game_preset_=private_output::ModelHint::automatic;
  int tab_{};
  unsigned renderer_{};
  bool announced_{};
  const wchar_t* RendererMessage()const noexcept{
    return renderer_==11?L"Switch to DX12 and restart the game.":L"Checking the graphics API...";
  }
  bool open_{},always_{},dirty_=true,editable_{};
  unsigned fsr_{},effective_{};
  bool legacy_{},dlss_ok_=true,int8_ok_{};
  std::wstring adapter_;
  bool deferred_{},ngx_ready_{},fsr_pending_{};
  int spinner_=-1;
  bool preparing_full_{};
  unsigned auto_fsr_{};
  LUID adapter_id_{};
  const wchar_t* AutoLabel()const noexcept{
    return auto_fsr_==4?L"FSR 4.1.2 (Auto)":auto_fsr_==3?L"FSR 3.1.6 (Auto)":engines[1];
  }
  int Recommended()const noexcept{
    if(adapter_.empty())return -1;
    if(dlss_ok_)return ngx_ready_?0:-1;
    return auto_fsr_?1:-1;
  }
  const wchar_t* actual_=nullptr;
  unsigned EngineAt(unsigned i)const{return i+unsigned(!dlss_ok_);}
  unsigned Display()const{return actual_?effective_:fsr_;}
  static constexpr const wchar_t* engines[]={L"DLSS",L"FSR (Automatic)",L"FSR 4 Full (Experimental)"};
  const wchar_t* ModeLabel(unsigned i)const{return Display()&&i==1?L"Native AA  (100%)":modes[i];}
  unsigned mode_{},position_{};
  int menu_=-1,choice_=-1,capture_=-1,drag_=0,client_w_=0,client_h_=0;
  int x_=-1,y_=-1,w_=0,h_=0,dpi_=100,hover_=-1;
  int painted_=-2;
  POINT start_{};
  RECT original_{};
  uint64_t toast_end_{};
  Action pending_=Action::none;

  void Note(const char* event,int a=0,int b=0)const noexcept{
    if(!log_)return;
    if(!std::strcmp(event,"settings-key"))Bl3LiveSession::Log(log_,"Settings | %s\n",open_?"open":"closed");
    else if(!std::strcmp(event,"toggle-request"))Bl3LiveSession::Log(log_,"Toggle | %s mode=%d\n",a?"FSR":"DLSS",b);
    else Bl3LiveSession::Log(log_,"Overlay | %s error=%d\n",event,a);
  }
  int Read(const wchar_t* section,const wchar_t* k,int d)const noexcept{
    return int(GetPrivateProfileIntW(section,k,d,ini_.c_str()));
  }
  void Save(const wchar_t* section,const wchar_t* k,int value)noexcept{
    wchar_t number[24]{};
    swprintf_s(number,L"%d",value);
    if(!WritePrivateProfileStringW(section,k,number,ini_.c_str()))notice_=L"Could not save settings";
  }
  static bool Allowed(unsigned vk)noexcept{
    return (vk>='A'&&vk<='Z')||(vk>='0'&&vk<='9')||(vk>=VK_F1&&vk<=VK_F11)||
      (vk>=VK_NUMPAD0&&vk<=VK_NUMPAD9)||vk==VK_HOME||vk==VK_END||vk==VK_PRIOR||vk==VK_NEXT;
  }
  static void KeyName(unsigned vk,wchar_t (&out)[48])noexcept{
    if(vk>=VK_F1&&vk<=VK_F11)swprintf_s(out,L"F%u",vk-VK_F1+1);
    else if(vk>=VK_NUMPAD0&&vk<=VK_NUMPAD9)swprintf_s(out,L"Num %u",vk-VK_NUMPAD0);
    else if(vk<='Z'&&vk>='0')swprintf_s(out,L"%c",int(vk));
    else wcscpy_s(out,vk==VK_HOME?L"Home":vk==VK_END?L"End":vk==VK_NEXT?L"Page Down":L"Page Up");
  }
  void Bind(unsigned vk)noexcept{
    if(capture_<0)return;
    const auto index=unsigned(capture_);
    dirty_=true;
    if(vk==VK_ESCAPE||vk==keys_[index]){capture_=-1;notice_=L"";return;}
    if(!Allowed(vk)){notice_=L"Unsupported key. Esc cancels";return;}
    if(std::find(keys_.begin(),keys_.end(),vk)!=keys_.end()){
      notice_=L"Already in use by BL3 Upscaler";return;
    }
    // Probe only during assignment. Never retain a global hotkey.
    if(!RegisterHotKey(nullptr,0x354a,MOD_NOREPEAT,vk)){
      notice_=L"Reserved or in use by Windows";return;
    }
    UnregisterHotKey(nullptr,0x354a);
    keys_[index]=vk;capture_=-1;notice_=L"Saved. Game bindings may still overlap.";
    Save(L"Hotkeys",options[index],int(vk));
  }
  bool Edge(unsigned key)noexcept{
    if(!(GetAsyncKeyState(int(key))&0x8000)){up_[key]=true;return false;}
    return std::exchange(up_[key],false);
  }
  bool blocked_{};
  void Change(unsigned id)noexcept{
    if(blocked_&&id==0){Toast();return;}
    dirty_=true;notice_=L"";
    if(renderer_!=12&&id!=1){Toast();return;}
    if(id==1){menu_=-1;open_=!open_;if(!open_)overlay::Hide();toast_end_=0;capture_=-1;hover_=-1;Note("settings-key",int(keys_[1]));}
    else if(id==0){Note("toggle-request",int(fsr_),int(mode_));pending_=Action::toggle;}
    else if(id==4){always_=!always_;Save(L"Overlay",L"AlwaysFPS",always_);}
    else if(id==5){position_=(position_+1)%8;Save(L"Overlay",L"Position",int(position_));painted_=-2;}
    else if(!editable_)notice_=L"Wait for the upscaler to start";
    else if(id==2){
      mode_=(mode_+1)%6;Save(L"DLSS",L"Mode",int(mode_));pending_=Action::mode;
    }else if(id==3&&!Display())pending_=Action::preset;
  }
  int D(int n)const noexcept{return MulDiv(n,dpi_,100);}
  int MenuStart()const noexcept{return menu_==11?141:menu_==2?174:menu_==3?208:84;}
  static constexpr int MenuSizeForPresets()noexcept{return int(std::size(presets));}
  int MenuSize()const noexcept{return menu_==11?1+int(dlss_ok_)+int(int8_ok_):menu_==2?6:menu_==3?MenuSizeForPresets():8;}
  int Hit(int x,int y)const noexcept{
    if(renderer_!=12)return y<D(32)&&x>=w_-D(34)?1:-1;
    if(x>=D(12)&&x<w_-D(12)&&y>=D(38)&&y<D(66))return 13+(x-D(12))*3/(w_-2*D(12));
    if(menu_>=0){
      const int offset=y-D(MenuStart());
      if(x>=w_*39/100&&x<w_-D(12)&&offset>=0&&offset<D(27*MenuSize()))
        return 30+offset*MenuSize()/D(27*MenuSize());
      return -1;
    }
    if(x>=w_-D(18)&&y>=h_-D(18))return 20;
    if(y<D(32))return x>=w_-D(34)?1:19;
    if(x<D(12)||x>w_-D(12))return -1;
    const int row=MulDiv(y,100,dpi_);
    if(tab_==2)return -1;
    if(tab_==1){
      if(row>=108&&row<278)return 6+(row-108)/34;
      if(row>=290&&row<316&&x<D(128))return 12;
    }else{
      if(row>=78&&row<107)return 0;
      if(row>=112&&row<141)return 11;
      if(row>=145&&row<174)return 2;
      if(!Display()&&row>=179&&row<208)return 3;
      if(row>=267&&row<296)return 4;
      if(row>=301&&row<330)return 5;
    }
    return -1;
  }
  void Fit()noexcept{
    w_=std::clamp(w_,(std::min)(D(454),client_w_),client_w_);
    h_=std::clamp(h_,(std::min)(D(413),client_h_),client_h_);
    x_=std::clamp(x_,0,client_w_-w_);y_=std::clamp(y_,0,client_h_-h_);
  }
  void FinishDrag()noexcept{
    if(!drag_)return;
    drag_=0;

    Save(L"Overlay",L"Left",x_);Save(L"Overlay",L"Top",y_);
    Save(L"Overlay",L"Width",w_);Save(L"Overlay",L"Height",h_);
  }
  void Mouse(UINT msg,int x,int y)noexcept{
    const int id=Hit(x,y);
    if(msg==WM_LBUTTONUP){FinishDrag();return;}
    if(msg==WM_MOUSEMOVE){
      if(hover_!=id){hover_=id;dirty_=true;}
      return;
    }
    if(id>=13&&id<=15){
      tab_=id-13;menu_=capture_=hover_=-1;notice_=L"";dirty_=true;
      return;
    }
    if(menu_>=0){
      const auto list=std::exchange(menu_,-1);
      dirty_=true;hover_=-1;
      if(id<30)return;
      const auto picked=list==11?EngineAt(unsigned(id-30)):unsigned(id-30);
      if(list==11&&picked!=unsigned(fsr_)){
        actual_=nullptr;fsr_=picked;Save(L"Upscaling",L"FSR",int(fsr_));pending_=Action::mode;
      }else if(list==2&&picked!=mode_){
        mode_=picked;Save(L"DLSS",L"Mode",int(mode_));pending_=Action::mode;
      }else if(list==3){
        if(wcscmp(hint_,presets[picked])){choice_=int(picked);pending_=Action::preset;}
      }else if(list==5){
        position_=picked;Save(L"Overlay",L"Position",int(position_));painted_=-2;
      }
      return;
    }
    if(id==19||id==20){
      start_={x+x_,y+y_};
      original_={x_,y_,w_,h_};drag_=id;return;
    }
    dirty_=true;notice_=L"";capture_=-1;
    if(id==11||id==2||id==3||id==5){
      if(editable_||id==5)menu_=id;
      else notice_=L"Wait for the upscaler to start";
    }else if(id>=6&&id<=10){
      capture_=id-6;up_.fill(false);notice_=L"Press a key or Esc";
    }else if(id==12){
      std::copy_n(defaults,5,keys_.begin());
      for(unsigned i=0;i<5;++i)Save(L"Hotkeys",options[i],int(keys_[i]));
      up_.fill(false);notice_=L"Hotkeys reset";
    }else if(id>=0&&id<=5)Change(unsigned(id));
  }
  // Text and shapes are rasterized off-screen only when their content changes.
  // Never hand GDI objects or the controller's writable pixels to Present.
  overlay::Image Raster(int w,int h,bool counter) const noexcept {
    if(w<1||h<1||uint64_t(w)*h>16*1024*1024)return {};
    std::shared_ptr<overlay::Bitmap> img;
    try{
      img=std::make_shared<overlay::Bitmap>();
      img->w=w;img->h=h;img->bgra.resize(size_t(w)*h);
    }catch(...){return {};}
    HDC dc=CreateCompatibleDC(nullptr);
    if(!dc)return {};
    BITMAPINFO info{};
    auto& hdr=info.bmiHeader;
    hdr.biSize=sizeof hdr;hdr.biWidth=w;hdr.biHeight=-h;
    hdr.biPlanes=1;hdr.biBitCount=32;
    void* bits=nullptr;
    auto dib=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    auto old=dib?SelectObject(dc,dib):nullptr;
    if(old){
      Paint(dc,w,h,counter);
      GdiFlush();
      auto* src=static_cast<const uint32_t*>(bits);
      const uint32_t alpha=counter?0xe8000000u:0xff000000u;
      for(auto& color:img->bgra)color=(*src++&0xffffffu)|alpha;
      SelectObject(dc,old);
    }
    if(dib)DeleteObject(dib);
    DeleteDC(dc);
    if(!old)return {};
    return img;
  }
  static overlay::Image Arrow() noexcept {
    try{
      auto img=std::make_shared<overlay::Bitmap>();
      img->w=16;img->h=21;img->bgra.resize(16*21);
      for(int y=0;y<20;y++)for(int x=0;x<16;x++){
        if((y<=15&&x<=y&&x<=14&&x+y<=22)||(y>=9&&x>=y/2-1&&x<=y/2+3))
          img->bgra[y*16+x]=x==0||x==y||x+y==22||y==19?0xff10151cu:0xffffffffu;
      }
      return img;
    }catch(...){return {};}
  }
  const wchar_t* AutomaticLabel()const noexcept{
    constexpr RuntimeQuality qualities[]={RuntimeQuality::dlaa,RuntimeQuality::max_quality,
      RuntimeQuality::balanced,RuntimeQuality::max_performance,RuntimeQuality::ultra_performance};
    if(legacy_)return L"Automatic (K)";
    const auto preset=mode_?private_output::AutomaticPreset(qualities[mode_-1]):game_preset_;
    switch(preset){
      case private_output::ModelHint::k:return L"Automatic (K)";
      case private_output::ModelHint::m:return L"Automatic (M)";
      case private_output::ModelHint::l:return L"Automatic (L)";
      default:return preset_labels[0];
    }
  }
  void Paint(HDC dc,int w,int h,bool fps)const noexcept{
    constexpr auto bg=RGB(32,32,34),fg=RGB(235,235,237),dim=RGB(173,177,186),
      bar=RGB(52,54,60),hover=RGB(66,86,118),blue=RGB(53,99,160);
    const auto brush=static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    const auto box=[&](int x,int y,int width,int height,COLORREF color){
      RECT r{x,y,x+width,y+height};
      SetDCBrushColor(dc,color);FillRect(dc,&r,brush);
    };
    box(0,0,w,h,bg);
    SetBkMode(dc,TRANSPARENT);
    auto font=CreateFontW(-D(fps?19:15),0,0,0,fps?FW_BOLD:FW_NORMAL,
      FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,L"Segoe UI");
    const auto old=SelectObject(dc,font);
    const auto text=[&](int x,int y,int width,const wchar_t* value,COLORREF color,UINT align=DT_LEFT){
      RECT r{x,D(y),x+width,D(y+24)};
      SetTextColor(dc,color);
      DrawTextW(dc,value,-1,&r,align|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
    };
    if(fps){
      wchar_t buf[48]{};
      if(rate_.fps<0)wcscpy_s(buf,L"-- FPS");
      else swprintf_s(buf,L"%d FPS",rate_.fps);
      text(0,4,w,buf,fg,DT_CENTER);
    }else if(renderer_!=12){
      if(open_){
        box(0,0,w,D(32),blue);
        text(D(12),4,w-D(56),L"BL3 Upscaler  0.9.5-test1",fg);
        text(w-D(33),4,D(33),L"X",fg,DT_CENTER);
        text(D(12),44,w-D(24),renderer_==11?L"DirectX 11 detected":L"Waiting for the game",dim);
        text(D(12),73,w-D(24),RendererMessage(),fg);
      }else{
        box(0,0,D(3),h,blue);
        text(D(12),5,w-D(20),RendererMessage(),fg);
      }
    }else if(!open_){
      wchar_t buf[96]{},key[48]{};
      KeyName(keys_[1],key);
      swprintf_s(buf,L"%s   %s       %s   Show overlay",actual_?actual_:fsr_==1?AutoLabel():engines[fsr_],state_,key);
      box(0,0,D(3),h,blue);text(D(12),5,w-D(20),buf,fg);
    }else{
      const int pad=D(12),split=w*39/100;
      box(0,0,w,D(32),blue);text(pad,4,w-D(60),L"BL3 Upscaler  0.9.5-test1",fg);
      text(w-D(33),4,D(33),L"X",fg,DT_CENTER);
      const auto item=[&](int id,int y,const wchar_t* label,const wchar_t* value,bool fixed=false){
        text(pad,y,split-pad,label,fg);
        if(!fixed)box(split,D(y),w-split-pad,D(24),hover_==id?hover:bar);
        text(split+D(9),y,w-split-D(36),value,fixed?dim:fg);
        if(!fixed)text(w-D(34),y,D(16),L">",dim);
      };
      constexpr const wchar_t* tabs[]={L"Settings",L"Hotkeys",L"About"};
      for(int i=0;i<3;++i){
        const int x=pad+((w-2*pad)*i+2)/3,width=pad+((w-2*pad)*(i+1)+2)/3-x;
        const bool selected=tab_==i;
        box(x,D(38),width,D(28),hover_==13+i?hover:bar);
        if(selected)box(x,D(64),width,D(2),RGB(112,170,239));
        text(x,39,width,tabs[i],selected?fg:dim,DT_CENTER);
      }
      if(tab_==2){
        text(pad,80,w-2*pad,L"BL3 Upscaler  0.9.5-test1",fg);
        text(pad,108,w-2*pad,L"Development: OpenAI Codex and DeepSeek",fg);
        text(pad,134,w-2*pad,L"Design, testing & QA: Last1SiN",dim);
        text(pad,170,w-2*pad,L"Third-party components",fg);
        text(pad,196,w-2*pad,L"NVIDIA DLSS, DLAA and NGX",dim);
        text(pad,222,w-2*pad,L"AMD FidelityFX Super Resolution",dim);
        text(pad,248,w-2*pad,L"MinHook by Tsuda Kageyu",dim);
        text(pad,274,w-2*pad,L"HDE64 by Vyacheslav Patkov",dim);
        text(pad,306,w-2*pad,L"Mod code under GPLv3 with additional terms",fg);
        text(pad,332,w-2*pad,L"See LICENSES for third-party terms.",dim);
      }else if(tab_==1){
        text(pad,76,w-2*pad,L"Click a key to rebind. Press Esc to cancel.",dim);
        for(int i=0;i<5;++i){
          wchar_t key[48]{};KeyName(keys_[i],key);
          item(6+i,112+i*34,labels[i],capture_==i?L"Press a key...":key);
        }
        box(pad,D(282),w-2*pad,D(1),bar);
        box(pad,D(292),D(111),D(24),hover_==12?hover:bar);
        text(pad,292,D(111),L"Reset hotkeys",fg,DT_CENTER);
        text(D(136),292,w-D(150),L"Insert also opens overlay",dim);
      }else{
        item(0,80,L"Enabled",state_);
        item(11,114,L"Upscaler",actual_?actual_:fsr_==1?AutoLabel():engines[fsr_]);
        item(2,147,L"Mode",ModeLabel(mode_));
        int selected=0;
        for(int i=1;i<MenuSizeForPresets();++i)
          if(!wcscmp(hint_,presets[i]))selected=i;
        if(Display())item(-1,181,L"Model preset",Int8()&&Display()==2?L"Full quality":L"Automatic",true);
        else item(3,181,L"Model preset",selected?preset_labels[selected]:AutomaticLabel());
        const int preview=menu_==3&&hover_>=30&&hover_<30+MenuSizeForPresets()?hover_-30:selected;
        if(spinner_>=0){
          constexpr int dx[]={0,5,7,5,0,-5,-7,-5},dy[]={-7,-5,0,5,7,5,0,-5};
          for(int i=0;i<8;++i){
            const int age=(spinner_-i+8)%8;
            box(pad+D(8+dx[i]),D(341+dy[i]),D(3),D(3),age<2?fg:age<5?dim:bar);
          }
          text(pad+D(24),331,w-2*pad-D(24),preparing_full_?L"Preparing FSR 4 Full":L"Preparing FSR",fg);
        }
        else if(!*notice_)text(pad,331,w-2*pad,Int8()&&Display()==1?L"FSR 4 unavailable. Using FSR 3.1.6.":
          Int8()?L"Experimental on NVIDIA. May be slower than native.":Display()?L"AMD FidelityFX Super Resolution":
          legacy_&&!preview?L"Automatic uses K on RTX 20 and 30 series.":preset_help[preview],dim);
        box(pad,D(359),w-2*pad,D(1),bar);
        text(pad,362,w-2*pad,deferred_?L"GPU detection starts when enabled.":adapter_.empty()?L"Detecting GPU...":adapter_.c_str(),dim);
        const int recommended=Recommended();
        text(pad,385,w-2*pad,deferred_?L"":recommended==0?
          (legacy_?L"Recommended: DLSS (K)":L"Recommended: DLSS (Automatic)"):
          recommended==1?(auto_fsr_==4?L"Recommended: FSR 4.1.2 (Automatic)":L"Recommended: FSR 3.1.6 (Automatic)"):
          dlss_ok_||fsr_pending_?L"Checking upscaler support...":L"No recommended upscaler available",fg);
        text(pad,215,w-2*pad,resolution_.data(),dim);
        box(pad,D(248),w-2*pad,D(1),bar);
        item(4,269,L"Always show FPS",always_?L"On":L"Off");
        if(menu_==3)text(pad,303,split-pad,L"FPS position",fg);
        else item(5,303,L"FPS position",positions[position_]);
      }
      if(*notice_)text(pad,331,w-2*pad,notice_,dim);
      if(menu_>=0){
        const int base=MenuStart();
        box(split-1,D(base)-1,w-split-pad+2,D(27*MenuSize())+2,blue);
        for(int i=0;i<MenuSize();++i){
          const auto* label=menu_==11?engines[EngineAt(unsigned(i))]:menu_==2?ModeLabel(unsigned(i)):menu_==3?preset_labels[i]:positions[i];
          if(menu_==11&&EngineAt(unsigned(i))==1)label=AutoLabel();
          if(menu_==11&&int(EngineAt(unsigned(i)))==Recommended())
            label=Recommended()==0?L"DLSS (Recommended)":L"FSR Auto (Recommended)";
          box(split,D(base+27*i),w-split-pad,D(27)+1,hover_==30+i?hover:bar);
          text(split+D(9),base+27*i+1,w-split-D(28),label,fg);
        }
      }
      for(int i=0;i<3;++i)box(w-D(6+i*4),h-D(5),D(2),D(2),dim);
    }
    SelectObject(dc,old);DeleteObject(font);
  }
  void UpdateFPS(overlay::Frame& frame,uint64_t now) noexcept {
    if(renderer_!=12||(!open_&&!always_)){fpsImage_.reset();rate_={};return;}
    if(frame_&&(!rate_.start||now-rate_.start>=500)){
      uint32_t value{};
      if(ReadProcessMemory(GetCurrentProcess(),frame_,&value,sizeof value,nullptr))rate_.Sample(now,value);
      else rate_={};
    }
    const int w=D(110),h=D(32);
    if(!fpsImage_||fpsImage_->w!=w||painted_!=rate_.fps){
      fpsImage_=Raster(w,h,true);painted_=rate_.fps;
    }
    constexpr int col[]={0,1,2,2,2,1,0,0},row[]={0,0,0,1,2,2,2,1};
    frame.layers[0]={fpsImage_,8+col[position_]*(client_w_-w-16)/2,8+row[position_]*(client_h_-h-16)/2};
  }
 public:
  Bl3Panel(FILE* log,const std::wstring& ini,const uint32_t* frame):log_(log),ini_(ini),frame_(frame){
    fsr_=unsigned(Read(L"Upscaling",L"FSR",0)); // Retired Lite configs use the native provider, never opt into experimental Full.
    if(fsr_==3){fsr_=1;Save(L"Upscaling",L"FSR",1);}
    else if(fsr_>2)fsr_=0;
    mode_=unsigned(Read(L"DLSS",L"Mode",0));if(mode_>=6)mode_=0;
    position_=unsigned(Read(L"Overlay",L"Position",0));if(position_>=8)position_=0;
    always_=Read(L"Overlay",L"AlwaysFPS",0)==1;
    x_=Read(L"Overlay",L"Left",-1);y_=Read(L"Overlay",L"Top",-1);
    w_=Read(L"Overlay",L"Width",0);h_=Read(L"Overlay",L"Height",0);
    // TabHeight was written by the newer tabbed panel, so prefer it once.
    const int legacy=Read(L"Overlay",L"TabHeight",0);
    if(legacy>0){
      h_=legacy;
      if(!WritePrivateProfileStringW(L"Overlay",L"Height",std::to_wstring(h_).c_str(),ini_.c_str())||
         !WritePrivateProfileStringW(L"Overlay",L"TabHeight",nullptr,ini_.c_str()))
        notice_=L"Could not migrate overlay height";
    }
    for(unsigned i=0;i<5;++i){
      auto vk=unsigned(Read(L"Hotkeys",options[i],int(defaults[i])));
      if(!Allowed(vk)||std::find(keys_.begin(),keys_.begin()+i,vk)!=keys_.begin()+i){
        std::copy_n(defaults,5,keys_.begin());break;
      }
      keys_[i]=vk;
    }
  }
  ~Bl3Panel(){Suspend();}
  int TakeChoice()noexcept{return std::exchange(choice_,-1);}
  void Adapter(const wchar_t* name,LUID id={}){
    if(adapter_id_.HighPart!=id.HighPart||adapter_id_.LowPart!=id.LowPart||adapter_!=name){
      auto_fsr_=0;ngx_ready_=fsr_pending_=false;
    }
    adapter_=name;adapter_id_=id;dirty_=true;
  }
  void Preparation(bool running,bool full,ULONGLONG elapsed) noexcept {
    const int frame=running?static_cast<int>((elapsed/100)%8):-1;
    if(open_&&tab_==0&&(frame!=spinner_||(running&&full!=preparing_full_)))dirty_=true;
    spinner_=frame;
    preparing_full_=full;
  }
  void Deferred(bool value) noexcept {deferred_=value;dirty_=true;}
  void Support(bool ready,bool pending){
    if(ngx_ready_!=ready||fsr_pending_!=pending)dirty_=true;
    ngx_ready_=ready;fsr_pending_=pending;
  }
  void AutoProvider(const char* version){
    auto_fsr_=!version?0u:!strcmp(version,"4.1.2")?4u:!strcmp(version,"3.1.6")?3u:0u;
    fsr_pending_=false;dirty_=true;
  }
  void MovieSuspend()noexcept{Suspend();announced_=false;}
  void Renderer(unsigned api)noexcept{
    if(renderer_==api)return;
    Suspend();open_=false;pending_=Action::none;up_.fill(false);
    renderer_=api;announced_=false;
  }
  bool SavedEnabled()const noexcept{return Read(L"Upscaling",L"Enabled",0)==1;}
  void SaveEnabled(bool enabled)noexcept{Save(L"Upscaling",L"Enabled",enabled?1:0);}
  void Hardware(bool dlss,bool legacy,bool int8){
    dlss_ok_=dlss;legacy_=legacy;int8_ok_=int8;
    if((!dlss&&!fsr_)||(!int8&&fsr_>=2))fsr_=1;
    actual_=nullptr;menu_=-1;dirty_=true;
  }
  void Provider(const char* version){
    if(fsr_==1&&version)AutoProvider(version);
    effective_=version?(version[0]=='4'?2u:1u):0u;
    actual_=!version?L"DLSS":!strcmp(version,"4.1.2")?(Int8()?engines[2]:L"FSR 4.1.2"):
      !strcmp(version,"3.1.6")?L"FSR 3.1.6":L"FSR";
    dirty_=true;
  }
  void ClearProvider(){actual_=nullptr;dirty_=true;}
  bool Fsr()const noexcept{return fsr_!=0;}
  bool Int8()const noexcept{return fsr_>=2;}
  unsigned Engine()const noexcept{return fsr_;}
  unsigned Mode()const noexcept{return mode_;}
  void WaitInput()const noexcept{Sleep(10);}
  void Toast()noexcept{toast_end_=GetTickCount64()+2700;dirty_=true;}
  void Suspend()noexcept{
    FinishDrag();overlay::Hide();panelImage_.reset();fpsImage_.reset();rate_={};toast_end_=0;menu_=-1;capture_=-1;dirty_=true;
  }
  static HWND Foreground() noexcept {
    const auto hwnd=GetForegroundWindow();
    DWORD pid=0;GetWindowThreadProcessId(hwnd,&pid);
    return pid==GetCurrentProcessId()&&!IsIconic(hwnd)?hwnd:nullptr;
  }
  void BlockActivation()noexcept{blocked_=true;pending_=Action::none;}
  Action Poll(const Snapshot& s,const wchar_t* state,const wchar_t* hint,bool editable,uint64_t game_render=0)noexcept{
    const auto host=Foreground();
    if(!host){
      Suspend();
      up_.fill(false);pending_=Action::none;return Action::none;
    }
    if(renderer_==11&&!announced_){
      RECT area{};
      if(GetClientRect(host,&area)&&area.right>=380&&area.bottom>=420){
        announced_=true;toast_end_=GetTickCount64()+6000;dirty_=true;
      }
    }
    editable_=editable&&renderer_==12;
    if(!editable_&&(menu_==11||menu_==2||menu_==3))menu_=-1;
    const bool was_open=open_;
    if(capture_>=0){
      for(unsigned k=8;k<256;++k)if(Edge(k)){Bind(k);break;}
    }else if(pending_==Action::none){
      const bool menu=Edge(keys_[1]),insert=Edge(VK_INSERT);
      if(menu||insert)Change(1);
      else for(unsigned i:{0u,2u,3u,4u})if(Edge(keys_[i])){menu_=-1;Change(i);break;}
    }
    RECT rect{};
    if(!GetClientRect(host,&rect)||rect.right<380||rect.bottom<420){Suspend();return Action::none;}
    const int oldScale=dpi_;
    const bool resized=client_w_&&(client_w_!=rect.right||client_h_!=rect.bottom);
    if(resized)dirty_=true;
    client_w_=rect.right;client_h_=rect.bottom;
    dpi_=(std::min)({client_w_>=3200?165:client_w_>=2200?130:100,client_h_*100/420,client_w_*100/460});
    if(resized&&oldScale!=dpi_&&w_>0&&h_>0){
      w_=MulDiv(w_,dpi_,oldScale);h_=MulDiv(h_,dpi_,oldScale);
      x_=y_=-1;
    }
    if(w_<=0)w_=D(510);
    if(h_<=0)h_=D(415);
    if(x_<0||y_<0){x_=(client_w_-w_)/2;y_=(client_h_-h_)/2;}
    Fit();
    overlay::Pointer pointer{};
    if(open_){
      pointer=overlay::ReadPointer(host,client_w_,client_h_);
      auto cursor=pointer.pos;
      if(drag_&&pointer.down){
        if(drag_==19){
          x_=original_.left+cursor.x-start_.x;y_=original_.top+cursor.y-start_.y;
        }else{
          w_=original_.right+cursor.x-start_.x;h_=original_.bottom+cursor.y-start_.y;dirty_=true;
        }
        Fit();
      }else if(drag_)FinishDrag();
      const int mx=cursor.x-x_,my=cursor.y-y_;
      if(mx>=0&&my>=0&&mx<w_&&my<(renderer_==12?h_:D(110))){
        Mouse(WM_MOUSEMOVE,mx,my);
        if(pointer.pressed&&was_open)Mouse(WM_LBUTTONDOWN,mx,my);
      }else if(hover_!=-1){hover_=-1;dirty_=true;}
    }
    if(open_!=was_open){
      if(open_){
        Bl3LiveSession::Log(log_,"F9 | state=%ls mode=%u fps=%u client=%dx%d\n",
          state,mode_,unsigned(always_),client_w_,client_h_);
      }
      FinishDrag();dirty_=true;
      firstDraw_=overlay::Status().draws;awaitingDraw_=open_;checkAfter_=GetTickCount64()+2000;
    }
    const auto result=std::exchange(pending_,Action::none);
    const auto now=GetTickCount64();
    if(!open_&&(!always_||renderer_!=12)&&now>=toast_end_){Suspend();return result;}
    overlay::Frame frame{};
    frame.host=host;frame.width=client_w_;frame.height=client_h_;frame.menu=open_;
    UpdateFPS(frame,now);
    auto status=overlay::Status();
    if(status.error!=lastError_||status.chains!=reportedChains_||
       (awaitingDraw_&&(status.draws!=firstDraw_||now>=checkAfter_))){
      lastError_=status.error;reportedChains_=status.chains;
      if(status.draws!=firstDraw_){
        awaitingDraw_=false;
      }
      checkAfter_=now+10000;
      Bl3LiveSession::Log(log_,"In-game UI | chains=%u dx=%u draws=%u hr=0x%08lx\n",
        status.chains,status.api,status.draws,static_cast<unsigned long>(status.error));
    }
    if(!open_&&now>=toast_end_){panelImage_.reset();overlay::Publish(std::move(frame));return result;}
    std::array<wchar_t,112> detail{};
    if(unsigned(game_render)&&unsigned(game_render>>32)&&unsigned(game_render)<=32768&&(game_render>>32)<=32768)
      swprintf_s(detail.data(),detail.size(),L"Render   %u x %u       Window   %d x %d   (no upscale)",unsigned(game_render),unsigned(game_render>>32),client_w_,client_h_);
    else if(s.width&&s.height&&s.outw&&s.outh)
      swprintf_s(detail.data(),detail.size(),L"Render   %u x %u       Output   %u x %u",s.width,s.height,s.outw,s.outh);
    else swprintf_s(detail.data(),detail.size(),L"Render   --       Window   %d x %d",client_w_,client_h_);
    dirty_|=resolution_!=detail||wcscmp(state_,state)!=0||wcscmp(hint_,hint)!=0;
    const auto preset=s.width&&s.outw?private_output::AutomaticPreset(static_cast<RuntimeQuality>(s.quality)):
      private_output::ModelHint::automatic;
    dirty_|=game_preset_!=preset;
    game_preset_=preset;
    state_=state;hint_=hint;resolution_=detail;
    const int w=open_?w_:D(380),h=open_?(renderer_==12?h_:D(110)):D(34);
    if(dirty_||!panelImage_||panelImage_->w!=w||panelImage_->h!=h){
      panelImage_=Raster(w,h,false);
      dirty_=!panelImage_;
    }
    frame.menu=open_&&bool(panelImage_);
    frame.layers[1]={panelImage_,open_?x_:(client_w_-w)/2,open_?y_:D(50)};
    if(frame.menu&&pointer.software){
      if(!cursorImage_)cursorImage_=Arrow();
      frame.layers[2]={cursorImage_,pointer.pos.x,pointer.pos.y};
    }
    overlay::Publish(std::move(frame));
    return result;
  }
};
} // namespace bl3::ngx
