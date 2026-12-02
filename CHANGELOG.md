# Changelog

## v1.1.0 — 2026-12-03

Chinese and Japanese UI, borrowing the font approach used by OpenRR-ASI.

### UI language
- The OptiScaler tab now ships **English / 简体中文 / 日本語** strings and an
  *Other → Language* picker (Auto / English / Chinese / Japanese). Auto follows
  `GetUserDefaultUILanguage()`.
- OptiScaler cannot be given a font through its plugin API, so the tab checks
  `[Menu] UseHQFont` / `TTFFontPath` in `OptiScaler.ini`. When CJK is selected
  and no font is configured, it shows a **Configure CJK Font in OptiScaler.ini**
  button, writes the keys for you (Microsoft YaHei / SimHei / Yu Gothic /
  Meiryo / MS Gothic, whichever exists) and asks for a restart.
- Until the restart the tab stays English instead of rendering missing-glyph
  boxes. A lightweight guard restores `TTFFontPath` if OptiScaler resets it to
  `auto` when saving its config.
- The standalone F12 overlay merges the same system CJK font directly into its
  own ImGui atlas, so it localizes without touching `OptiScaler.ini`.

## v1.0.0 — 2026-12-03

Initial public release.

### Highlights
- OptiScaler plugin tab: **Insert → PLUGINS → Camera Filters**.
- D3D11, D3D12 and Vulkan renderers.
- HDR10 (PQ) aware grading: decode PQ → paper-white linear grade → soft-shoulder
  tone map → encode. scRGB support and optional sRGB input.
- Color: exposure, temperature, tint, brightness, contrast, saturation/vibrance,
  gamma.
- Advanced color: Lift/Gamma/Gain, Levels, ACES/Reinhard/Filmic tone curves.
- Sharpen: unsharp mask or CAS.
- Deband, Clarity, multi-scale bloom, DoF, vignette, film grain, 3D LUT.
- Presets: Warm, Cool, Cinematic, Vintage, Black & White.

### Compatibility / stability
- Captures the exact swap-chain command queue and verifies it shares the swap
  chain's `ID3D12Device`; no more first-frame `DEVICE_REMOVED` when dlssnr,
  MFGUnlocker, XeFG or FSR FG are active.
- Flip-model back buffers use `GetCurrentBackBufferIndex()` with per-buffer
  descriptors.
- `ResizeBuffers` and `ResizeBuffers1` (UE5) hooks.
- Frame-generation dedup (1 ms same-buffer guard).
- Crash guard: starts with filters off if the previous session died while
  filtering.
- Bounded install wait (no 10 s startup freeze).
- Duplicate-copy detection.

### Notes
- HDR is HDR10-aware grading + tone mapping, not a RenoDX-style internal HDR
  remaster.
