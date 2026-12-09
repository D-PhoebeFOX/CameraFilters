# Performance notes

CameraFilters is designed as a low-overhead final-frame pass: everything is
compiled into one ASI, all pipelines and textures are created on init/resize,
and the menu only writes `CameraFilters.ini` when a control is released.

These numbers are **structural** (passes, taps, bytes, shader sizes) plus the
reference ms estimates from the README. They are not a substitute for a GPU
capture on your hardware.

## Pipeline cost

| Case | Full-res passes | Half-res passes | Full-res copies |
| --- | ---: | ---: | ---: |
| Every effect neutral and Tone curve = Off | **0 (bypass)** | 0 | 0 |
| Grade / sharpen / DoF / LUT / AutoHDR (no bloom/local tone) | **1 (merged)** | 0 | 1 copy on D3D12, 0 on D3D11 |
| Bloom / HDR local tone | 2 (final + composite) | 0–3 | 1 copy on D3D12, 0 on D3D11 |
| HDR10 / scRGB | 1 or 2 | 0–3 | same |

The merged path fuses decode, deband, sharpen/CAS, clarity, DoF, LGG/Levels,
grading, tone curve, HDR tone map, encode, vignette and grain into one full-res
pass; D3D12 then copies same-format `rt1` to the back buffer instead of shading a
second full-screen composite. D3D11 writes directly to the back buffer. D3D11
and D3D12 also fuse AutoHDR's local estimate into that final pass only when the
other grading/spatial operations are neutral, so both pipeline shapes use the
same luminance domain. Bloom still needs its graded source and remains a
two-full-res-pass path; Vulkan keeps the validated two-pass AutoHDR path. LUTs
are applied by the final shader and do not force another pass.

## Texture taps per pixel

| Effect | Taps | Notes |
| --- | ---: | --- |
| Base color | 1 | always |
| Deband | 4 | axis cross; only when enabled |
| Unsharp mask | 4 | cross |
| CAS | 4 | cross; merged: final, fallback: composite |
| Clarity | 4 | cross; merged: final, fallback: composite |
| DoF | 12 | 6 golden-angle pairs + centre; graded once |
| LUT | 1 or 8 | 3D texture; 8-corner tetrahedral only when selected |
| AutoHDR local estimate (D3D11/D3D12 merged) | 5 | source-linear cross, integrated in final pass |
| AutoHDR composite neighbors (FP16 intermediate) | 4 scalar alpha taps | avoids four neighboring RGB PQ decodes |
| Bloom brightpass | 1 | half-res |
| Bloom blur H/V | 9 + 9 | half-res separable Gaussian |
| Bloom composite | 5 taps / 1 decode | encoded taps blended, PQ decoded once |
| HDR local tone | 5 | axis cross; only on PQ + `HdrLocal > 0` |
| HUD mask | 13 (9 half-rate) | 8 inner axis + 4 outer axis + centre, **final pass only** |

Merged path worst case (deband + CAS + clarity + DoF + HUD + tetrahedral LUT):
roughly 46 texture reads per output pixel in one full-res pass. The two-pass fallback (bloom /
AutoHDR / HDR local) is roughly 68 reads spread over both passes. The HUD mask is
built once in the final pass; the composite reuses only the cheap edge band (no
taps), and grain moved into the final pass. With `HudProtectEnable` off the 13
taps are skipped entirely.

## VRAM

The filter allocates one full-resolution intermediate (`rt1`) and two
half-resolution bloom ping-pong targets. D3D11 also keeps a full-resolution
source copy. The calculation below uses the swap-chain format size (4 bytes for
`R10G10B10A2_UNORM`, 8 bytes for `R16G16B16A16_FLOAT`).

| Resolution | D3D12 / Vulkan, 4 B | D3D12 / Vulkan, 8 B | D3D11, 4 B | D3D11, 8 B |
| --- | ---: | ---: | ---: | ---: |
| 1920×1080 | 12.4 MB | 24.9 MB | 16.6 MB | 33.2 MB |
| 2560×1440 | 22.1 MB | 44.2 MB | 36.9 MB | 73.7 MB |
| 3840×2160 | 49.8 MB | 99.5 MB | 82.9 MB | 132.7 MB |

With `InternalFp16=1` (default), `rt1` and the bloom targets are
R16G16B16A16_FLOAT, so use the 8-byte columns; set it to 0 to return to the
swap-chain format (4-byte columns for HDR10). No extra depth buffer, history
buffer or temporal accumulation is allocated.

