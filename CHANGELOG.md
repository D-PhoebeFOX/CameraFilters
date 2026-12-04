# Changelog

## v2.2.1 — 2026-12-05

- **HUD half-rate mask is now actually cheaper**: it uses 9 taps (1 centre + 4
  inner + 4 outer) instead of spacing the full 13-tap pattern. The debug view
  reflects the half-rate result.
- **GPU timing shows N/A** on backends without support (currently Vulkan) and
  marks itself unavailable if query creation fails, instead of showing
  "waiting" forever.
- Version/docs sync for the 2.2.x line.

## v2.2.0 — 2026-12-05

- **GPU timestamp timing (D3D11/D3D12)**: total filter time in milliseconds is
  read back from timestamp queries and shown in **Other**. Vulkan shows N/A for
  now.
- **Vulkan single-pass**: Vulkan now uses the same merged final pass as
  D3D11/D3D12; the composite pass becomes a blit into the swapchain.
- **LUT in the merged pass**: LUTs no longer force the two-pass pipeline.
- **HUD mask**: optional half-rate sampling (2x texel grid, softer and less
  sensitive to single-pixel UI) plus a debug view (red = text/icon, green =
  spatial mask, blue = edge band).
- **Custom preset**: save the current look with **Save current as Custom** and
  select **Custom** in the preset combo.
- **Before/after compare**: hold **F10** to bypass the filter temporarily; the
  status line shows `Comparing`.
- Removed the duplicate settings reload from lazy standalone-menu init, so it
  cannot overwrite live changes with stale INI values.

## v2.1.1 — 2026-12-05

- Preset crossfade no longer overwrites manual slider edits: touching any
  slider cancels the remaining animation.
- **Reset all** cancels the crossfade, clears the guard warning and resets the
  preset selection to Default in both menus.
- Both menus build their preset labels from the shared `presets.h` table and
  i18n keys, so adding a preset cannot read past a hand-written array or drift
  between menus.
- Vulkan status only counts a frame after `vkQueueSubmit` succeeds.
- D3D11 logs an MSAA swapchain skip once, so the red status line has a reason
  in the log instead of a bare "pipeline failed".

## v2.1.0 — 2026-12-05

- **New Vivid / 鲜艳 preset**, and all presets retuned against the current
  slider easing for a more harmonious look: Warm (1.06 contrast / 1.11
  saturation), Cool (1.07 / 1.08), Vivid (1.15 / 1.35), Vintage (0.94 / 0.78)
  and Black & White (1.14 contrast).
- **Runtime status line** next to **Enable filters**: `Running`, `Off`,
  `Waiting for the game swapchain`, `Waiting for the first filtered frame`, or
  `Pipeline failed - see log`. Renderers report filtered frames and pipeline
  failures so the user can tell whether the filter is actually working.
- **Per-game HDR overrides**: `HdrPaperWhite` / `HdrPeakNits` are saved in the
  `[Games]` section as `<game exe>.<key>`, so one ASI shared between games keeps
  each title's HDR settings. The global keys remain the fallback.
- **Log rotation + INI backup**: `CameraFilters.log` rotates at 8 MB
  (`CameraFilters.log.old`); `CameraFilters.ini` is copied to `.bak` at startup.
- **Shared preset table**: `src/presets.h` is now the single source for the
  standalone menu and the OptiScaler tab.
- **Vulkan crash guard**: Vulkan now arms/clears `FilterGuard` like D3D11/D3D12
  (60 filtered frames, clear on disable).
- Docs sync: 20 tests, 60-frame guard, 13-tap HUD mask, current preset names.

## v2.0.5 — 2026-12-04

- **Loader-lock safety**: `OptiPluginInit` / `InitializeASI` no longer read the
  INI or open the log while OptiScaler holds the loader lock. The language,
  `StandaloneMenu` and every log line are applied later on the install worker
  or the render thread. This closes the remaining file-I/O path from the
  2.0.2/2.0.4 tab fix.
- **HDR peak nits applies immediately**: a manual `HdrPeakNits` value is now
  read from the live settings every frame; `0` keeps the display query.
- **D3D12 crash guard**: only frames that actually drew count toward the
  60-frame guard, matching D3D11 (a failed pipeline no longer clears it).
- Added `test_tuning` to lock the contrast/saturation/exposure mappings
  (20 offline tests total).

## v2.0.4 — 2026-12-04

- **Wider contrast/saturation sliders**: contrast now covers `0.60..1.40`
  (was `0.90..1.10`) and saturation reaches `1.75` (was `1.50`); desaturation is
  1:1 again. Manual tweaks are visible without crushing the image.
- **Restored presets**: Warm (**暖阳**), Cool (**冷调**), Vintage (**复古**) and
  Black & White (**黑白**) are back in both the OptiScaler tab and the standalone
  menu. They use ordinary slider values tuned against the current mapping, so
  the sliders show exactly what the preset applies and the picture updates live.
- The old "Cinematic" preset was intentionally not restored, to avoid confusion
  with the game's own cinematic mode.
