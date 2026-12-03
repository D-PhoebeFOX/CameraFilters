# Changelog

## Unreleased — AutoHDR (local build, not published)

- Optional **AutoHDR** for HDR10 (PQ) / scRGB swap chains, default **off**.
- 4-tap local luminance estimate (min radius 24 px), 0.18 paper-white target.
- Gain clamped to `[1.0, 1.6]`: lifts dark/mid content, never darkens bright HDR.
- Slightly earlier tone-map shoulder at higher strength.
- New `AutoHdr` / `AutoHdrStrength` INI keys and UI controls in both menus.
- New `pixels_autohdr` (100-nit identity) and `pixels_autohdr-dark`
  (20-nit lift) tests; 12/12 offline tests pass.
- Verified in Neverness To Everness and Wuthering Waves (XeFG) with AutoHDR on:
  300 stable frames, no device removal.
- First-version limitations: no histogram/global analysis, no SDR→HDR, no
  gamut mapping, no UI/HUD separation. See `docs/AUTOHDR.md`.

## v1.1.3 — 2026-12-03

Merged review/hardening PR **#1 by TheAutomatic** (OpenRR-ASI), plus the
frame-generation work from v1.1.2.

### Stability / correctness
- **Vulkan**: 3-slot fence/UBO ring buffer with per-slot submission state,
  spec-correct `initialLayout`, 1×1 2D dummy bloom view, swapchain-format
  rebuilds, and resource cleanup on `Destroy`/init failure.
- **D3D12**: ring-buffered constant buffer, runtime DEFAULT-heap 3D LUT upload
  via staging buffer + `CopyTextureRegion`, menu-only RTV/viewport/heap binding,
  `fgDedup` COM leak fix, `ImGui NumFramesInFlight = kSlots`, and
  `OnPreResize` GPU wait/teardown.
- **D3D11**: release back-buffer RTVs and `Flush()` before `ResizeBuffers`,
  save/restore GS/HS/DS and up to 16 viewports/scissors, menu-only RTV binding.
- **Hooks/lifecycle**: DLL notification hooking moved off the loader lock,
  explicit `QueryInterface` before extended DXGI vtable slots, atomic manual
  detours with RX trampolines, `SetColorSpace1` to distinguish 10-bit SDR from
  HDR10 PQ, clean `hooks::Shutdown`, Vulkan window/queue/color-space capture.
- **Frame generation**: per-swapchain queues plus a time-windowed active-output
  swapchain so FG can start/stop/recreate without locking the filter onto a
  dead swapchain.

### Shaders / HDR
- Fixed scRGB bloom decoding; 5-tap 2D cross multi-scale bloom across SDR/HDR.
- Sharpen moved onto the graded `rt1` in the composite pass; CAS preserves HDR
  headroom.
- Film grain moved to the composite pass with resolution-independent coordinates
  and a wrapped frame counter.
- DoF golden angle corrected to `2.39996323` rad with aspect-ratio-corrected
  bokeh.
- Recompiled and `spirv-val`-validated the Vulkan shaders.

### LUT / settings / UI
- `.cube` `DOMAIN_MIN` / `DOMAIN_MAX` resampling; C-locale `charconv` parsing and
  formatting.
- Shared `shaders::FillCB`; LUT dirty-flag TOCTOU replaced with monotonic
  generation snapshots.
- Missing null sentinels in `PickCjkFontW` (OOB read fix).
- Debounced slider/color INI writes, clamped DoF/vignette settings, runtime
  OptiScaler language switching.
- Zero-overhead passthrough when the filter and menu are both inactive.

### Verification
- 10/10 offline tests pass.
- Merged build verified in **Wuthering Waves** (XeFG on, 120 s stable) and
  **Neverness To Everness**.

## v1.1.2 — 2026-12-03

Frame-generation compatibility fix found while installing into Wuthering Waves.

### Frame generation
- OptiScaler FG creates a **secondary swap chain with its own DIRECT queue**.
  v1.1.1 captured the latest queue globally, so the filter submitted on the FG
  queue and the device was removed (`DXGI_ERROR_DEVICE_REMOVED` /
  `0x887A002B`) on the first filtered FG frame.
- Queues are now tracked **per swap chain** (`D3D12QueueForSwapChain`). The
  renderer submits on the queue that belongs to the swap chain it is filtering.
- The first D3D12 device/queue capture is no longer overwritten by FG/helper
  swap chains.
- The filter follows the **active output swap chain**: it filters the primary
  until a secondary (FG) output starts presenting, then switches to that output
  instead of filtering both (which would apply the grade twice).
- Wuthering Waves now runs with CameraFilters + XeFG enabled, reaches
  `D3D12 filter stable after 300 frames`, and no longer removes the device.

### Notes
- If a game's login/UI is drawn on a separate non-FG swap chain, that layer may
  not be filtered; the 3D output is.

## v1.1.1 — 2026-12-03

Performance and stability pass on top of the multilingual v1.1.0 release.

### Performance
- **DoF: 24 tap-grades → 1 grade per pixel.** The 24 golden-angle taps are
  averaged in raw space and sent through the shared `GradeRaw()` once. This
  removes 23 full color-grade evaluations per pixel when DoF is active.
- **Bloom brightpass no longer double-grades `rt1`.** The source is already
  graded, so the pass now only decodes → thresholds → re-encodes. Vulkan
  `bright.frag` SPIR-V shrank from 14,928 to 10,160 bytes (−31.9%).
- Release builds define `NDEBUG`; ImGui assertions can no longer abort a game
  session in the shipped ASI.
- The standalone overlay uses the system CJK font as a replacement instead of
  `MergeMode`, avoiding the ImGui implicit-reference-size assertion.

### Localization fixes
- `Auto` language now resolves to the real Windows language before picking a
  font, so a Japanese Windows gets Yu Gothic/Meiryo instead of a Chinese-only
  font.
- The standalone overlay merges/loads the CJK font for `Auto` as well, not only
  when `Language` is explicitly 2 or 3.

### Project
- `CREDITS.md`: OpenRR-ASI (CJK approach), ReShade, OptiScaler, FidelityFX CAS,
  Narkowicz ACES, ImGui, MinHook and headers.
- `docs/ARCHITECTURE.md` and `docs/PERFORMANCE.md`: pass tables, texture taps,
  VRAM tables, shader sizes and test matrix.
- `tools/run_tests.bat`: builds and runs all 10 offline checks.
- GitHub Actions CI: MinGW-w64 build + full offline suite on every push.
- New `pixels_dof` regression test.
- README: badges, at-a-glance metrics and detailed performance data.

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
