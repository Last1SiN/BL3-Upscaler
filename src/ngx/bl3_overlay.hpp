#pragma once
#include <windows.h>
#include <memory>
#include <vector>
#include <array>
#include <cstdint>
#include <cstdio>

namespace bl3::ngx::overlay {
// Immutable pixels, in game client coordinates. The controller never
// touches a swap chain and Present never dereferences a panel or FILE*.
struct Bitmap {int w,h; std::vector<uint32_t> bgra;};
using Image=std::shared_ptr<const Bitmap>;
struct Layer {Image image; int x{},y{};};
struct Frame {
  HWND host{};
  int width{},height{};
  bool menu{};
  std::array<Layer,3> layers{}; // counters, panel, virtual cursor
};
struct Pointer {POINT pos{}; bool down{},pressed{},software{};};
HWND OutputWindow() noexcept;
bool HasD3D12Output() noexcept;
struct OutputInfo {unsigned changes,format,presents,sync,color;HRESULT resize;};
OutputInfo OutputStatus() noexcept;
uint64_t OutputSize() noexcept;
void Publish(Frame frame) noexcept;
void Hide() noexcept;
Pointer ReadPointer(HWND host,int w,int h) noexcept;
bool Install(FILE* log) noexcept;
struct Stats {unsigned chains{},draws{},api{};HRESULT error{};};
Stats Status() noexcept;
}
