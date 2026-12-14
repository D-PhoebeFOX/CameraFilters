# CameraFilters 4.0.0 — response to The Automatic's 3.1.2 review

This document maps every item in `CameraFilters-3.1.2-review.md` to what changed.
Branch: `release/4.0.0`. Base: `main` @ 8aa25da merged into the 3.1.2 work.
All offline tests: `tools\run_tests.bat` → **75/75 PASS** (Windows MinGW build).

## Blocking items

### 1. Depth work happened even with the master switch off
- `depth::DepthEffectsEnabled()` now also requires `DepthEnable` (or the Depth
  debug view), and is consulted by the hooks and by both renderers.
- The D3D12 renderer only calls `GetD3D12`, creates an SRV, transitions state or
  binds anything when a depth consumer exists (`DepthFog`/`DepthSkyTint`/
  `DepthDof` with the master switch on, or `DebugView=Depth`). Otherwise it binds
  a legal 1x1 dummy and performs zero depth operations. D3D11 does the same.
- Filling the CB also zeroes the depth block when the switch is off, and the
  `Depth` debug view is treated as a consumer.
- Unknown state is never guessed: depth targets are only used when their state
  was observed from a real resource-creation call and kept consistent by
  subsequent explicit full-subresource transitions. `DENY_SHADER_RESOURCE`
  targets and resources from another device are rejected. The state is read
  again every frame instead of being latched on first selection.
- `CreateDSV` candidates are keyed by resource, so repeated views for one depth
  texture do not accumulate references. Unknown-size early candidates are
  re-resolved when the output size becomes known.
- Tests: `d3d11_depth_off`, `d3d12_depth_off` (switch off = pixel untouched),
  `d3d11/d3d12_depth_deny_srv` (no SRV bind flag = no effect), plus the metre
  fog tests below.

### 2. D3D12 pipeline rebuild wiped the current back-buffer descriptors
- Back-buffer descriptors are now tied to an explicit SRV-heap generation.
  `EnsurePipeline` bumps the generation when it recreates the heaps; `OnPresent`
  restores its cache reference (the old cache was released by `DestroyAll`) and
  rewrites the RTV/SRV when the generation does not match. `newBb` is no longer
  used to decide whether views exist.
- Tests: the D3D12 pixel suite rotates the swap chain across many presents and
  the FP16-off / bloom modes force pipeline recreation (`pixels_fp16-off`,
  bloom modes, `d3d12_host`).

### 3. Four in-flight frames shared one depth descriptor
- Each command slot now owns `depthRes_[slot]`, `depthInfo_[slot]`,
  `depthState_[slot]` and its own SRV (`kSrvDepthFirst + slot`). The descriptor
  is only rewritten after that slot's fence has completed (the existing slot
  wait), so the GPU cannot read a descriptor that was just overwritten. Heap
  rebuilds recreate all four depth views.
- Tests: `d3d12_depth_fog*` exercise the slot ring; the depth debug/deny tests
  cover the fallback path.

### 4. DXGI colour-space method guessed from a vtable index
- The `GetColorSpace1` vtable guess was removed. Only `SetColorSpace1` observed
  through the hook is trusted as the game's declaration; otherwise the space is
  unknown and the output container is chosen conservatively (SDR unless the user
  selects HDR10/AutoHDR or `HdrContainer` overrides it).
- The hook now compares the **actual** swap-chain space (`g_swapChainColorSpaces`)
  and marks the dirty flag only when that changes, so a game re-declaring the
  same space no longer churns or misses a change.
- `RestoreGameSwapChainsColorSpace` walks only chains that CameraFilters actually
  changed (`g_pluginChangedColorSpaces`), a set cleaned by the swap-chain
  sentinel and by successful restores. It no longer iterates a raw-pointer map of
  unrelated chains. `ColorSpaceMatches` also consumes the dirty flag.
- Tests: `opti_host_*` host tests, `settings_bom`, and the repeated
  present/restore paths in the pixel hosts.

### 5. Depth values were clamped with the old 0..1 ranges
- New shared `src/depth_settings.h` is used by the INI loader and by tests, so
  the clamp can no longer drift: fog 0..500 / 0.1..2000 m, near 0.001..10 m,
  far 0..100000 m, focus/range 0.05..100000 m, blur 0..16 px.
- `DebugView` accepts 0..3 (the Depth view is no longer reset to 0).
- Saving writes `DepthEnable`, `DepthNear`, `DepthFar` and `DepthUnitsMetric`,
  so a reset/restart cannot resurrect stale values.
- Tests: `depth-metre-clamp`, `depth-old-units-detected`,
  `depth-migration-defaults`; the fog pixel tests now assert 10 m (no fog),
  72.5 m (half ramp), 80 m and 120 m (full) with `near/depth` linearization, on
  both D3D11 and D3D12.

