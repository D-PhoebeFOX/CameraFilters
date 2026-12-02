# CameraFilters

**English** | [简体中文](README.zh-CN.md)

A ReShade-style camera filter plugin for Windows games, built as an **OptiScaler ASI plugin**.
It registers a **Camera Filters** tab in OptiScaler's own in-game menu
(**Insert → PLUGINS → Camera Filters**) and applies color grading, sharpening,
debanding, bloom, depth of field, vignette, film grain, LUTs and HDR10 tone mapping
to the final frame.

The plugin also works as a classic ASI (F12 overlay) when loaded without OptiScaler.

> **UI language:** English, 简体中文 and 日本語. The tab follows the Windows UI
> language by default; you can also pin one under *Other → Language*. OptiScaler
> only renders CJK when its menu loads a font that contains those glyphs, so the
> first time you select Chinese/Japanese press **Configure CJK Font in
> OptiScaler.ini** and restart the game. The plugin writes
> `[Menu] UseHQFont=true` and `TTFFontPath=<system font>` for you and falls back
> to English (instead of drawing empty boxes) until the restart.

## Features

| Group | What you get |
| --- | --- |
| Color | Exposure, temperature, tint, brightness, contrast, saturation/vibrance, gamma |
| Advanced color | Lift / Gamma / Gain, Levels, ACES / Reinhard / Filmic tone curve |
| Sharpen | Unsharp mask or CAS (contrast-adaptive sharpening) |
| Deband | Edge-preserving 3×3 average for gradient banding |
| Clarity | Local contrast |
| Bloom | Threshold / intensity / radius + multi-scale (3-tap) glow |
| Depth of field | Screen-space approximation (focus X/Y/radius, strength, blur scale) |
| Vignette / grain | Strength, radius, color / animated noise |
| LUT | 3D `.cube` files (ReShade-compatible) |
| HDR | HDR10 (PQ) decode → linear grade → soft-shoulder tone map → encode; scRGB; optional sRGB input |
| Presets | Warm, Cool, Cinematic, Vintage, Black & White |
| UI language | English / 简体中文 / 日本語 (Auto follows Windows; CJK needs a font in `OptiScaler.ini`) |
| Safety | Short bounded install wait, duplicate-copy detection, crash guard, FG dedup |

All effect groups are toggles or zero-default sliders: disabled groups cost nothing.

## Requirements

- Windows 10/11 x64.
- **OptiScaler v0.9.5+** or a nightly built **after 2026-11-03** (the plugin API
  landed then). The old `v10.0.0-dev (20261030_…)` nightly has no
  `OptiPluginInit`/`RegisterTab` and cannot show the tab.
- For the HDR path: an HDR10 (PQ) or scRGB swap chain.

## Install (recommended: OptiScaler plugin)

1. Update OptiScaler to v0.9.5+ or a recent nightly.
2. Copy `CameraFilters.asi` to OptiScaler's plugins folder:
   ```
   <game>\OptiScaler\plugins\CameraFilters.asi
   ```
3. In `OptiScaler.ini`:
   ```ini
   [Plugins]
   LoadAsiPlugins=true
   ```
4. Remove any old `CameraFilters.asi` from the game root (two copies install two
   Present hooks; the second copy stays inert and logs a warning).
5. Launch the game, press **Insert**, open **PLUGINS → Camera Filters**.

### Standalone (without OptiScaler)

Inject `CameraFilters.asi` with Ultimate ASI Loader (`dinput8.dll`) or an equivalent
loader. Press **F12** to open the plugin's own menu. Settings are stored in
`<game>\CameraFilters.ini` in both modes.

## HDR10 (PQ) / scRGB

On an HDR10 PQ swap chain (`R10G10B10A2_UNORM` / `A2R10G10B10_UNORM_PACK32`):

1. Decode PQ to paper-white-relative linear (1.0 = paper white, >1 = HDR headroom).
2. Grade in linear: exposure (EV), temperature/tint gains, brightness, contrast,
   saturation/vibrance, gamma.
3. Soft-shoulder tone map: identity below `0.85 × peak`; only over-exposed
   highlights roll off. Optional 4-tap local adaptation (default 0 = neutral).
