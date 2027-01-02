# BL3 Upscaler 0.9.5-test1

[English](README.md) · [Русский](README_RU.md)

Adds NVIDIA DLSS, DLAA and AMD FSR to Borderlands 3. Press **F9** to switch upscalers, change quality settings or pick a DLSS preset while you play.

I tested 0.9.4 on a GeForce RTX 5070 Ti. It's still in beta because I haven't tested it on Radeon hardware yet.

## Installation

1. Close the game and copy `X3DAudio1_7.dll` from the archive into `Borderlands 3\OakGame\Binaries\Win64`, next to `Borderlands3.exe`.
2. In the game's graphics settings, turn off anti-aliasing. If you switch from DirectX 11 to **DirectX 12**, restart the game.
3. Press **F9**, choose an upscaler and set **Enabled** to **On**.

## Controls

| Key | Action |
| --- | --- |
| F9 or Insert | Open or close the menu |
| F8 | Toggle the upscaler |
| F7 | Next quality mode |
| F10 | Next DLSS preset |
| F6 | Show or hide FPS |

Rebind keys under **Hotkeys**. Under **Settings**, you can choose where the FPS counter appears and keep it visible with the menu closed.

## Graphics card support

For GeForce RTX, I recommend **DLSS**. On Radeon, choose **FSR (Automatic)**. It uses FSR 4 when available and falls back to FSR 3.1.6.

FSR 4 Full on RTX is experimental and requires Shader Model 6.6. FSR 3.1.6 requires Shader Model 6.2.

| Graphics card | Architecture | DLSS / DLAA | FSR 3.1.6 | FSR 4.1.2 |
| --- | --- | --- | --- | --- |
| GeForce GTX 10 | Pascal | — | Yes | — |
| GeForce GTX 16 | Turing | — | Yes | — |
| GeForce RTX 20 | Turing | Yes | Yes | Experimental |
| GeForce RTX 30 | Ampere | Yes | Yes | Experimental |
| GeForce RTX 40 | Ada Lovelace | Yes | Yes | Experimental |
| GeForce RTX 50 | Blackwell | Yes | Yes | Experimental |
| Radeon RX 500 | Polaris | — | Yes | — |
| Radeon RX Vega | Vega | — | Yes | — |
| Radeon RX 5000 | RDNA | — | Yes | — |
| Radeon RX 6000 | RDNA 2 | — | Fallback | Automatic |
| Radeon RX 7000 | RDNA 3 | — | Fallback | Automatic |
| Radeon RX 9000 | RDNA 4 | — | Fallback | Automatic |

[NVIDIA DLSS](https://www.nvidia.com/en-us/geforce/technologies/dlss/) · [AMD FSR](https://gpuopen.com/amd-fsr-upscaling/)

## Bug reports

Please include your graphics card, resolution, upscaler and quality mode. Attach `Win64\BL3Upscaler.log` and the local time of the issue. The log retains recent events across restarts up to 256 KiB.

## Uninstall

Close the game and remove `X3DAudio1_7.dll` and `BL3Upscaler-runtime` from `Win64`. To clear the settings, cache and log, delete `BL3Upscaler.ini`, `BL3Upscaler-cache` and `BL3Upscaler.log`.

## Credits

**Development** — OpenAI Codex and DeepSeek

**Design, testing & QA** — Last1SiN

**[MinHook](https://github.com/TsudaKageyu/minhook)** — Tsuda Kageyu

**[HDE64](https://github.com/TsudaKageyu/minhook/tree/master/src/hde)** — Vyacheslav Patkov

## License

[GNU GPLv3](LICENSE) · [Additional terms](ADDITIONAL_TERMS.md) · [Third-party licenses](LICENSES/)

This software contains source code provided by NVIDIA Corporation.
