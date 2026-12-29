#include <windows.h>
#include <bit>

// BL3 imports both legacy X3DAudio exports at startup. Leave DXGI and
// D3D12 loading entirely to the engine. Resolve audio only on first use.
namespace {
HMODULE SystemAudio(){
  wchar_t file[MAX_PATH]{};
  const auto n=GetSystemDirectoryW(file,MAX_PATH);
  if(!n||n>=MAX_PATH||wcscat_s(file,L"\\X3DAudio1_7.dll"))return nullptr;
  return LoadLibraryExW(file,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
}
FARPROC AudioExport(const char* name){
  static const auto module=SystemAudio();
  const auto proc=module?GetProcAddress(module,name):nullptr;
  if(!proc)RaiseException(ERROR_PROC_NOT_FOUND,EXCEPTION_NONCONTINUABLE,0,nullptr);
  return proc;
}
}

extern "C" __declspec(dllexport) void WINAPI X3DAudioInitialize(
    UINT32 mask,float speed,BYTE* handle){
  static const auto call=std::bit_cast<decltype(&X3DAudioInitialize)>(AudioExport("X3DAudioInitialize"));
  call(mask,speed,handle);
}
extern "C" __declspec(dllexport) void WINAPI X3DAudioCalculate(
    const BYTE* handle,const void* listener,const void* emitter,UINT32 flags,void* settings){
  static const auto call=std::bit_cast<decltype(&X3DAudioCalculate)>(AudioExport("X3DAudioCalculate"));
  call(handle,listener,emitter,flags,settings);
}