## Distribution size

The published v3.0.2 `CameraFilters.asi` is **3,125,760 bytes** (~2.98 MiB).
The current local review build with the early-injection, HDR and AutoHDR
single-pass fixes is **3,198,976 bytes**. Both statically link the C++ runtime, MinHook, ImGui and the
precompiled SPIR-V, so there are no extra DLLs beyond the system libraries.
The review build additionally has no load-time d3d12/dxgi/d3dcompiler imports:
`src/dynimports.cpp` resolves them on first use.

## Shader footprint (Vulkan SPIR-V)

| Shader | Bytes |
| --- | ---: |
| `final.frag.spv` | 104,628 |
| `bright.frag.spv` | 11,192 |
| `composite.frag.spv` | 30,064 |
| `blurh.frag.spv` | 6,376 |
| `blurv.frag.spv` | 6,376 |
| `vs.vert.spv` | 1,296 |
| **Total** | **159,536** |

## v1.1.1 optimizations (carried into v1.1.2)

1. **DoF grades once, not 24 times.** The old shader called the full color
   grade on every one of the 24 taps, then averaged. The new shader averages the
   raw taps and calls the shared `GradeRaw()` once. That removes 23 full grade
   evaluations per pixel when DoF is active (each grade includes `exp2`,
   contrast, saturation and a per-channel `pow`).
2. **Bloom brightpass no longer double-grades.** `rt1` is already graded, so the
   brightpass now decodes → thresholds → re-encodes. The Vulkan `bright.frag`
   SPIR-V shrank from 14,928 to 10,160 bytes (−31.9%).
3. **Release builds use `NDEBUG`.** ImGui assertions can no longer abort a game
   session in the shipped ASI; debug builds can still be made without it.
4. **Standalone CJK font is a replacement, not a merge.** This avoids the
   ImGui "MergeMode with an implicit reference size" assertion and keeps the
   standalone overlay stable.
5. **No per-frame allocation or pipeline creation.** The renderers reuse command
   lists, descriptor heaps, CBs and textures; only the resize path recreates
   targets.

## v1.1.3 frame-generation compatibility

OptiScaler FG presents the final frame on a secondary swap chain with its own
DIRECT queue. v1.1.3 captures the queue per swap chain and submits each filter
renderer on the queue that belongs to its swap chain. The filter follows the
active output swap chain with a time window (500 ms FG-active, 1500 ms
primary-stale), so FG can start, stop or recreate at a new address without
locking onto a dead swap chain. The FG output is filtered once (not twice) and
the FG queue is never used for the game swap chain. This eliminates the
`DXGI_ERROR_DEVICE_REMOVED` / `0x887A002B` seen in Wuthering Waves with XeFG on.

## v1.1.3 hardening (PR #1 by TheAutomatic)

- Vulkan 3-slot fence/UBO ring, per-slot submission state, spec-correct
  `initialLayout`, 2D dummy bloom view, swapchain-format rebuilds and cleanup.
- D3D12 ring-buffered CB, runtime DEFAULT-heap 3D LUT upload, menu-only
  RTV/viewport/heap binding, `fgDedup` COM leak fix, `OnPreResize` GPU wait.
- D3D11 RTV release + `Flush()` before resize, full GS/HS/DS and 16-viewport
  state restore.
- Loader-lock-safe hook installation, explicit `QueryInterface` for extended
  DXGI vtable slots, atomic manual detours.
- HDR shader fixes: scRGB bloom decode, 5-tap multi-scale bloom, sharpen on
  graded `rt1`, CAS headroom, composite grain, corrected DoF angle/bokeh.

## HDR / hot-path review (local, 2026-12-06)

- HDR output color space is restored to the game's declared color space (or
  DXGI SDR default) as soon as filtering is disabled. The no-filter hot path
  uses an atomic fast check and performs no per-frame allocation.
- AutoHDR local analysis is fused into the D3D11/D3D12 merged final pass when
  bloom and local tone mapping are off. NTE's XeFG x4 overlay remained active
  through a live filter-off toggle. Frame-rate samples varied with scene/preset
  state; `PerfLog` does not recognize this XeFG chain (`fg=0`) and D3D12
  timestamp queries were unavailable, so this is not reported as a benchmark.
- A live filter-off toggle logged `HDR output: restored game colour space=0`;
  the SDR title image returned without restarting and XeFG x4 remained active.
