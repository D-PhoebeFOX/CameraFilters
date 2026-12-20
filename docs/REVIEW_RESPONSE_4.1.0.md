# Response to the Codex performance and stability review (v4.1.0)

Review source: static audit of the renderer covering GPU sync, full-screen
copies, VRAM, pipeline rebuild scope, exposure timing, frame-generation dedup,
architecture proposals and a performance monitor panel. No in-game GPU
frame-time measurement was made on this machine; gains are analytical and
verified by the offline test suite (83/83 PASS).

| # | Priority | Review item | Status in 4.1.0 | Where |
|---|---|---|---|---|
| 1 | P0 | DX12 auto-exposure readback forces GPU wait | Fixed (non-blocking fence poll; timestamp readback also polled on slot reuse) | `src/d3d12_renderer.cpp` |
| 2 | P0 | Vulkan histogram sync wait | Fixed (non-blocking `vkWaitForFences(..., 0)`; luma copy uses the same slot fence) | `src/vulkan_renderer.cpp` |
| 3 | P0 | 64x64 stats copy the whole frame | Fixed: GPU 64x64 R32F luma shader on D3D11/D3D12/Vulkan; 16 KiB async readback instead of 31-63 MiB | `shaders_hlsl.cpp` (`kPsLuma`), `shaders/vk/luma.frag`, all renderers, `luminance_readback.cpp` |
| 4 | P1 | DX12 single-pass still has a full-screen copy | Partial by design: extra composite pass removed (merged renders once); one same-format `CopyResource` remains because D3D12 forbids sampling the bound back buffer and the OptiScaler plugin API exposes no upscaler output texture. D3D11 merged adds no copy; Vulkan none | `src/d3d12_renderer.cpp` |
| 5 | P1 | Bloom allocates even when off | Fixed: lazy allocation, kept while in use, released after ~8 s idle once the fence confirms no frame used it (D3D12/D3D11). Vulkan allocates only on first bloom use and keeps targets until resize | `EnsureBloomTargets` / `ReleaseBloomIfIdle` (D3D12), `EnsureBloomTextures` / `ReleaseBloom` (D3D11), `CreateTargets` (Vulkan) |
| 6 | P1 | DX12 pipeline rebuilt for feature toggles | Fixed: device-level objects shared; merged and two-pass render sets pre-built; `EnsurePipeline` only rebuilds on format/size/FP16 setting/shader reload. Bloom toggles no longer rebuild or wait; bloom resolution change waits once | `src/d3d12_renderer.cpp` |
| 7 | P1 | Auto exposure bound to frame count | Fixed: time-based sampling (150 ms eye adaptation, 250 ms histogram) and `dt`-based adaptation with separate dark/bright time constants | `src/auto_exposure.cpp`, all renderers, `Filter::AutoExposureAdvance` |
| 8 | P1 | Vulkan auto exposure incomplete | Fixed: shares the GPU luma path, time schedule, `SubmitAutoExposure` and dt smoothing with D3D11/D3D12 | `src/vulkan_renderer.cpp` |
| 9 | P2 | Frame-generation dedup unreliable | Improved: `FgMode` Auto / Before FG / After FG, legacy `FilterFgOutput=1` migrates to After, same-chain + 1.5 ms dedup on D3D12 **and** D3D11. Real generated-frame ids are not available in the vendored OptiScaler plugin API | `src/hooks.cpp`, `src/d3d12_renderer.cpp`, `src/d3d11_renderer.cpp`, `src/menu.cpp` |
| 10 | P2 | DX12 repeats format support queries | Fixed: FP16 and R11G11B10 support cached once per device | `src/d3d12_renderer.cpp` |
| A1 | Arch | Lightweight shader variants | Done: Color Fast / Color LUT / Detail / HDR / Full via compile-time flag masks; 50-58% smaller DXBC; automatic selection with Full fallback (D3D11/D3D12) | `src/shaders_hlsl.cpp` (`CFX_FLAG_MASK`, `SelectShaderVariant`), renderers, `tools/embed_dxbc.cpp` |
| A2 | Arch | Bake static grade into 3D LUT | Done (opt-in): `InternalLutMode` 33^3 or 65^3; exact CPU replica of the static grade chain; tetrahedral sample in `GradeWork` (HLSL + Vulkan GLSL). SDR only, disabled with external LUT or auto exposure | `src/lut.cpp`, `shaders_hlsl.cpp`, `shaders/vk/final.frag` |
| A3 | Arch | Quarter-resolution bloom, compact bloom format | Done: `BloomDownscale` 1/2, 1/4, 1/8; `BloomCompact` R11G11B10 targets on D3D11/D3D12 when supported; Vulkan supports 1/4 and 1/8 | `ComputeBloomExtent`, D3D11/D3D12/Vulkan renderers |
| A4 | Arch | True zero-cost bypass | Done: effective-settings `NeedsFilter`; histogram-only path runs only the luma pass; menu-only path draws only UI; minimised window pauses sampling (D3D11/D3D12); preset/look changes do not rebuild the pipeline | renderers, `src/shaders_hlsl.cpp` |
| A5 | Arch | GPU millisecond budget mode | Done: `GpuBudgetMode` 0.2/0.5/1.0/2.0 ms / unlimited; stepwise degradation (bloom 1/4 -> 1/8 -> HDR local radius -> clarity/deband -> HUD text mask) with hysteresis; base grade untouched | `src/auto_exposure.cpp`, `ApplyGpuBudget`, `src/menu.cpp`, `src/opti_menu.cpp` |
| M1 | Panel | Performance monitor | Done in standalone menu and OptiScaler tab: API, resolution, render path, variant, passes, copies, GPU total + per-stage, CPU submit, VRAM, histogram readback, frame generation, GPU budget | `src/perf_stats.*`, `src/menu.cpp`, `src/opti_menu.cpp`, renderers |
| R1 | Release | Version / note / checklist / tests | Done: version 4.1.0, CHANGELOG, RELEASE_NOTES, example INI, docs, 83 tests | repository |

