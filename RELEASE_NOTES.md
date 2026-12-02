## CameraFilters v1.1.0

ReShade-style camera filters for OptiScaler. A **Camera Filters** tab is added to
OptiScaler's in-game menu (Insert → PLUGINS → Camera Filters).

This release adds **English / 简体中文 / 日本語** to the tab.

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

OptiScaler builds its menu font from `[Menu] TTFFontPath` and only then has CJK
glyphs. The plugin never injects a font into OptiScaler; it configures the ini
for you:

1. Open **Other → Language** and pick **Auto**, **English**, **中文** or **日本語**.
2. If OptiScaler has no CJK font yet, press **Configure CJK Font in OptiScaler.ini**.
   The plugin writes `UseHQFont=true` and a `TTFFontPath` pointing at a system
   font (Microsoft YaHei / SimHei / Yu Gothic / Meiryo / MS Gothic).
3. Restart the game. Until then the tab falls back to English, so no empty boxes.

A small guard restores `TTFFontPath` if OptiScaler resets it to `auto` while
saving its config. The standalone F12 overlay merges the system CJK font into
its own ImGui atlas and needs no ini change.

### Highlights

- HDR10 (PQ) decode → paper-white linear grade → soft-shoulder tone map → encode.
  scRGB support; optional sRGB input for UNORM games.
- Color: exposure, temperature, tint, brightness, contrast, saturation/vibrance, gamma.
- Advanced color: Lift/Gamma/Gain, Levels, ACES/Reinhard/Filmic tone curves.
- Sharpen: unsharp mask or CAS.
- Deband, Clarity, multi-scale bloom, DoF, vignette, film grain, 3D LUT.
- Presets: Warm, Cool, Cinematic, Vintage, Black & White.
- D3D11, D3D12 and Vulkan.
- dlssnr / MFGUnlocker / XeFG / FSR FG safe: D3D12 captures the exact swap-chain
  queue and verifies it shares the swap chain's device.
- `ResizeBuffers1`, flip-model per-buffer descriptors, frame-generation dedup,
  crash guard.

### SHA-256

```
CameraFilters.asi               EF0E5D71550B9D6F539B07D1BE0A06E71E331784B57AFFF2DF4AF1D4F2497A46
CameraFilters-v1.1.0-win64.zip  F3A5E61A7785C745BC2766828AC467B89DFCB485D1534FFC36D0170279CE2F73
```

See `README.md` for build, tests and troubleshooting.