### 6. Two-pass path applied lens/DoF/fog/glow/dither twice
- In `kPsFinal`, geometry/chroma/depth-DoF/depth-fog/glow/halation/dither are
  applied only in the merged single-pass path. The first pass of the two-pass
  path now builds a clean graded source for bloom; the composite owns those
  effects exactly once. Bloom/glow ordering is explicit: glow is added after the
  tone-mapped composite, bloom before it, dither only at final output.
- Tests: existing `pixels_bloom`, `pixels_dof`, `pixels_cinematic-sun` plus the
  new `pixels_gray`/`pixels_advanced` reference values remain green.

### 7. Auto exposure mixed input and output
- `histogram` now has separate input and output channels
  (`PercentileLog2Input` vs `PercentileLog2`). `luminance_readback::SubmitTexture`
  and `SubmitLuma` take an `exposureInput` flag.
- D3D12 samples the **input** copy at the start of the frame (before the filter)
  and the **output** copy after the final pass, only every 60th frame, and never
  waits: the readback is checked on a later present against the slot fence and
  skipped if not ready. The PQ/scRGB/sRGB flags and paper white are captured at
  copy time instead of being re-derived at map time.
- D3D11 uses the existing event query, alternates input/output copies when both
  are enabled, and no longer maps synchronously when the query is missing.
- Vulkan polls the slot fence with timeout 0, samples the input image before the
  passes for exposure, and the output image after them for the histogram UI.
- Only auto exposure consumes the input median; the histogram UI consumes the
  output median.
- Tests: `histogram-independent-channels`, `auto-exposure-*`, `d3d11_histogram`,
  `d3d12_histogram`, `d3d12_histogram_hdr`.

## Secondary items

- **Swap-chain lifetime**: the cached `IDXGISwapChain3*` was removed; the
  current back-buffer index is queried per present and released immediately, so a
  destroyed swap chain is no longer kept alive by the renderer.
- **Depth candidate pinned to an old scene**: candidates are now keyed by
  resource, scored with a resolution-scale term that prefers the current render
  size, and only a genuinely newer candidate replaces the active one. Stale
  entries are pruned with their state records.
- **Adaptive tier above the user ceiling**: the returned tier is clamped to the
  requested tier on every path (including cooldown), resets to the request when
  GPU timing is unsupported/disabled or the sample is stale, and no longer keeps
  an old tier after timing is turned off.
- **Quality tier vs internal format**: `shaders::EffectiveSettings()` resolves
  the additive quality tier and adaptive tier once per frame; D3D11, D3D12 and
  Vulkan use that same snapshot for resource selection (`internalFp16`, bloom
  allocation) and for `FillCB` (`alreadyEffective=true`).
- **Kelvin-only bypass**: `NeedsFilter` now treats `ColorTempK > 0` as a grade
  and `FillCB` computes the final white balance before deciding HUD consumers.
- **RenoDRT hue correction**: `hueCorrection > 0.001` is treated as active
  (1.0 is a real operation, not a no-op), so "full correction" is applied.
- **Vulkan controls**: unsupported options (depth, chroma/lens/sun/anamorphic/
  halation/dither/gamut expansion, Depth debug view) are masked out in
  `VulkanSettings()` before `NeedsFilter`/`FillCB`, and `LutBrightness` is now
  consumed by the GLSL LUT path. No control can silently trigger an unused
  effect.

## Performance items

- Removed the duplicate glow/chroma/DoF work in two-pass (item 6).
- Depth: no candidate scan, no SRV creation, no barriers, no COM traffic when
  no consumer is active; candidate map bounded to 8 entries and state map to 64.
- LUT strength 0 bypasses the LUT flag, HUD consumers and sampling; FP16 support
  is cached per device (D3D11/D3D12).
- D3D12/Vulkan histogram readback is non-blocking (fence poll, skip if busy);
  D3D11 was already asynchronous and now never maps synchronously.
- Bloom Gaussian uses bilinear weight pairing (5→3 taps per axis at radius 1);
  tetrahedral LUT samples only the four vertices of the active tetrahedron.
- Half-resolution bloom targets are allocated only when bloom is actually in the
  effective plan (D3D11/D3D12/Vulkan), with legal dummy bindings otherwise.
- Depth and Vulkan state changes are only performed on real consumers.

## Verification

- `build_mingw.bat` succeeds; `tools\build_vk_shaders.bat` rebuilds the GLSL.
- `tools\run_tests.bat`: **75/75 PASS**, including the new depth-state,
  depth-unit, Kelvin, LUT-zero, adaptive-tier, histogram-channel, and
  deny-SRV tests.
- The D3D12 depth tests use `D32_FLOAT_S8X24` at a below-output resolution
  (80x80 depth for a 64x64 output), matching NTE/UE5.
- Not verified here: real GPU driver behaviour under the debug layer, HDR
  displays, frame generation, and Vulkan on real hardware. Those need the
  in-game pass; the code now fails closed instead of guessing when state is not
  observable.
