# Changelog

## Unreleased — HDR modes + AutoHDR (local build, not published)

- New **HDR mode** selector at the top of the HDR section:
  **Auto / HDR10 PQ / AutoHDR / SDR**.
- **Auto** stays format-native: HDR10 PQ on PQ, scRGB on float, SDR on UNORM.
- **AutoHDR** is now an explicit mode (`HdrMode=2`), not a checkbox.
- **SDR** mode treats the frame as sRGB SDR and re-encodes into an HDR10/scRGB
  container; normal SDR on UNORM.
- AutoHDR quality pass:
  - 9-tap local luminance average (was 4-tap), min radius 24 px.
  - `AutoHdrTarget` (0.10..0.30, default 0.18).
  - Highlight guard and pure-black guard.
  - Gain still clamped to `[1.0, 1.6]`, never darkens bright HDR.
- Fixed a double-decode bug in SDR-in-HDR: the final pass outputs PQ/scRGB, the
  composite now decodes rt1 natively instead of treating it as SDR again.
- New tests: `pixels_hdr-mode1`, `pixels_hdr-sdr`, `pixels_hdr-paper`,
  `pixels_filmic`, `pixels_hud`, `pixels_gamut`, plus existing
  `pixels_autohdr` / `pixels_autohdr-dark`. **18/18 offline tests pass.**
- Neverness To Everness: `HdrMode=2` and `HdrMode=3` both reach
  `D3D12 filter stable after 300 frames`, no device removal.
- Wuthering Waves: AutoHDR + XeFG stable.

### UI / parameter polish

- Every adjustable OptiScaler-tab control now has a compact **R** reset button
  and a **?** help marker with a translated description.
- Color section: the shared amount slider is now labelled **Saturation** (it
  was incorrectly "Amount").
- Contrast is mapped 0.5..1.5 -> 0.75..1.25; HDR black 0..0.1 -> 0..0.05; LGG
  gamma 0.2..3.0 -> 0.68..1.8, so small drags no longer distort the image.
- Filmic tone curve is now `1 - exp(-c)` instead of an unclamped smoothstep,
  removing the abrupt/odd color shift.
- CAS peak was raised (0.30 -> 0.42 base) for a more visible sharpen without
  going overboard.
- Paper white now applies a mild exposure compensation (`sqrt(203/paperWhite)`),
  so changing it is visible on neutral content; 203 remains neutral.
- Tests: `pixels_hdr-paper` (paper white 400 -> ~0.4744 PQ) and `pixels_filmic`
  (stable grey ~70) added.

### Gamut mapping + UI/HUD protection

- **Gamut mapping** (`GamutMap`, 0..1, default 1):
  - Hue/luma-preserving compression of out-of-gamut (negative) channels after
    grading, so saturation/contrast no longer shift hue when clipped.
  - SDR-in-HDR now converts **BT.709 -> BT.2020 primaries**; SDR content no
    longer looks oversaturated in an HDR10 container. Pure BT.709 red ->
    PQ (0.532, 0.327, 0.220) instead of (0.581, 0, 0).
- **UI/HUD protection** (`HudProtectEnable`, `HudProtect`, `HudMargin`):
  - Screen-space, temporal-free mask: thin high-contrast detail (text, numbers,
    icons, crosshair) plus an optional soft screen-edge band.
  - Protected pixels skip grading, LUT, gamut compression, sharpen/CAS,
    clarity, bloom, grain, vignette, DoF and AutoHDR gain. No ghosting.
  - The edge band protects the spatial effects by default (no ungraded border);
    `HudGradeEdges=1` makes it skip the colour grade too for big flat HUD
    panels, at the cost of a soft ungraded frame.
  - **Feathered transitions**: the thin mask now uses ±2/±5 px inner taps and a
    12 px outer ring that rejects long edges, so it fades over 4–6 px around a
    glyph instead of cutting at its edge. The edge band ramps over its whole
    margin. This removes the hard HUD/scene seam.
- **Preset crossfade**: applying a preset eases the live values over ~220 ms
  instead of snapping (INI is written with the final target immediately).

### Contrast, peak nits and per-effect cost

- **Contrast is much gentler**: the UI range is now `0..2` and maps to only
  `0.90..1.10` in the shader, so `1.0 -> 1.1` is ~1% instead of ~5% and no
  longer crushes midtones. Presets were re-balanced to the new scale.
- **Peak nits**: the default is now **1000** (was 0). `0` still means display
  peak; the tab shows the resolved value (e.g. "Auto: 418 nits"). Values below
  100 are clamped to 1000 so a failed display query can no longer collapse the
  tone map to peak = paper white.
- Per-effect cost:
  - DoF: 24 -> 12 taps.
  - Deband: 8 -> 4 taps.
  - HDR local / AutoHDR analysis: 9 -> 5 taps (and 9 PQ decodes -> 5).
  - Bloom composite: 5 PQ decodes -> 1 (taps are blended encoded, then decoded).

### Performance: HUD mask is nearly free

- The thin HUD mask was computed in **both** full-resolution passes (21 taps
  each). It is now computed **once** in the grading pass (13 taps), and the
  composite pass only uses the cheap edge band (0 taps).
- Grain moved into the grading pass, so it still respects the HUD mask without
  needing the mask in the composite.
- Net: HUD protection went from ~42 to ~13 texture taps per pixel. In-game
  (Neverness To Everness, D3D12 HDR10) the title screen went from ~177–179 FPS
  back to ~181 FPS (the pre-HUD baseline was ~182).
- New `pixels_grain` test (grain still varies between neighbouring pixels).
  - Conservative by design; true HUD-less exclusion is not exposed by the
    OptiScaler plugin API. See `docs/AUTOHDR.md`.
- Tests: `pixels_hud` (thin red line stays red while the background is graded)
  and `pixels_gamut` (BT.709 red conversion) added; **18/18 pass**.

### Presets, CAS and smoothing

- **Presets rebuilt**: Default / Cinematic / Natural / Realistic. Default is
  exactly neutral, so it is the initial state and clears the previous look.
  - Cinematic: a little more light/contrast plus a soft vignette.
  - Natural: a little more vivid and crisp.
  - Realistic: slightly desaturated and clean.
  - All strengths are reduced; contrast lands around 1.0–1.15 in the shader.
- **CAS / sharpen range is now 0–5** (was 0–1.5). 1.0 is standard CAS, 5.0 is
  extreme.
- **Saturation is eased** (`0..2` UI -> `0..1.5` shader) with 0 and 1 preserved,
  so small moves near neutral stay subtle but 0 is still grayscale.
- **Reset buttons are localized**: `Reset` / `重置` / `リセット`.

- Limitations: local analysis only; no histogram/global scene analysis; no
  HDR10+ dynamic metadata; UI/HUD exclusion is screen-space heuristic (no
  HUD-less buffer). See `docs/AUTOHDR.md`.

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
