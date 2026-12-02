## CameraFilters v1.0.0

ReShade-style camera filters for OptiScaler. A **Camera Filters** tab is added to
OptiScaler's in-game menu (Insert → PLUGINS → Camera Filters).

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
- English-only UI (OptiScaler's menu font is Latin-only; plugin API has no font hook).

### SHA-256

```
CameraFilters.asi               B81D17A1EA78CC66035292D90AF4C41F73FDD788AD1D275F01DED2F9BB33F08E
CameraFilters-v1.0.0-win64.zip  49822098143B374FE7CCE46F87212641375AB2AD44E2E2C48B9F21E4B9A95782
```

See `README.md` for build, tests and troubleshooting.
