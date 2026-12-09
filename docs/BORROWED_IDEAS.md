# What other filter/HDR projects do well

This is a local design note, not a release document. It records what was
reviewed on 2026-12-08 and which ideas are worth borrowing. Nothing here is
committed to a public version.

## Projects reviewed

| Project | What it is | Useful ideas | Problems to avoid |
| --- | --- | --- | --- |
| `OptiScene.cpp` | Earlier multi-API scene ASI (D3D11/D3D12/Vulkan) with depth capture | Depth SRV captured from `OMSetRenderTargets`; depth-based sky mask, fog and wet-surface darkening; procedural sky, weather (rain/snow/fog/storm/lightning), ambient lighting; one fused shader for all scene effects | D3D11 path creates a full-res texture and RTV per frame; 7x7 (49-tap) bloom; 5-octave FBM and 3-layer snow loops; several redundant samples of the same pixel |
| `ReShadeFX.cpp` | Earlier D3D11 post-processing ASI | Same sky/weather/lighting feature set in one pass; compact preset model; simple exposure/ambient controls | Same 49-tap bloom and FBM cost; no HDR/PQ path; D3D11 only |
| `HDRShadersFunctions.fxh` (ReShade HDR shader library) | Color-space-aware HDR helpers used by ReShade packs | Explicit SDR / scRGB / BT.2020-PQ handling; PQ constants and encode/decode; AP1 gamut expansion for HDR; luminance-preserving compression; SpecialK/HDR Den-inspired display mapping | Shader-library style: many uniforms and branches; not a drop-in renderer |
| `QuantV_Post.fx` | ReShade post pack | Single-pass CAS + grading; depth-based sky detection (depth == 0 plus neighbours); Kelvin white balance; per-channel desaturation; color mood; weather/time-of-day LUT atlas | Heavy single shader when every option is enabled; LUT assets are large |

## What CameraFilters already does better

- One ASI, D3D11/D3D12/Vulkan renderers, precompiled DXBC/SPIR-V, no runtime
  compile in the shipped path.
- Merged final pass, half-res separable bloom, ring-buffered constant buffers,
  no per-frame pipeline/descriptor creation, FG-aware swap-chain selection.
- HDR10 PQ / scRGB / SDR-in-HDR, RenoDRT, AutoHDR, LUT, HUD mask and a real
  preset system. The projects above do not have this combination.

## Borrowable ideas, ranked

### 1. Depth buffer capture (highest feature value, medium risk)

`OptiScene` captures the game depth SRV from the `OMSetRenderTargets` hook and
passes it to the post shader. That unlocks effects that are currently faked:

- real depth-of-field instead of the screen-space circle approximation;
- depth-aware fog and wet-surface darkening;
- a much more reliable sky mask (depth == far plane) than the luminance /
  saturation heuristic;
- optional contact shadows or outline effects later.

Suggested implementation order: D3D11 first (simple SRV from the DSV), then
D3D12 (resource-state tracking + descriptor heap), then Vulkan (image view).
Keep a null/dummy depth SRV so every existing pipeline still works when depth
capture is unavailable. Do not copy OptiScene's per-frame texture creation.

### 2. HDR gamut expansion (low risk, small cost)

`HDRShadersFunctions.fxh` expands SDR primaries toward AP1 based on luminance
and chroma. CameraFilters currently only *compresses* out-of-gamut colours
(`GamutMapLinear`) and converts BT.709 -> BT.2020. An optional
`HdrGamutExpand` slider could:

- keep the current neutral look at 0;
- add controlled saturation in highlights for HDR output;
- cost one 3x3 matrix plus a lerp, only when non-zero.

This fits the existing final pass and does not add a render target.

### 3. Kelvin white balance (low risk, UX win)

`QuantV_Post.fx` exposes color temperature in Kelvin (1500-15000 K) instead of
an abstract `-1..1` slider. CameraFilters can keep the current value in the INI
and show a Kelvin control that maps to the same RGB gains. No shader change is
needed beyond the existing precomputed `tempGainR/G/B`.

### 4. Weather/time-of-day LUT selection (low risk, asset work)

`QuantV` ships day/night/sunset LUT variants for each weather type. CameraFilters
already has a 3D LUT path, so this is mostly a UX/asset feature: name LUTs by
scene/time and pick one automatically from a preset, with the current manual LUT
as an override. No extra pass.

### 5. Procedural sky / weather presets (medium cost, optional only)

The sky/rain/snow/fog/storm ideas are attractive as a separate "Scene" tab, but
they add per-pixel noise/FBM work. If implemented, keep them:

- off by default;
- fused into the final pass (no extra render targets);
- limited to 1-2 octaves of noise and a small fixed tap count, unlike the
  49-tap bloom and 5-octave FBM in the reference projects;
- depth-masked when depth capture is available.

This is a creative feature, not a frame-rate optimisation.

### 6. Cheap single-pass bloom (not recommended)

The reference projects use a 7x7 bright-pass/bloom inside the main shader. That
is 49 taps at full resolution. CameraFilters' half-res separable Gaussian is
already cheaper and better quality. Do not replace it.

## Things not to copy

- Per-frame `CreateTexture2D` / `CreateRenderTargetView` (OptiScene D3D11).
- Full-resolution 49-tap bloom or multi-octave FBM in the final pass.
- Sampling the same pixel three times for luma/saturation (OptiScene sky mask).
- Synchronous readback on the present thread. CameraFilters' histogram already
  maps a staging texture on the D3D11 path; if histogram use grows, move it to
  a fence-delayed copy instead of blocking Present.

## Suggested next step

Depth capture is the only idea that unlocks a new class of effects rather than
another colour control. It should be a separate, opt-in feature with a dummy
fallback, and it should not be mixed into a performance-only release.