## Notes on items that are intentionally bounded

- **DX12 merged CopyResource**: cannot be eliminated inside the present hook
  alone. The hook captures the game's done back buffer; writing filtered pixels
  back into the same resource while sampling it is invalid. This needs an
  integration point from OptiScaler that yields the upscaled frame as a
  separate texture. The current fallback is a same-format copy (no format
  conversion, no extra shader pass).
- **OptiScaler frame-generation frame ids**: the vendored `optiscaler_plugin.h`
  has no frame-id / generated-frame flag. `FgMode=After FG` filters every
  final output frame; `Before FG` filters real frames once.
- **Vulkan**: luma reduction, time-based exposure, bloom resolution, baked
  LUT, histogram-only bypass and monitor stats are implemented; lightweight
  variants, R11G11B10 bloom targets and GPU timestamp queries remain
  D3D11/D3D12 features (panel shows N/A for Vulkan GPU timing).
- **Baked grade LUT** defaults to Off to keep existing looks exact; select
  `InternalLutMode=1` (33^3) or `2` (65^3) in the LUT section / Other section
  to enable.

## New / changed INI keys

| Key | Default | Meaning |
|---|---|---|
| `BloomDownscale` | 2 | 2 = half, 4 = quarter, 8 = eighth bloom working resolution |
| `BloomCompact` | 1 | Use R11G11B10_FLOAT bloom targets when supported |
| `InternalLutMode` | 0 | 0 off, 1 bake 33^3 static-grade LUT, 2 bake 65^3 |
| `FgMode` | 0 | 0 Auto (legacy `FilterFgOutput`), 1 Before FG, 2 After FG |
| `GpuBudgetMode` | 0 | 0 off, 1 0.2 ms, 2 0.5 ms, 3 1.0 ms, 4 2.0 ms, 5 unlimited |
| `LightweightShaders` | 1 | Use specialized single-pass shader variants (D3D11/D3D12) |