- Fixed HDR controls that were no-ops under RenoDRT: black point had been
  excluded from the composite by the merged flag; local mapping was skipped by
  RenoDRT; AutoHDR radius was clamped to 24 px. Pixel tests now pin these paths.

## Test matrix (local, 2026-12-06)

`tools\run_tests.bat` builds the hosts and runs all sixty-one checks:

| Test | What it proves | Result |
| --- | --- | --- |
| `tuning` | Contrast/saturation/exposure mappings + preset effective ranges | PASS |
| `d3d11_shaders` | Every pass compiles as `ps_4_0`/`vs_4_0` | PASS |
| `presets` | Global user preset save/find/delete round-trip | PASS |
| `settings_bom` | UTF-8 BOM INI is normalised and readable | PASS |
| `shader_dump` | HLSL dump + hot-reload file detection | PASS |
| `opti_host_english` | OptiPluginInit registers one tab, 3 draws, no crash | PASS |
| `opti_host_chinese` | CJK config path + localized draw callbacks | PASS |
| `i18n_traditional` | Simplified -> Traditional conversion and language selection | PASS |
| `dynimports` | On-demand d3d12/dxgi/d3dcompiler resolution works without link-time imports | PASS |
| `early_load` | `LoadLibrary(CameraFilters.asi)` succeeds with no d3d12.dll in the process | PASS |
| `pixels_gray` | D3D12 filter actually reaches the back buffer | PASS |
| `pixels_neutral` | All-neutral settings pass the original frame through untouched | PASS |
| `pixels_hdr-known-sdr` | Declared G22 10-bit container stays SDR even when HdrMode forces HDR | PASS |
| `pixels_hdr-unknown-auto` | Unknown 10-bit container on an HDR display stays SDR (NTE/NTE-like) | PASS |
| `pixels_hdr-unknown-mode1` | HDR10 PQ mode on an unknown 10-bit container falls back to SDR | PASS |
| `pixels_hdr-unknown-autohdr` | AutoHDR on an unknown 10-bit container falls back to SDR | PASS |
| `pixels_hdr-reno` | 20-nit HDR input survives HDR + RenoDRT Hermite without black-crush | PASS |
| `pixels_hdr-reno-daniele` | 20-nit HDR input survives the RenoDRT Daniele branch | PASS |
| `pixels_hdr-reno-neutwo` | 20-nit HDR input survives the RenoDRT Neutwo branch | PASS |
| `pixels_hdr-sdr-reno` | SDR-in-HDR + RenoDRT keeps the 100-nit round trip | PASS |
| `pixels_autohdr-reno` | AutoHDR + RenoDRT lifts the 20-nit input instead of crushing it | PASS |
| `pixels_dof` | DoF tap loop + single-grade path | PASS |
| `pixels_bloom` | Brightpass/blur/composite chain | PASS |
| `pixels_hud` | HUD mask protects a thin line, graders the background | PASS |
| `pixels_gamut` | BT.709 → BT.2020 SDR-in-HDR conversion | PASS |
| `pixels_grain` | Grain still varies after moving to the grade pass | PASS |
| `pixels_filmgrain` | Density-weighted coloured grain is non-uniform and stays in range | PASS |
| `pixels_lut-bi` | Identity LUT round-trips through the original trilinear path | PASS |
| `pixels_lut-tetra` | Identity LUT round-trips through tetrahedral interpolation | PASS |
| `pixels_toner` | RenoDRT Hermite shoulder maps 0.906 → ~0.876 | PASS |
| `pixels_reno-full` | RenoDRT full luminance pipeline maps 0.906 → ~0.878 | PASS |
| `pixels_reno-daniele` | Daniele RenoDRT branch renders a valid grey | PASS |
| `pixels_reno-neutwo` | Neutwo RenoDRT branch renders a valid grey | PASS |
| `pixels_reno-ictcp` | ICtCp hue branch renders a valid grey | PASS |
| `pixels_fp16-off` | Swap-chain-format fallback still matches the reference grey | PASS |
| `pixels_debug-false` | False-colour log-luminance view is wired end to end | PASS |
| `pixels_hdr` | PQ round-trip on `R10G10B10A2_UNORM` | PASS |
| `pixels_hdr-exp` | 0.5-stop exposure mapping | PASS |
| `pixels_hdr-mode1` | Forced HDR10 PQ | PASS |
| `pixels_hdr-sdr` | SDR content re-encoded into HDR | PASS |
| `pixels_hdr-paper` | Paper-white control is visible | PASS |
| `pixels_hdr-mode1-neutral` | Neutral HDR10 PQ selection still renders without ForceFilter | PASS |
| `pixels_hdr-boost` / `pixels_hdr-peak` | SDR-to-HDR boost and peak controls change PQ output | PASS |
| `pixels_hdr-reno-black` / `pixels_hdr-reno-local` | Black lift and local HDR mapping remain active with RenoDRT | PASS |
| `pixels_autohdr` | 100-nit input does not get darker | PASS |
| `pixels_autohdr-dark` | 20-nit input is lifted | PASS |
| `pixels_autohdr-radius` / `pixels_autohdr-strong` | Local radius, strength and target are effective | PASS |
| `pixels_autohdr-fused` | Neutral AutoHDR fused path preserves its PQ result | PASS |
| `pixels_filmic` | Stable filmic shoulder | PASS |
| `pixels_advanced` | Deband + CAS + clarity + vibrance + LGG + tone curve wiring | PASS |
| `d3d11_pixels` | D3D11 flip-model swap chain reaches the back buffer | PASS |
| `d3d11_histogram` | D3D11 histogram readback produces bins | PASS |
| `d3d12_histogram` | D3D12 histogram readback produces bins | PASS |
| `d3d12_histogram_hdr` | PQ HDR histogram readback produces bins | PASS |
| `d3d12_host` | Queue capture + 6 Present calls | PASS |
| `dup_host` | Duplicate-copy guard: only one tab | PASS |

