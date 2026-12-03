## CameraFilters v1.1.2

ReShade-style camera filters for OptiScaler. A **Camera Filters** tab is added to
OptiScaler's in-game menu (Insert → PLUGINS → Camera Filters).

This release fixes **frame-generation compatibility**, found while installing
into **Wuthering Waves**, **Arknights Endfield** and **Neverness To Everness**.

### Frame-generation fix

OptiScaler's frame generation creates a **secondary swap chain with its own
DIRECT command queue**. v1.1.1 captured the latest queue globally, so the filter
submitted on the FG queue and the device was removed
(`DXGI_ERROR_DEVICE_REMOVED` / `0x887A002B`) on the first filtered FG frame.

v1.1.2 changes this:

- Queues are tracked **per swap chain** (`D3D12QueueForSwapChain`).
- Each renderer submits on the queue that belongs to the swap chain it filters.
- The first D3D12 device/queue capture is never overwritten by FG/helper swap
  chains.
- The filter follows the **active output swap chain**: primary until a secondary
  (FG) output starts presenting, then that output. Filtering both would apply the
  grade twice.
- Wuthering Waves now runs with CameraFilters + XeFG enabled, reaches
  `D3D12 filter stable after 300 frames`, and no longer removes the device.
- Neverness To Everness was re-verified: tab registered, D3D12 pipeline ready,
  300 stable frames, no crash.

### At a glance

| Metric | Value |
| --- | --- |
| Renderers | D3D11 / D3D12 / Vulkan |
| Controls | 50+ sliders, checkboxes and color pickers |
| Presets | 5 |
| UI languages | English / 简体中文 / 日本語 |
| Shader passes | 2 full-res + 3 half-res (bloom only) |
| Distribution | one ASI, 1,919,934 bytes (~1.83 MiB), no extra DLLs |
| Offline tests | 10/10 PASS |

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
- dlssnr / MFGUnlocker / XeFG / FSR FG safe: per-swap-chain queue capture and
  device validation.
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
CameraFilters.asi               E0993236E7B3FF26E28A31CCC6F53184DB417B562F74D9001720543C355F7039
CameraFilters-v1.1.2-win64.zip  DDD769BDF34EA384E85BF7389A95D4020134AFC5C1E1CFA3572C9CB062EB6576
```

See `README.md` for build, tests and troubleshooting.