4. Re-encode to PQ.

`Peak nits = 0` reads the display peak from `IDXGIOutput6` (fallback 1000 nits).
Paper white defaults to 203 nits. The default settings are neutral for normal
content: they do not change the game's normal HDR look, only protect highlights
when you raise exposure.

`R16G16B16A16_FLOAT` (scRGB) is treated as linear HDR (80 nits per unit) and uses
the same tone map. `_SRGB` swap chains are converted by the GPU; the **sRGB input**
toggle is only for `R8G8B8A8_UNORM` games whose output is actually sRGB-encoded.

### What this is not

This is **not** RenoDX. RenoDX replaces per-game tonemapper shaders and reads the
game's internal un-tonemapped HDR signal. This plugin only sees the final swap-chain
image, so it cannot recover highlights the game already clipped and cannot separate
UI from the scene. The HDR path here is HDR10-aware grading + tone mapping, not a
full HDR remaster.

## Compatibility

- **D3D11 / D3D12 / Vulkan**.
- **dlssnr / MFGUnlocker / XeFG / FSR FG:** the D3D12 renderer captures the exact
  swap-chain queue from `CreateSwapChainForHwnd` and verifies that the queue and
  swap chain share the same `ID3D12Device` before submitting. It never reuses
  another plugin's queue. This is what prevents the first-frame `DEVICE_REMOVED`
  crash when multiple plugins create queues.
- Flip-model swap chains use `GetCurrentBackBufferIndex()` (D3D11 and D3D12), with
  per-buffer descriptors.
- `ResizeBuffers` and `ResizeBuffers1` (UE5) are both hooked.
- A 1 ms same-back-buffer guard (**Filter once per frame**) prevents frame
  generation from paying the filter cost twice.
- **Crash guard:** `FilterGuard=1` is armed before the first filtered frame and
  cleared after 300 stable frames. If a previous session died while filtering, the
  next launch starts with filters off so the game always boots.
- The OptiScaler path uses the tab only; the standalone F12 overlay is never
  enabled there.

## Performance

Reference cost on an RX 9070-class GPU (estimates; measure on your system):

| Feature | 1440p | 4K |
| --- | --- | --- |
| Deband / CAS (merged into existing pass) | +0.02–0.1 ms | +0.04–0.2 ms |
| Lift/Gamma/Gain, Levels, ACES, Vibrance | <0.02 ms | <0.02 ms |
| Clarity | +0.03–0.1 ms | +0.06–0.2 ms |
| Multi-scale bloom | +0.05–0.15 ms | +0.1–0.3 ms |
| sRGB / scRGB branches | <0.02 ms | <0.02 ms |
| Everything enabled | ~+0.2–0.5 ms | ~+0.4–1.0 ms |

Shader compilation at pipeline creation takes ~0.4–0.5 s once (not per frame).

## Build

### MinGW-w64 (verified with w64devkit, GCC 16.2)

```bat
build_mingw.bat
```

### MSVC

Open an x64 Native Tools command prompt and run:

```bat
build_msvc.bat
```

### CMake

```bat
cmake -B build
cmake --build build --config Release
```

Output: `CameraFilters.asi`.

Vulkan shaders are precompiled (`shaders/vk/*.o`). If you change the `.glsl` files,
run `tools/build_vk_shaders.bat` (requires glslang and MinGW `ld`).

## Offline tests

No game or OptiScaler needed.

```bat
g++ -O1 -std=c++17 -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE -Iinclude ^
    -o build_tmp\test_opti_host.exe tools\test_opti_host.cpp -luser32
build_tmp\test_opti_host.exe CameraFilters.asi

g++ -O1 -std=c++17 -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE -Iinclude ^
    -o build_tmp\test_dup_host.exe tools\test_dup_host.cpp -luser32
build_tmp\test_dup_host.exe CameraFilters.asi build_tmp\CameraFilters_copy.asi

g++ -O1 -std=c++17 -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE ^
    -include 3rdparty\directx\d3d12_mingw_uuid.h -I3rdparty\directx ^
    -o build_tmp\test_d3d12_host.exe tools\test_d3d12_host.cpp -ld3d12 -ldxgi -luser32
build_tmp\test_d3d12_host.exe

g++ -O1 -std=c++17 -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE ^
    -include 3rdparty\directx\d3d12_mingw_uuid.h -I3rdparty\directx ^
    -o build_tmp\test_d3d12_pixels.exe tools\test_d3d12_pixels.cpp -ld3d12 -ldxgi -luser32 -lgdi32
build_tmp\test_d3d12_pixels.exe gray
build_tmp\test_d3d12_pixels.exe bloom
build_tmp\test_d3d12_pixels.exe hdr
build_tmp\test_d3d12_pixels.exe hdr-exp
build_tmp\test_d3d12_pixels.exe advanced
```

