# RenoDX feature port status

> **Update (v5.0.0, Game HDR):** the per-game shader replacement and resource
> upgrade gaps listed below are now addressed for **verified DX12 profiles** by
> the Game HDR system: RenoDX-derived profile packages under `profiles/Profiles/`,
> a DX12 shader replacement/resource upgrade runtime, the RenoDX Importer and
> the Game HDR panel. Unverified profiles, D3D11 and Vulkan still use the
> generic present-pass controls (settings-only fallback). Full design, status
> and limits: `docs/GAME_HDR_5.0.0.md`; attribution: `THIRD_PARTY/RenoDX/`.
> Everything below this banner is the original v4.x port status and remains
> accurate for the generic post-process path.

Local status for the RenoDX/WuWa Enhancer controls shown in the reference
screenshot. CameraFilters is a generic present-hook post-process, not a
per-game UE shader replacement framework, so the port is split into
"implemented" and "not portable without game-specific hooks".

## Implemented or already equivalent

| RenoDX control | CameraFilters implementation |
| --- | --- |
| Tone mapper (RenoDRT etc.) | `ToneCurve` 0..8 (ACES, Reinhard, Filmic, RenoDRT, DICE, Frostbite, Neutral, RenoDRT Full) |
| Peak brightness | `HdrPeakNits` |
| Game brightness | `HdrPaperWhite` (paper white in nits) |
| Gamma correction | `Gamma` |
| Expansion | `HdrBoost` for SDR -> HDR10 PQ |
| Tone-mapping strength | `CurveStrength`; now actually blends the RenoDRT/OkLab branch instead of being ignored there |
| Game tonemapper / scene grading | `ToneCurve` plus the existing colour controls; LUT path for a game look |
| LUT brightness | New `LutBrightness` (0..2, default 1) |
| LUT strength | `LutStrength` |
| Bloom | `BloomEnable` / `BloomThreshold` / `BloomIntensity` / `MultiScaleBloom` |
| Film grain | `GrainAmount` / `GrainFilm` |
| Cinematic lens | `ChromaAmount`, `LensDistortion`, `HdrSun`, `Anamorphic`, `Halation` (screen-space) |
| HDR gamut expansion | `GamutExpand` (AP1 chroma expansion in linear output) |
| Style presets | New `Original` / `Enhanced` / `HDR style` / `Cinematic` / `Anime` / `Performance` buttons |
| Reset all | `ResetToDefaults` |
| Language | Existing Auto/English/Simplified Chinese/Japanese/Traditional Chinese |

The tone-mapping, LUT, bloom and grain controls live in their existing
sections; the new style buttons are in the preset section.

## Not portable as a generic post-process

These RenoDX features replace or patch the game's own shaders/resources. A
present-hook filter only sees the final composited image, so it cannot reproduce
them without per-game reverse engineering.

| RenoDX control | Why it cannot be a generic pass | What it would require |
| --- | --- | --- |
| HDR sun | The sun is an engine light/shader with values above 1.0; a post pass cannot recover the original light direction or intensity | Patch the game's sun/sky material shader (per title) |
| Lumen lighting enhancement | Lumen is a UE5 global-illumination pipeline, not a screen-space effect | Inject into Lumen shaders / scene buffers for a specific UE build |
| Ambient occlusion (AO) | Needs depth + normals; a colour-only pass cannot compute correct AO | Depth/normal capture plus an SSAO/GTAO pass |
| GT-VBGI indirect light | Engine-specific voxel/ray GI shader | Per-game shader replacement |
| Material lighting model | Material shaders define the BRDF before the final image exists | Per-game material shader patch |
| Ray-traced shadows | Engine ray-tracing pipeline and acceleration structures | Engine-level hook, not a post filter |
| Swap-chain compatibility mode | OptiScaler swap-chain management | OptiScaler setting, not CameraFilters |
| Force borderless / disable exclusive fullscreen | Window/swap-chain policy | A separate window/DXGI hook; risky in a render filter |
| Dump LUT shaders | RenoDX dumps its own injected shader permutations | We already dump our HLSL via `ShaderDump`; there is no game LUT shader to dump |
| DLSS FG + RR / early load | OptiScaler/Streamline frame generation and ray reconstruction | Already owned by OptiScaler; duplicating it would conflict |

## Suggested direction

The useful generic additions are the ones that only need the final image:
tone mapping, grading, LUT, bloom, grain, HUD protection and style presets.
Those are now covered, and depth capture (see `BORROWED_IDEAS.md`) is also in
place. For game-level HDR, v5.0.0 adds the Game HDR profile system described at
the top of this file; the remaining work is converting and validating individual
game shaders, not a generic present-pass feature.

None of this changes the fact that the earlier NTE frame-time rise was in the
game's source frame, not in the filter's full-screen pass.