## Reference ms estimates

From the README, on an RX 9070-class GPU (measure on your own system):

| Feature | 1440p | 4K |
| --- | --- | --- |
| Deband / CAS (merged) | +0.02–0.1 ms | +0.04–0.2 ms |
| LGG, Levels, ACES, Vibrance | <0.02 ms | <0.02 ms |
| Clarity | +0.03–0.1 ms | +0.06–0.2 ms |
| Multi-scale bloom | +0.05–0.15 ms | +0.1–0.3 ms |
| Everything enabled | ~+0.2–0.5 ms | ~+0.4–1.0 ms |

D3D11/D3D12 shader compilation is normally zero at runtime: the ASI embeds
precompiled DXBC for both profiles (`src/shaders_dxbc.h`, generated by
`tools/embed_dxbc.cpp`). The first preset switch creates its pipeline in about
**47 ms** on the NTE test machine instead of compiling for ~1.36 s. A disk
cache under `%LOCALAPPDATA%\CameraFilters\shadercache` catches edited HLSL
overrides; `D3DCompile` only runs for a genuine hot-reload source change.

## Local optimisation pass (2026-12-08, not released)

These changes target the common "AutoHDR + RenoDRT/grade + sharpen" preset.
They are built locally but deliberately not published or benchmarked yet.

1. **AutoHDR is fused with grading/sharpen/LUT/DoF.** The old gate required
   every other control to be neutral, so the default RenoDRT + sharpen case
   always ran `final -> FP16 intermediate -> composite`. The fused pass
   estimates local luminance from the original source (the domain AutoHDR
   targets), removes the second full-resolution draw, the PQ decode/encode
   round trip and the FP16 intermediate. `Bloom`, `HdrLocal` and a non-zero
   black point still use the two-pass path because they need the graded source.
2. **RenoDRT skips the OkLab/ICtCp round trip when chroma controls are
   neutral.** `hueCorrection == 1` used to count as "active", paying two colour
   transforms and six `pow`/cube operations per pixel for a no-op.
3. **Neutral grading is skipped entirely.** A pure HDR/AutoHDR or sharpen
   preset no longer multiplies, dots and lerps a neutral grade chain.
4. **Pure AutoHDR skips the 9-tap text mask.** When AutoHDR is the only mask
   consumer, `FLAG_HUD_EDGE_ONLY` selects the cheap screen-edge band. Any
   grade, sharpen, clarity, bloom, DoF, grain, vignette, LUT or debug view
   still requests the full text mask.

Structural result for the common preset:

| Path | Full-res draws | Full-res copies | PQ round trips | Intermediate |
| --- | ---: | ---: | ---: | --- |
| Before | 2 | 1 | 2 | FP16 (8 B/px) |
| After | 1 | 1 | 1 | swap-chain format (4 B/px for HDR10) |

The single-pass path is D3D11/D3D12. Vulkan still uses its validated two-pass
AutoHDR chain.