All tests print `RESULT: PASS`. `hdr`/`hdr-exp` verify the PQ round-trip and the
exposure mapping on a real `R10G10B10A2_UNORM` swap chain; `advanced` enables every
new color path but keeps it neutral and checks that a uniform image is unchanged.

## Troubleshooting

Log: `<game>\CameraFilters.log`.

Normal OptiScaler session:

```
CameraFilters 1.1.0 loaded (init source: InitializeASI)
opti_menu: registered tab in the OptiScaler menu (API v3, ...)
D3D12 command queue captured (..., same device)
D3D12 pipeline ready (fmt=24 2560x1440, 4 command slots)
D3D12 filter stable after 300 frames; crash guard cleared
```

- **No tab:** OptiScaler is older than the plugin API (before 2026-11-03) or
  `LoadAsiPlugins` is false. Update OptiScaler.
- **`OptiScaler Plugin API is too old`:** same as above.
- **Two copies / `duplicate copy detected`:** remove the extra `CameraFilters.asi`.
- **Filters off on launch:** a previous session crashed while filtering; the crash
  guard disabled them. Re-enable in the tab.
- **`D3D12 renderer: captured queue ... different device`:** the filter skipped
  itself instead of removing the device. Report it with the log.
- **`D3D12 pipeline FAILED ...`:** shader compilation failed; the log names the
  stage and HRESULT.
- **10 FPS / flashbang:** old versions graded PQ values directly and recompiled
  shaders every frame. Current versions grade in linear and clamp old ini values.

## Project layout

```
src/main.cpp              InitializeASI + OptiPluginInit, install worker, single instance
src/hooks.{h,cpp}         DXGI/D3D11/D3D12/Vulkan hooks, queue/device capture
src/d3d11_renderer.cpp    D3D11 filter + menu
src/d3d12_renderer.cpp    D3D12 filter + menu (same-queue submission)
src/vulkan_renderer.cpp   Vulkan filter + menu (semaphore handoff)
src/shaders_hlsl.{h,cpp}  Shared HLSL (D3D11/D3D12)
shaders/vk/*.glsl         Vulkan GLSL + precompiled SPIR-V objects
src/opti_menu.{h,cpp}     OptiScaler tab
src/menu.cpp              Standalone F12 overlay (no-OptiScaler mode)
src/filter.h              Settings, Renderer interface
src/settings.{h,cpp}      CameraFilters.ini
src/i18n.{h,cpp}          English / Chinese / Japanese UI strings
src/lut.cpp               .cube parser
src/version.h             Version string
include/optiscaler_plugin.h  OptiScaler Plugin SDK (v3)
tools/                    Offline tests + Vulkan shader builder
3rdparty/                 ImGui, MinHook, DirectX-Headers, Vulkan-Headers
```

## Credits

- [OptiScaler](https://github.com/optiscaler/OptiScaler) — host and plugin SDK.
- [Dear ImGui](https://github.com/ocornut/imgui) — UI.
- [MinHook](https://github.com/TsudaKageyu/minhook) — inline hooks.
- [DirectX-Headers](https://github.com/microsoft/DirectX-Headers), [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers).

See `THIRD_PARTY_NOTICES.md` for licenses.

## License

MIT. See [LICENSE](LICENSE).

## Disclaimer

Use only in single-player games or games that explicitly allow mods. Injecting
DLLs/ASI plugins can violate anti-cheat rules; you are responsible for your account.
