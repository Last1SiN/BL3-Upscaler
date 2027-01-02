#pragma once
// Called on the bootstrap thread, never inside DllMain.
static bool EnsureRuntime(const fs::path& file,unsigned id){
  const auto module=reinterpret_cast<HMODULE>(&__ImageBase);
  const auto entry=FindResourceW(module,MAKEINTRESOURCEW(id),MAKEINTRESOURCEW(10));
  const DWORD size=entry?SizeofResource(module,entry):0;
  if(!size)return false;
  const auto data=static_cast<const BYTE*>(LockResource(LoadResource(module,entry)));
  if(!data)return false;
  const auto previous=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
  if(previous!=INVALID_HANDLE_VALUE){
    LARGE_INTEGER length{};
    bool equal=GetFileSizeEx(previous,&length)&&length.QuadPart==size;
    const auto mapping=equal?CreateFileMappingW(previous,nullptr,PAGE_READONLY,0,0,nullptr):nullptr;
    const auto view=mapping?MapViewOfFile(mapping,FILE_MAP_READ,0,0,0):nullptr;
    equal=view&&!std::memcmp(data,view,size);
    if(view)UnmapViewOfFile(view);
    if(mapping)CloseHandle(mapping);
    CloseHandle(previous);
    if(equal)return true;
  }
  const auto tmp=file.wstring()+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
  const auto output=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
  if(output==INVALID_HANDLE_VALUE)return false;
  DWORD written{};
  const bool ok=WriteFile(output,data,size,&written,nullptr)&&written==size;
  CloseHandle(output);
  if(ok&&MoveFileExW(tmp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING))return true;
  const auto error=GetLastError();
  DeleteFileW(tmp.c_str());
  SetLastError(error);
  return false;
}
enum class Provider { dlss, fsr };
static bool ExtractProvider(const fs::path& dir,Provider provider){
  if(!CreateDirectoryW(dir.c_str(),nullptr)&&GetLastError()!=ERROR_ALREADY_EXISTS)return false;
  return provider==Provider::dlss?EnsureRuntime(dir/L"nvngx_dlss.dll",105):
    EnsureRuntime(dir/L"amd_fidelityfx_upscaler_dx12.dll",106);
}
