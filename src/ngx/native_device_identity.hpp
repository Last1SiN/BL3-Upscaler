#pragma once
// ReShade 4a50d1e hooks ID3D12Resource::GetDevice to return its device proxy.
// Its QueryInterface(IID_UnwrappedObject) returns an AddRef'd original device.
// Compare only that exact native device; never infer ownership from a proxy
// address, adapter identity, resource shape or private object memory.
#include <cstdint>
#include <d3d12.h>
namespace bl3::ngx {
inline constexpr IID kReShadeUnwrappedDevice = {
  0x7f2c9a11,0x3b4e,0x4d6a,{0x81,0x2f,0x5e,0x9c,0xd3,0x7a,0x1b,0x42}};
inline bool MatchesOriginalD3D12Device(ID3D12Device* owner,uint64_t expected) noexcept {
  if(!owner||!expected)return false;
  if(reinterpret_cast<uint64_t>(owner)==expected)return true;
  ID3D12Device* original=nullptr;
  const HRESULT hr=owner->QueryInterface(kReShadeUnwrappedDevice,reinterpret_cast<void**>(&original));
  const bool same=SUCCEEDED(hr)&&original&&reinterpret_cast<uint64_t>(original)==expected;
  if(original)original->Release();
  return same;
}
} // namespace bl3::ngx
