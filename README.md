# CameraFilters

[![Release](https://img.shields.io/github/v/release/D-PhoebeFOX/CameraFilters?sort=semver)](https://github.com/D-PhoebeFOX/CameraFilters/releases)
[![Build](https://github.com/D-PhoebeFOX/CameraFilters/actions/workflows/build.yml/badge.svg)](https://github.com/D-PhoebeFOX/CameraFilters/actions/workflows/build.yml)
[![License: MITNC-1.1](https://img.shields.io/badge/License-MITNC--1.1-red.svg)](LICENSE)
[![Platform](https://img.shields.io/badge/platform-Windows%2010%2F11%20x64-blue)](#requirements)
[![Backends](https://img.shields.io/badge/backends-D3D11%20%7C%20D3D12%20%7C%20Vulkan-green)](#compatibility)

**English** | [简体中文](README.zh-CN.md)

A ReShade-style camera filter plugin for Windows games, built as an **OptiScaler ASI plugin**.
It registers a **Camera Filters** tab in OptiScaler's own in-game menu
(**Insert → PLUGINS → Camera Filters**) and applies color grading, sharpening,
debanding, bloom, depth of field, vignette, film grain, LUTs and HDR10 tone mapping
to the final frame, with optional **gamut mapping** and **UI/HUD protection**.

## 5.0.1 Game HDR

The ASI is self-signed. Windows may show an untrusted publisher. No certificate installation is needed.

Extract **CameraFilters-v5.0.1-win64.zip** into OptiScaler/plugins/. Back up settings and move any old Native82 folder outside plugins first. Standard mode remains recommended for Silver Palace, Wuthering Waves and NTE.

- 134 optional native RenoDX modules passed synthetic WARP readback. 125 expose controls. In-game compatibility is unverified. Where mods are permitted, choose “Try native RenoDX on restart” if detected. Most native modules suspend regular filters. Endfield main post-processing and Vulkan are unconfirmed.
- Collect 60 seconds of local HDR diagnostics in Camera Filters. Review the text before attaching it to a GitHub issue. Missing hooks limit diagnostics. No automatic uploads.
- For startup issues, close the game and remove CameraFilters/Native82/<game-id>/enable.flag.

[安装与恢复 / Guide](docs/GAME_HDR_5.0.0.md) · [模块清单 / Catalog](docs/GAMES_5.0.0.md)

## New in 3.0

- **Full review hardening**: all findings from the independent v2.2.1 review in
  [issue #1](https://github.com/TheAutomatic/CameraFilters/issues/1) are fixed.
  Thank you, **Matheus Ferreira de Souza ([@MatheusFerreiraS](https://github.com/MatheusFerreiraS))**!
  Thanks also to **TheAutomatic** for the upstream fix commit
  [`9ede8d0`](https://github.com/TheAutomatic/CameraFilters/commit/9ede8d089221dc5ce1f753fbcb48a6dc307e6c53)
  (PR #2), merged under the MIT license.
- **Global user presets**: named looks in `%LOCALAPPDATA%\CameraFilters`, with
  per-game auto-apply.
- **RenoDRT full**: highlights/shadows/contrast/flare, Hermite rolloff, OkLab
  dechroma/saturation/hue correction.
- **HDR display management**: peak, SDR white, Windows HDR state and a toggle.
- **SDR-to-HDR output**: on D3D11/D3D12, HDR10 PQ / AutoHDR switch the primary
  and active OptiScaler FG DXGI swap chains to PQ and upgrade SDR input. Vulkan
  uses the color space selected when its swap chain was created; an SDR Vulkan
  chain cannot be upgraded in place and the HDR tab reports the fallback.
  Advanced `HdrContainer` only overrides a missed input declaration.
- **FP16 intermediate targets** for the graded/bloom passes.
- **Shader dump / hot reload** (D3D11/D3D12), a CPU tone-curve preview and a
  real three-backend HDR luminance histogram.
- **RenoDRT branches**: Daniele / Neutwo tone maps and ICtCp hue correction.
- **DLSS / Streamline / FG status** in the Other section.
- **Zero-cost passthrough** when every effect is neutral; the HDR histogram is
  opt-in so it does not add a periodic readback by default.

## New in 2.3

- **RenoDX-inspired tone curves**: RenoDRT (Hermite rolloff), DICE, Frostbite
  and Neutral, next to the original ACES / Reinhard / Filmic options.
- **RenoDX-style grading**: highlights, shadows, 18%-grey midtone contrast and
  hue rotation. Neutral defaults keep the old look.
- **LUT upgrade**: tetrahedral interpolation, strength and a container / sRGB /
  display-linear colour-space bridge.
- **Debug views**: HUD mask, false-colour exposure and a banding ramp.
- **Film grain model**: density-weighted coloured grain with highlight falloff.

## New in 2.2

- **GPU timing** (D3D11/D3D12): last total filter time in milliseconds.
- **Vulkan single-pass**, with LUTs merged into the final pass.
- **Custom preset** and **hold F10** before/after compare.
- **HUD mask** half-rate sampling and a debug view.

## New in 2.0

- **HDR modes**: Auto / HDR10 PQ / AutoHDR / SDR, with a 1000-nit default peak
  and a resolved display-peak readout.
- **Gamut mapping**: hue/luma-preserving out-of-gamut compression; SDR-in-HDR
  converts BT.709 → BT.2020.
- **UI/HUD protection**: feathered, screen-space mask for text/icons and an
  optional edge band; no ghosting.
- **Rebuilt presets**: Default / Warm / Cool / Vivid / Vintage / Black & White / Custom, with a soft
  crossfade when applied.
- **Localized UI**: reset buttons and per-control help in English / 中文 / 日本語;
  gentler contrast and saturation controls.
- **Performance**: HUD mask 13 (9 half-rate) taps, DoF 24 → 12, deband 8 → 4,
  HDR local 9 → 5, bloom 5 → 1 PQ decode. D3D11/D3D12 fuse AutoHDR only when
  grading/effects leave its local luminance estimate unchanged; D3D12 copies a
  same-format result instead of shading a second full-screen composite. Vulkan
  keeps its tested two-pass AutoHDR path. The two-pass FP16 path caches neighbor
  luma in the intermediate alpha channel to avoid repeated PQ RGB decodes.

The plugin also works as a classic ASI (F12 overlay) when loaded without OptiScaler.

> **UI language:** English, 简体中文 and 日本語. The tab follows the Windows UI
> language by default; you can also pin one under *Other → Language*. OptiScaler
> only renders CJK when its menu loads a font that contains those glyphs, so the
> first time you select Chinese/Japanese press **Configure CJK Font in
> OptiScaler.ini** and restart the game. The plugin writes
> `[Menu] UseHQFont=true` and `TTFFontPath=<system font>` for you and falls back
> to English (instead of drawing empty boxes) until the restart.

## At a glance

| Metric | Value |
| --- | --- |
| Renderers | **D3D11, D3D12, Vulkan** |
| Controls | **50+** sliders / checkboxes / color pickers |
| Presets | **7** (Default, Warm, Cool, Vivid, Vintage, Black & White, Custom) |
| UI languages | **3** (English, 简体中文, 日本語) |
| Shader passes | **0** when neutral; **1** merged, **2** two-pass, + **3 half-res** (bloom only) |
| Bloom | 1/2-res brightpass + 9-tap separable Gaussian + 5-tap composite |
| Shader taps | ~63 worst case (tetrahedral LUT); only enabled effects run |
| Distribution | **one ASI, ~3.0 MB, no extra DLLs** |
| Per-frame allocations | **zero** — pipelines, heaps and textures are init/resize only |
| Offline tests | **86/86 PASS** (`tools\run_tests.bat`) |
| Host integration | OptiScaler **plugin API v3** + classic ASI fallback |

## Features

| Group | What you get |
| --- | --- |
| Color | Exposure, temperature, tint, brightness, contrast, saturation/vibrance, gamma |
| Advanced color | Lift / Gamma / Gain, Levels, ACES / Reinhard / Filmic / RenoDRT / DICE / Frostbite / Neutral, highlights, shadows, midtone contrast, hue shift |
| Sharpen | CAS (default) or unsharp mask (contrast-adaptive sharpening) |
| Deband | Edge-preserving 3×3 average for gradient banding |
| Clarity | Local contrast |
| Bloom | Threshold / intensity / radius + multi-scale (5-tap) glow |
| Depth of field | Screen-space approximation (focus X/Y/radius, strength, blur scale) |
| Vignette / grain | Strength, radius, color / animated noise or RenoDX-style film grain |
| LUT | 3D `.cube` files (ReShade-compatible), trilinear or tetrahedral, strength, container / sRGB / linear |
| HDR | HDR mode Auto / HDR10 PQ / AutoHDR / SDR; SDR→HDR10 PQ upgrade with HDR boost; PQ decode → linear grade → tone map → encode; scRGB; FG swap-chain colour space |
| Gamut | Hue/luma-preserving out-of-gamut compression; SDR-in-HDR BT.709 → BT.2020 |
| UI / HUD | Screen-space, feathered, temporal-free mask keeps text, icons and the edge HUD out of the grade and spatial effects |
| Presets | Default, Warm, Cool, Vivid, Vintage, Black & White, Custom + global named user presets |
| UI language | English / 简体中文 / 日本語 (Auto follows Windows; CJK needs a font in `OptiScaler.ini`) |
| Tools | FP16 targets, shader dump / hot reload (D3D11/D3D12), HDR display readout, DLSS/Streamline/FG status |
| Safety | Short bounded install wait, duplicate-copy detection, crash guard, FG dedup |

All effect groups are toggles or zero-default sliders: disabled groups cost nothing.

**Global user presets** live in `%LOCALAPPDATA%\CameraFilters\presets.ini` and are
shared by every game; enable **Auto-apply for this game** to remember one per
game. **Shader dump / hot reload** writes to `CameraFilters_shaders\hlsl` next to
the game; D3D11/D3D12 recompile edited passes, Vulkan stays on precompiled
SPIR-V.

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

`HdrPaperWhite` / `HdrPeakNits` are also saved per game in the `[Games]` section
(`<game exe>.HdrPaperWhite`, `<game exe>.HdrPeakNits`), so one ASI can be shared
between titles without one game's HDR tuning leaking into another.

`R16G16B16A16_FLOAT` (scRGB) is treated as linear HDR (80 nits per unit) and uses
the same tone map. `_SRGB` swap chains are converted by the GPU; the **sRGB input**
toggle is only for `R8G8B8A8_UNORM` games whose output is actually sRGB-encoded.

### What this is not

This is **not** RenoDX. RenoDX replaces per-game tonemapper shaders and reads the
game's internal un-tonemapped HDR signal. This plugin only sees the final swap-chain
image, so it cannot recover highlights the game already clipped. UI/HUD protection
is a screen-space estimate (thin high-contrast detail + a soft edge band), not a
true HUD-less separation — OptiScaler's plugin API does not expose the HUD-less
buffer. The HDR path here is HDR10-aware grading + tone mapping, not a full HDR
remaster.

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
- **Frame generation:** OptiScaler FG creates a secondary swap chain with its
  own DIRECT queue. v1.1.3 tracks the queue per swap chain and follows the
  active output swap chain with a time window, so FG can start/stop/recreate
  without locking the filter onto a dead swap chain. It never submits on the FG
  queue (fixes the Wuthering Waves `0x887A002B` device removal). If FG is
  active, the final FG output is filtered; a separate login/UI swap chain may
  not be.
- **Crash guard:** `FilterGuard=1` is armed before the first filtered frame and
  cleared after 300 stable frames. If a previous session died while filtering, the
  next launch starts with filters off so the game always boots.
- The OptiScaler path uses the tab only; the standalone F12 overlay is never
  enabled there.

## Performance

The filter is a single fused final-frame pass plus a half-resolution bloom chain.
`rt1` and the two bloom targets are the only intermediates; there is no
per-effect render target and no per-frame pipeline creation. See
[`docs/PERFORMANCE.md`](docs/PERFORMANCE.md) for the full pass/tap/VRAM tables.

| Metric | Value |
| --- | --- |
| Full-resolution passes | 2 (final + composite) |
| Half-resolution passes | 3 (bright + blurH + blurV), bloom only |
| Worst-case texture taps | ~55 per pixel, only for enabled effects |
| VRAM at 1440p, 8-byte HDR format | ~44 MB (D3D12/Vulkan), ~74 MB (D3D11 copy) |
| Vulkan SPIR-V total | 159,932 bytes |
| Shader compile | ~0.4–0.5 s once at pipeline creation, never per frame |

Reference cost on an RX 9070-class GPU (estimates; measure on your system):

| Feature | 1440p | 4K |
| --- | --- | --- |
| Deband / CAS (merged into existing pass) | +0.02–0.1 ms | +0.04–0.2 ms |
| Lift/Gamma/Gain, Levels, ACES, Vibrance | <0.02 ms | <0.02 ms |
| Clarity | +0.03–0.1 ms | +0.06–0.2 ms |
| Multi-scale bloom | +0.05–0.15 ms | +0.1–0.3 ms |
| sRGB / scRGB branches | <0.02 ms | <0.02 ms |
| Everything enabled | ~+0.2–0.5 ms | ~+0.4–1.0 ms |

### v1.1.1 shader optimizations

- **DoF grades once instead of 24 times.** The 24 taps are averaged raw and
  passed through the shared `GradeRaw()` once, removing 23 full grade
  evaluations per pixel when DoF is active.
- **Bloom brightpass no longer double-grades** the already-graded `rt1`. The
  Vulkan `bright.frag.spv` shrank from 14,928 to 10,160 bytes (−31.9%).
- **Release builds define `NDEBUG`**, so an ImGui assertion cannot abort a game
  session; debug builds can still opt in.

### v1.1.3 hardening (PR #1 by TheAutomatic)

- **Vulkan** 3-slot fence/UBO ring, per-slot submission state, spec-correct
  `initialLayout`, 2D dummy bloom view, swapchain-format rebuilds and cleanup.
- **D3D12** ring-buffered CB, runtime DEFAULT-heap 3D LUT upload, menu-only
  RTV/viewport/heap binding, `fgDedup` COM leak fix, `OnPreResize` GPU wait.
- **D3D11** back-buffer RTV release + `Flush()` before resize, full GS/HS/DS and
  16-viewport/scissor state restore.
- **Hooks** moved DLL notification work off the loader lock, explicit
  `QueryInterface` for extended DXGI vtable slots, atomic manual detours,
  `SetColorSpace1` (10-bit SDR vs HDR10 PQ), clean shutdown.
- **Shaders** scRGB bloom decode fix, 5-tap multi-scale bloom, sharpen on graded
  `rt1`, CAS HDR headroom, composite grain, corrected DoF golden angle/bokeh.
- **LUT/UI** `.cube` DOMAIN_MIN/MAX, C-locale parsing, CJK sentinel OOB fix,
  debounced INI writes, runtime language switch.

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

Release builds use `/O2 /DNDEBUG` (MSVC) or `-O2 -DNDEBUG` (MinGW), so ImGui
assertions cannot abort a game session. The CI workflow
(`.github/workflows/build.yml`) builds with MinGW-w64 and runs the offline suite
on every push.

Vulkan shaders are precompiled (`shaders/vk/*.o`). If you change the `.glsl` files,
run `tools/build_vk_shaders.bat` (requires glslang and MinGW `ld`).

## Offline tests

No game or OptiScaler needed. Build the ASI first, then run:

```bat
tools\run_tests.bat
```

The script builds the hosts into `build_tmp\testrun`, copies the ASI and runs
**20 checks**:

| Test | What it proves |
| --- | --- |
| `tuning` | contrast/saturation/exposure mappings stay in their intended ranges |
| `opti_host_english` | OptiPluginInit registers one tab and survives 3 draws |
| `opti_host_chinese` | CJK config + localized draw callbacks |
| `pixels_gray` | the D3D12 filter really reaches the back buffer |
| `pixels_dof` | DoF tap loop + single-grade path |
| `pixels_bloom` | brightpass / blur / composite chain |
| `pixels_hud` | UI/HUD mask protects a thin line, graders the background |
| `pixels_gamut` | BT.709 → BT.2020 SDR-in-HDR conversion |
| `pixels_grain` | grain still varies after moving to the grade pass |
| `pixels_hdr` | PQ round-trip on `R10G10B10A2_UNORM` |
| `pixels_hdr-exp` | 0.5-stop exposure mapping |
| `pixels_hdr-mode1` | forced HDR10 PQ |
| `pixels_hdr-sdr` | SDR content re-encoded into HDR |
| `pixels_hdr-paper` | paper-white control is visible |
| `pixels_autohdr` / `pixels_autohdr-dark` | AutoHDR gain and lift |
| `pixels_filmic` | stable filmic shoulder |
| `pixels_advanced` | deband + CAS + clarity + vibrance + LGG + tone curve |
| `d3d12_host` | queue capture + 6 Present calls |
| `dup_host` | duplicate-copy guard: exactly one tab |
| `hdr_system` | JSON, profile packages, HDR modes, native protection, conflict scan, resource rules, importer fixture/outputs |
| `d3d12_game_hdr` | WARP DX12: replacement PSO, params override, CBV restore, fallback, resource/view upgrades |
| `ue_extended` | WARP DX12: Silver Palace/RenoDX UE Extended profile, PS+CS replacement (legacy + stream), Dispatch swap, RTV format rewrite, FP16 resource upgrades (2D/3D), swap-chain proxy API, diagnostics |

Expected tail:

```
PASS: 86   FAIL: 0
```

## Troubleshooting

Log: `<game>\CameraFilters.log`.

Normal OptiScaler session:

```
CameraFilters 2.0.0 loaded (init source: InitializeASI)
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
src/shaders_dxbc.h        Embedded precompiled DXBC (generated)
src/shader_cache.{h,cpp}  Embedded/disk DXBC cache, avoids first-preset compile hitch
shaders/vk/*.glsl         Vulkan GLSL + precompiled SPIR-V objects
src/opti_menu.{h,cpp}     OptiScaler tab
src/menu.cpp              Standalone F12 overlay (no-OptiScaler mode)
src/filter.h              Settings, Renderer interface
src/settings.{h,cpp}      CameraFilters.ini
src/i18n.{h,cpp}          English / Simplified Chinese / Japanese / Traditional Chinese UI strings
src/lut.cpp               .cube parser
src/version.h             Version string
include/optiscaler_plugin.h  OptiScaler Plugin SDK (v3)
tools/                    Offline tests, test runner, Vulkan shader builder
docs/                     Architecture and performance notes
.github/workflows/        CI: MinGW-w64 build + full offline test suite
3rdparty/                 ImGui, MinHook, DirectX-Headers, Vulkan-Headers
```

## Credits

- **[OpenRR-ASI](https://github.com/TheAutomatic/OpenRR-ASI) — TheAutomatic**:
  the OptiScaler.ini `UseHQFont` / `TTFFontPath` CJK-font workflow that made the
  Chinese/Japanese UI possible. TheAutomatic also contributed the v1.1.3
  review/hardening PR (#1: Vulkan synchronization, D3D12/D3D11 resource
  lifetimes, HDR shaders, LUT, CJK OOB fix). Only the CJK approach was borrowed;
  OpenRR-ASI is PolyForm Noncommercial and no OpenRR-ASI code is included.
- **[ReShade](https://github.com/crosire/reshade) — crosire and contributors**:
  effect ordering, `.cube` LUT convention and preset UX (BSD-3-Clause).
- **[OptiScaler](https://github.com/optiscaler/OptiScaler)** — host, plugin API
  and the MIT-licensed Plugin SDK header.
- **[AMD FidelityFX CAS](https://github.com/GPUOpen-Effects/FidelityFX-CAS)** —
  contrast-adaptive sharpening concept (MIT).
- **Krzysztof Narkowicz** — ACES filmic tone-curve fit.
- **[Dear ImGui](https://github.com/ocornut/imgui)** — standalone overlay.
- **[MinHook](https://github.com/TsudaKageyu/minhook)** — inline hooks.
- **[DirectX-Headers](https://github.com/microsoft/DirectX-Headers)**,
  **[Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers)**.

See [`CREDITS.md`](CREDITS.md) for the full acknowledgements and
`THIRD_PARTY_NOTICES.md` for licenses.

## License

From v5.0.1, original CameraFilters work the maintainers may license is source-available under [MITNC-1.1](LICENSE). Anthropic and its affiliates receive no license under MITNC-1.1 when they meet its Excluded Party criteria. Prior [MIT grants](LICENSES/MIT-CameraFilters-legacy.txt) and third-party licenses remain unchanged.

Bundled components keep their own licenses: Dear ImGui (MIT), MinHook
(BSD-2-Clause), Microsoft DirectX-Headers (MIT), Khronos Vulkan-Headers
(Apache-2.0/MIT), and the OptiScaler Plugin SDK header (MIT). Full texts are in
[`LICENSES/`](LICENSES/README.md).

The optional native path bundles a modified ReShade runtime and RenoDX modules. See
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) and
[`CONTRIBUTORS.md`](CONTRIBUTORS.md).

## Disclaimer

Use only in single-player games or games that explicitly allow mods. Injecting
DLLs/ASI plugins can violate anti-cheat rules; you are responsible for your account.
