## CameraFilters v1.1.1

ReShade-style camera filters for OptiScaler. A **Camera Filters** tab is added to
OptiScaler's in-game menu (Insert → PLUGINS → Camera Filters).

This is the performance/stability pass on top of the multilingual **v1.1.0**.
The Chinese/Japanese UI is included.

### At a glance

| Metric | Value |
| --- | --- |
| Renderers | D3D11 / D3D12 / Vulkan |
| Controls | 50+ sliders, checkboxes and color pickers |
| Presets | 5 |
| UI languages | English / 简体中文 / 日本語 |
| Shader passes | 2 full-res + 3 half-res (bloom only) |
| Distribution | one ASI, 1,917,420 bytes (~1.83 MiB), no extra DLLs |
| Offline tests | 10/10 PASS |

### What changed in v1.1.1

- **DoF: 24 tap-grades → 1 grade per pixel.** The 24 golden-angle taps are
  averaged in raw space and sent through the shared `GradeRaw()` once, removing
  23 full color-grade evaluations per pixel when DoF is active.
- **Bloom brightpass no longer double-grades `rt1`.** It now only decodes →
  thresholds → re-encodes. Vulkan `bright.frag` SPIR-V shrank from 14,928 to
  10,160 bytes (−31.9%).
- **Release builds use `NDEBUG`**, so an ImGui assertion cannot abort a game
  session in the shipped ASI.
- **`Auto` language resolves before font selection**, so a Japanese Windows gets
  Yu Gothic/Meiryo; the standalone overlay now loads CJK for `Auto` too.
- **Standalone CJK font is a replacement rather than `MergeMode`**, avoiding the
  ImGui implicit-reference-size assertion.
- New `pixels_dof` regression test; **10/10 offline checks pass**.
- New `CREDITS.md`, `docs/ARCHITECTURE.md`, `docs/PERFORMANCE.md`,
  `tools/run_tests.bat` and GitHub Actions CI.

### Install

1. OptiScaler **v0.9.5+** or a nightly built after **2026-11-03**.
2. Copy `CameraFilters.asi` to `<game>\OptiScaler\plugins\`.
3. In `OptiScaler.ini`:
   ```ini
   [Plugins]
   LoadAsiPlugins=true
   ```
4. Remove any old `CameraFilters.asi` from the game root.
5. Press **Insert → PLUGINS → Camera Filters**.

### Language / CJK font

Open **Other → Language** and pick **Auto**, **English**, **中文** or **日本語**.
If OptiScaler has no CJK font yet, press **Configure CJK Font in OptiScaler.ini**;
the plugin writes `[Menu] UseHQFont=true` and a `TTFFontPath` to a system font
(Microsoft YaHei / SimHei / Yu Gothic / Meiryo / MS Gothic), then restart.
Until the restart the tab falls back to English instead of drawing empty boxes.

### Highlights

- HDR10 (PQ) decode → paper-white linear grade → soft-shoulder tone map → encode.
  scRGB support; optional sRGB input for UNORM games.
- Color: exposure, temperature, tint, brightness, contrast, saturation/vibrance,
  gamma.
- Advanced color: Lift/Gamma/Gain, Levels, ACES/Reinhard/Filmic tone curves.
- Sharpen: unsharp mask or CAS.
- Deband, Clarity, multi-scale bloom, DoF, vignette, film grain, 3D LUT.
- Presets: Warm, Cool, Cinematic, Vintage, Black & White.
- D3D11, D3D12 and Vulkan.
- dlssnr / MFGUnlocker / XeFG / FSR FG safe: D3D12 captures the exact swap-chain
  queue and verifies it shares the swap chain's device.
- `ResizeBuffers1`, flip-model per-buffer descriptors, frame-generation dedup,
  crash guard.

### Credits

The CJK font workflow is adapted from **OpenRR-ASI by TheAutomatic**
(https://github.com/TheAutomatic/OpenRR-ASI). Only the approach was borrowed; no
OpenRR-ASI code is included (its license is PolyForm Noncommercial 1.0.0).

Also credited: **ReShade / crosire** (effect ordering, `.cube` LUT, preset UX),
**OptiScaler** (host + MIT plugin SDK header), **AMD FidelityFX CAS** (concept),
**Krzysztof Narkowicz** (ACES fit), Dear ImGui, MinHook, DirectX-Headers and
Vulkan-Headers. See `CREDITS.md` and `THIRD_PARTY_NOTICES.md`.

### SHA-256

```
CameraFilters.asi               CB4B24BA0854BB06862101E9C9733999B27899ECE166D0FF9E6F5C8E82B9E022
CameraFilters-v1.1.1-win64.zip  7F08F93B26596409721BF893D3F8FA89E1182CA192F805CD93173218C7928566
```

See `README.md` for build, tests and troubleshooting.
