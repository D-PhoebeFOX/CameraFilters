## CameraFilters v1.1.3

ReShade-style camera filters for OptiScaler. A **Camera Filters** tab is added to
OptiScaler's in-game menu (Insert → PLUGINS → Camera Filters).

This release merges the **review/hardening PR #1 by TheAutomatic** (author of
OpenRR-ASI) and keeps the v1.1.2 frame-generation fix.

### Special thanks

Thank you to **TheAutomatic** ([@TheAutomatic](https://github.com/TheAutomatic),
author of [OpenRR-ASI](https://github.com/TheAutomatic/OpenRR-ASI)) for the
v1.1.3 review/hardening PR #1. His work on Vulkan synchronization, D3D12/D3D11
resource lifetimes, HDR shaders, LUT handling and the CJK font out-of-bounds fix
made this release significantly more solid. The multilingual UI also exists
because of the OptiScaler.ini font approach he documented in OpenRR-ASI. Really
appreciate the time and effort.

### PR #1: stability, HDR and performance hardening

- **Vulkan**: 3-slot fence/UBO ring with per-slot submission state, spec-correct
  `initialLayout`, 1×1 2D dummy bloom view, swapchain-format rebuilds, and
  resource cleanup on `Destroy`/init failure.
- **D3D12**: ring-buffered constant buffer, runtime DEFAULT-heap 3D LUT upload
  via staging buffer + `CopyTextureRegion`, menu-only RTV/viewport/heap binding,
  `fgDedup` COM leak fix, `ImGui NumFramesInFlight = kSlots`, and
  `OnPreResize` GPU wait/teardown.
- **D3D11**: release back-buffer RTVs and `Flush()` before `ResizeBuffers`,
  save/restore GS/HS/DS and up to 16 viewports/scissors.
- **Hooks/lifecycle**: DLL notification hooking moved off the loader lock,
  explicit `QueryInterface` before extended DXGI vtable slots, atomic manual
  detours with RX trampolines, `SetColorSpace1` to distinguish 10-bit SDR from
  HDR10 PQ, clean shutdown, Vulkan capture validation.
- **Shaders**: fixed scRGB bloom decoding; 5-tap 2D cross multi-scale bloom
  across SDR/HDR; sharpen moved onto the graded `rt1`; CAS preserves HDR
  headroom; film grain moved to composite with resolution-independent
  coordinates; DoF golden angle corrected to `2.39996323` rad with
  aspect-ratio-corrected bokeh.
- **LUT/settings/UI**: `.cube` DOMAIN_MIN/MAX resampling, C-locale `charconv`
  parsing/formatting, shared `shaders::FillCB`, LUT generation snapshots, CJK
  font null-sentinel OOB fix, debounced INI writes, clamped DoF/vignette,
  runtime OptiScaler language switching, zero-overhead passthrough.

### Frame generation

OptiScaler FG creates a secondary swap chain with its own DIRECT queue. The
filter tracks queues per swap chain, follows the active output swap chain with a
time window (500 ms FG-active / 1500 ms primary-stale), and never submits on the
FG queue. This fixes the Wuthering Waves `0x887A002B` device removal and allows
FG to start/stop/recreate without locking the filter onto a dead swap chain.

### License compliance

The v1.1.3 distribution includes full third-party license texts in `LICENSES/`:

- Dear ImGui (MIT), MinHook (BSD-2-Clause), Microsoft DirectX-Headers (MIT),
  Khronos Vulkan-Headers (Apache-2.0/MIT), OptiScaler Plugin SDK header (MIT).
- **No GPL OptiScaler application code** is included; only the MIT-licensed
  Plugin SDK header.
- **No OpenRR-ASI, ReShade or FidelityFX CAS code** is included. Those projects
  are design references only; the CJK font workflow, effect ordering and CAS
  shader are independent CameraFilters implementations.
- TheAutomatic's PR #1 is included under the project's MIT license; copyright
  remains with the contributor.

The ASI was rebuilt after adding source attribution comments; behavior is
unchanged.

### Verification

- **10/10 offline tests pass**.
- **Wuthering Waves**: XeFG on, 120 s stable with `D3D12 filter stable after 300
  frames`, no device removal.
- **Neverness To Everness**: tab registered, D3D12 pipeline ready, 300 stable
  frames.
- **Arknights Endfield**: plugin loads and registers the tab; launch through the
  official Hypergryph launcher (direct `Endfield.exe` shows the game's own
  "startup failed" message).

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
the plugin writes `[Menu] UseHQFont=true` and a `TTFFontPath` to a system font,
then restart. Until then the tab falls back to English.

### Credits

- **TheAutomatic / OpenRR-ASI** — CJK font workflow and the v1.1.3
  review/hardening PR #1.
- **ReShade / crosire** — effect ordering, `.cube` LUT, preset UX.
- **OptiScaler** — host + MIT plugin SDK header.
- **AMD FidelityFX CAS**, **Krzysztof Narkowicz** (ACES fit), Dear ImGui,
  MinHook, DirectX-Headers, Vulkan-Headers.

See `CREDITS.md` and `THIRD_PARTY_NOTICES.md`.

### SHA-256

```
CameraFilters.asi               1D836CC02FEAAE13CB9A865C7C0AA1961100BB84FAD3BC9A4B88DC6048D81577
CameraFilters-v1.1.3-win64.zip  4173EE8F5F41E73A485876EF0BFF5D6643B4B85DBB49331C382A9CFAFE3B237F
```

See `README.md` for build, tests and troubleshooting.
