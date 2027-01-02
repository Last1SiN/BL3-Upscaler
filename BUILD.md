# BL3 Upscaler 0.9.5-test1 source

Standalone build for Windows x64. The runtime DLLs are embedded unchanged.

Use an x64 Visual Studio developer shell with MSVC, MASM, Windows SDK, CMake 3.27 or newer and Python 3. The tested toolchain used Visual Studio 18 2026 and Windows SDK 10.0.26100.0. Obtain the [NVIDIA DLSS SDK](https://github.com/NVIDIA/DLSS/tree/a291cc7d2cc642a51566f3dfd5376f635cd1b284) separately, including the x64 static NGX library. Point BL3_DLSS_ROOT at the SDK checkout.

Run from the extracted source directory in PowerShell. First copy nvngx_dlss.dll and amd_fidelityfx_upscaler_dx12.dll from the matching installed BL3Upscaler-runtime folder into this directory. The binary release extracts both on first launch.

```powershell
fxc /nologo /WX /D BL3_COMPUTE_TAAU=1 /T cs_5_0 /E main /O3 /Fo convert_compute_taau.cso src/ngx/private_output/convert_cs.hlsl
fxc /nologo /WX /T cs_5_0 /E main /O3 /Fo scene_recovery.cso src/ngx/private_output/scene_recovery_cs.hlsl
python -B tools/ngx/tests/build_full.py
cmake -S . -B build -A x64 "-DBL3_SHADER_DIR=$PWD" -DBL3_DLSS_ROOT="D:/SDK/DLSS"
cmake --build build --config Release --target bl3engine
```

The generator uses the NVIDIA driver to build SM 86, 89 and 120 kernels offline. Driver 621.12 produced the reference packs. Check sizes and hashes in bl3_engine_dll.cpp and bl3_full_tensor.hpp if rebuilding on another driver.

Install build/Release/X3DAudio1_7.dll next to Borderlands3.exe. Build the optional standalone_check target and run it from build/Release to verify audio forwarding, D3D12 device creation and extraction.

## Standalone regression tests

Build both test targets after configuring the project. Run on Windows with DX11 and DX12 support.

```powershell
cmake --build build --config Release --target standalone_check ui_check
ctest --test-dir build -C Release --output-on-failure
```

For instrumented builds configure a separate build directory with -DBL3_DIAGNOSTICS=ON. This enables DXGI color tracking, window and viewport logging and GPU timings. The sampler records up to fifteen two-second intervals per output configuration. The tests use hidden windows and synthetic input. They do not verify the game's loading screen or HDR performance.

## Source and third-party components

- The BL3 integration, menu, scene conversion, recovery and experimental kernel generator are part of the mod. OpenAI Codex and DeepSeek implemented the mod. Last1SiN designed and tested it. The DLSS and FSR models belong to their respective vendors.
- src/ngx/amd contains four AMD headers with the original notices. The local README lists changes and the exact upstream revision.
- minhook contains MinHook including HDE. The plugin links the x64 decoder. Upstream commit 8fda4f5481fed5797dc2651cd91e238e9b3928c6.
- NVIDIA NGX is linked from the separately obtained SDK. This software contains source code provided by NVIDIA Corporation.

See LICENSE, ADDITIONAL_TERMS.md and LICENSES for terms.
