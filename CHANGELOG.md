# BL3 Upscaler changelog

## 0.9.5 Beta

- Updated DXGI startup to use the factory created by the game.
- The game keeps rendering normally if the mod cannot attach to the DX12 output.
- DLSS and FSR files are extracted only when needed.
- Shader and cache setup waits until upscaling is enabled.

## 0.9.4 Beta

- Fixed upscaling getting stuck on “Waiting for scene” when using launch options such as `-nostartupmovies`.
- Fixed incorrect scene resolution detection during startup.
- Fixed occasional double clicks in dropdown menus.
- Fixed delayed mouse input in-game after closing the overlay.
- Improved diagnostic logging.

## 0.9.3 Beta

- Reworked the settings menu and FPS counter. Both are now rendered directly in-game.
- Fixed a crash when opening the settings menu with F9 on affected systems.
- Fixed upscaling not working on Low and Very Low graphics presets.
- Fixed incorrect render resolution reporting in the overlay.
- Fixed the anti-aliasing warning disappearing after toggling the upscaler.
- Reduced startup overhead when upscaling is disabled.
- Improved diagnostic logging.

## 0.9.2

- Added local dates and millisecond timestamps to the log. Removed recurring frame and scene dumps. The log retains recent events across restarts and is capped at 256 KiB.
- Updated the overlay and DLL version to 0.9.2.

- Fixed the frozen Vault logo when loading a save or changing maps with upscaling enabled. The main scene buffers now retain the display resolution while the upscaler uses the selected render resolution. This can increase VRAM usage.
- Fixed DLSS processing in the ECHO inventory and switching the upscaler while the inventory is open.
- Fixed F8 cancellation before the first eligible frame. The overlay remains available through F9.
- Added a DirectX 11 warning. Settings and activation stay locked until the game runs in DirectX 12.
- Deferred experimental FSR initialization when DLSS is selected.
- Preserved recent log entries across restarts. If the main log is busy, the mod writes a separate timestamped log in Win64. If that fails, it tries the Windows temporary folder.
- Retained startup, settings, activation and error events for troubleshooting.