- The preset crossfade now keeps running from the present hook, so closing the
  menu right after picking a preset no longer freezes it halfway.

## v2.0.3 — 2026-12-04

- **Crash guard false positives**: the filter could start disabled after a
  normal exit because `FilterGuard` was only cleared after 300 filtered frames
  and stayed armed if the user turned the filter off. It now clears after 60
  frames, clears when the filter is disabled (resetting the stable flag), and
  clears on an explicit unload. The tab shows a warning when the guard turned
  the filter off, and the warning disappears after re-enabling it.
- **Tab label back to ASCII**: `Camera Filters` (the content stays localized).
  A non-Latin sidebar label can render blank / confuse the tab selection on some
  OptiScaler menu builds.
- **Saved UI language is read before `RegisterTab`**, so the tab description and
  content agree with the INI instead of the default Auto language.
- `TextColored` is now checked with `OPTI_API_HAS`, so an older plugin API never
  reads past the end of the running `OptiPluginApi` struct.

## v2.0.2 — 2026-12-04

Bug-fix + performance update over 2.0.1: the OptiScaler tab now appears with the
dxgi/winmm proxy injection, paper white is no longer inverted, and the grade
pass is cheaper.

- **OptiScaler tab missing with dxgi/winmm injection**: `OptiPluginInit` is now
  loader-lock safe. It schedules the hook worker and registers the tab before
  any INI I/O or wait, so OptiScaler's SEH no longer discards the pending tab
  (`Crashed in OptiPluginInit, its tabs are removed`). Verified in-game with the
  `winmm` proxy (Neverness To Everness) and `dxgi` (Wuthering Waves).
- **Tab name localized** (`Camera Filters` / 相机滤镜 / カメラフィルター), and the
  host module path is logged (`opti_menu: host module: ...`).
- **`StandaloneMenu=1` fallback**: keeps the F12 overlay available even when the
  OptiScaler tab registered, for OptiScaler builds/menus that do not render
  plugin tabs.
- **Precomputed white-balance gains**: exposure/temperature/tint `exp2` values
  are computed once in `FillCB` (reusing the vignette alpha + three pad slots),
  removing 4 `exp2` calls per pixel from the grade pass. Neverness To Everness
  (D3D12 HDR10, merged path, Saturation 1.1 / Contrast 1.3 / Sharpen 0.2):
  ~184.5 FPS with HUD protection, ~185.3 without (was ~181.6 before the gains).
- **Paper white direction fixed**: higher paper white is now brighter (the
  compensation was inverted). Native HDR uses `sqrt(paperWhite/203)`; SDR-in-HDR
  maps SDR white directly to paper white. `pixels_hdr-paper` now expects
  ~0.5425 PQ at 400 nits.
- **HDR black point smoothed 0.15x** (`0..0.1` -> `0..0.015`), so small drags are
  very gentle.

## v2.0.1 — 2026-12-04

Performance update: the grade and tone map are merged into one full-resolution
pass on D3D11/D3D12.

- **Single-pass display path**: when bloom, LUT, AutoHDR and HDR local tone
  mapping are off, the final pass now does grade + tone map + encode in one go;
  the renderer copies `rt1` to the back buffer and skips the composite. DoF,
  deband, sharpen/CAS, clarity, vignette, grain and HUD protection stay in that
  pass.
- D3D12: `rt1` -> `CopyResource` -> back buffer. D3D11: the final pass writes the
  back buffer directly (`srcTex_` is already a copy). Vulkan keeps the two-pass
  path for now.
- The two-pass path remains for bloom (needs the graded half-res source), LUT
  (applied on the graded encoded value), AutoHDR and HDR local tone (analyse the
  graded image).
- In-game (Neverness To Everness, D3D12 HDR10) with Saturation=1.1 /
  Contrast=1.3 / Sharpen=0.2: ~188 FPS on the title screen (the two-pass build
  with a similar look was ~175).
- 19/19 offline tests pass; most pixel tests now exercise the merged path.

## v2.0.0 — 2026-12-04

CameraFilters 2.0 is the HDR + UI/HUD update: AutoHDR, gamut mapping, UI/HUD
protection, rebuilt presets, a localized UI, and a large performance pass.

### HDR modes and AutoHDR

- New **HDR mode** selector at the top of the HDR section:
  **Auto / HDR10 PQ / AutoHDR / SDR** (`HdrMode`).
- **Auto** stays format-native: HDR10 PQ on PQ, scRGB on float, SDR on UNORM.
- **AutoHDR** is an explicit mode (`HdrMode=2`), not a checkbox:
  - 9-tap local luminance average (5-tap from v2.0), minimum radius 24 px.
  - `AutoHdrTarget` (0.10..0.30, default 0.18).
  - Highlight guard and pure-black guard; gain clamped to `[1.0, 1.6]`, never
    darkens bright HDR.
- **SDR** mode treats the frame as sRGB SDR and re-encodes it into an HDR10 /
  scRGB container; native SDR on UNORM.
- Fixed a double-decode bug in SDR-in-HDR (the composite now decodes `rt1`
  natively instead of treating it as SDR again).
- **Gamut mapping** (`GamutMap`, 0..1, default 1):
  - Hue/luma-preserving compression of out-of-gamut (negative) channels after
    grading, so saturation/contrast no longer shift hue when clipped.
  - SDR-in-HDR converts **BT.709 -> BT.2020 primaries**; SDR no longer looks
    oversaturated in an HDR10 container. Pure BT.709 red -> PQ
    `(0.532, 0.327, 0.220)` instead of `(0.581, 0, 0)`.
- **Peak nits** (`HdrPeakNits`): default **1000**. `0` still means the display
  peak (`IDXGIOutput6::MaxLuminance`, fallback 1000) and the tab shows the
  resolved value. Any resolved peak below 100 is clamped to 1000, so a failed
  display query can no longer collapse the tone map to peak = paper white.
- Paper white applies a mild exposure compensation (`sqrt(203/paperWhite)`), so
  the control is visible on neutral content; 203 remains neutral.
- Filmic tone curve is now the stable `1 - exp(-max(c, 0))` shoulder instead of
  an unclamped smoothstep, removing the abrupt/odd colour shift.

### UI / HUD protection

- **`HudProtectEnable` / `HudProtect` / `HudMargin` / `HudGradeEdges`**:
  - Screen-space, temporal-free mask: short high-contrast glyphs/icons plus an
    optional soft screen-edge band.
  - A 12 px outer ring rejects long edges (horizon, in-world lines, long bars),
    which the edge band handles instead.
  - **Feathered**: the mask fades over 4–6 px around glyphs and the band ramps
    over its whole margin, so HUD and scene blend without a hard seam.
  - Protected pixels skip grading, LUT, gamut compression, sharpen/CAS,
    clarity, bloom, grain, vignette, DoF and AutoHDR gain.
  - The edge band protects spatial effects by default; `HudGradeEdges=1` makes
    it skip the colour grade too (big flat HUD panels, at the cost of a soft
    ungraded frame).
  - No temporal accumulation, so it cannot ghost or flicker.
- **Performance**: the mask is computed once per frame in the grading pass
  (13 taps); the composite only uses the cheap edge band, and grain moved into
  the grading pass. Net: ~42 -> ~13 taps per pixel.
- `pixels_hud` (thin red line stays red while the background grades to grey) and
  `pixels_grain` (grain still varies after the move) covered by tests.

### Presets, controls and smoothing

- **Presets rebuilt**: Default / Cinematic / Natural / Realistic.
  - Default is exactly neutral and is the initial state.
  - Cinematic: a little more light (exposure) plus a soft vignette.
  - Natural: a little more vivid and crisp.
  - Realistic: slightly desaturated and clean.
  - Applying a preset crossfades over ~220 ms instead of snapping (the INI is
    written with the final target immediately).
- Every adjustable OptiScaler-tab control has a **localized reset button**
  (`Reset` / `重置` / `リセット`) and a **?** help marker with a translated
  description.
- Color section: the shared amount slider is now labelled **Saturation** (it was
  incorrectly "Amount").
- **Contrast** UI is now `0..2` and maps to only `0.90..1.10` in the shader
  (1.0 -> 1.1 is ~1%, not ~5%), so small drags no longer crush midtones.
- **Saturation** is eased (`0..2` UI -> `0..1.5` shader) with 0 and 1 preserved.
- HDR black `0..0.1` -> `0..0.05` and LGG gamma `0.2..3.0` -> `0.68..1.8`.
- **CAS / sharpen range is now 0–5** (was 0–1.5); 1.0 is standard CAS, 5.0 is
  extreme. CAS peak was raised for a more visible sharpen.

### Performance

- HUD mask: computed once in the grading pass, 13 taps (was 42).
- DoF: 24 -> 12 taps.
- Deband: 8 -> 4 taps.
- HDR local / AutoHDR analysis: 9 -> 5 taps (and 9 PQ decodes -> 5).
- Bloom composite: 5 PQ decodes -> 1 (taps blended encoded, then decoded).
- Gamma `pow` chain is skipped when `gamma == 1` (coherent uniform branch).
- In-game (Neverness To Everness, D3D12 HDR10), the title screen went from
  ~177–179 FPS back to ~181 FPS; the pre-HUD baseline was ~182.

### Verification

- **19/19 offline tests pass** (`tools\run_tests.bat`).
- Neverness To Everness: `HdrMode=2` and `HdrMode=3` both reach
  `D3D12 filter stable after 300 frames`, no device removal.
- Wuthering Waves: AutoHDR + XeFG stable.
- Arknights Endfield: plugin loads and the Camera Filters tab is registered.

### Limitations

- Local analysis only; no histogram/global scene analysis.
- No HDR10+ / dynamic metadata.
- UI/HUD exclusion is screen-space heuristic: OptiScaler's plugin API does not
  expose a HUD-less buffer or UI mask, so true per-pixel exclusion is not
  possible yet. Large flat HUD panels are covered by the edge band (spatial
  effects) only.
- SDR mode assumes sRGB-encoded SDR content; it cannot detect that automatically.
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
