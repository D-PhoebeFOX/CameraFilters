# CameraFilters 4.1.0 - performance, stability and rendering work

This release is a response to the Codex static review of the renderer. It also
keeps every feature from 4.0.x (look presets in Quick Start, CAS, HDR/colour/
bloom controls, the depth master switch that is off by default, and the
RenoDRT hue gating from 4.0.1).

**Measurement disclaimer:** all numbers below are analytical or come from the
offline tests / shader binary sizes. No in-game GPU frame-time capture was run
on the build machine; `GpuTiming=1` plus the new Performance monitor panel now
expose the real per-stage GPU time and CPU submit time on D3D11 and D3D12.

## 1. What changed, by priority

### P0 - GPU synchronisation and histogram bandwidth

- **DX12 blocking readback removed / kept non-blocking.** Histogram copies are
  polled with `fence_->GetCompletedValue() >= histFenceValue_` and mapped only
  after completion. The per-slot fence wait that remains is the ordinary
  4-frames-in-flight ring throttle, not a readback wait.
- **Vulkan readback poll is non-blocking** (`vkWaitForFences(..., 0)` with the
  slot fence). The luma pass is submitted on the same queue before present.
- **No more full-frame histogram copies (D3D11 / D3D12 / Vulkan).** A tiny
  pixel shader (`kPsLuma` / `luma.frag`) renders a **64x64 R32F** luminance
  image on the GPU: it samples the same 64x64 integer grid the CPU sampler used,
  decodes PQ / scRGB / sRGB into paper-white-relative linear luminance and
  writes `R32F`. Only **16 KiB** is copied to a readback buffer and binned on
  the CPU (4096 samples, microseconds). Previously 4K RGBA8 copied 31.64 MiB
  per sample and 4K FP16 copied 63.28 MiB - this is about **2000x less
  readback traffic** and removes the large staging allocation.

| Path | Readback per sample |
|---|---:|
| Before (4K RGBA8) | 31.64 MiB |
| Before (4K FP16) | 63.28 MiB |
| 4.1.0, all backends | 16 KiB (64x64 R32F) |

### P1 - full-screen copies, VRAM, pipeline rebuilds, exposure timing

- **DX12 single-pass full-frame copy:** the extra full-screen composite/blit is
  already gone (merged path renders once into a swap-chain-format target and
  does one same-format `CopyResource`). Direct rendering into the back buffer
  while sampling it is not legal in D3D12, and the OptiScaler plugin API
  exposes no upscaler output texture, so that one copy remains the documented
  compatibility fallback. **D3D11 has no added copy on the merged path** (it
  copies the source once because the back buffer is not an SRV); Vulkan has no
  separate copy.
- **Bloom is allocated on demand and released after idling.** D3D12/D3D11 keep
  bloom targets out of the pipeline rebuild key; they are created the first
  time bloom is actually drawn and released after ~8 s unused once the fence
  shows no in-flight frame used them. Toggling bloom no longer destroys the
  pipeline or waits for the GPU (changing the bloom *resolution* still waits
  once, since descriptors change).
- **DX12 pipeline rebuild scope split.** Device-level objects (root signature,
  heaps, command slots, fence, constant buffer, dummy textures) and two render
  sets - merged (`rt1A` in swap-chain format, 5 variant PSOs) and two-pass
  (`rt1B` FP16/format, bloom PSOs, composite PSO) - are kept side by side.
  `EnsurePipeline` only rebuilds on format / size / FP16-setting / shader
  reload, not on effect toggles.
- **Format support queries cached** (FP16 and R11G11B10, checked once per
  device).
- **Time-based auto exposure.** Sampling is scheduled by wall-clock time:
  ~6.7 Hz for eye adaptation, 4 Hz for the histogram panel, independent of
  frame rate or frame generation. Adaptation uses a real `dt` with separate
  time constants (dark adaptation 0.80 s, bright adaptation 0.25 s).
- **Vulkan auto exposure** now shares the same GPU luma path, time schedule and
  `SubmitAutoExposure`/`AutoExposureGain` code as D3D11/D3D12.

### P2 - frame generation and small cleanups

- **Frame-generation strategy `FgMode`**: 0 Auto (legacy `FilterFgOutput` rule),
  1 Before FG (filter real/primary frames only, generated frames inherit the
  look), 2 After FG (filter the FG output chain when active). Legacy
  `FilterFgOutput=1` migrates to After.
- **Dedup heuristic hardened**: D3D12 and D3D11 both skip a repeat present of
  the same back buffer on the same swap chain within 1.5 ms; D3D11 previously
  had no duplicate check.
- **Limitation:** OptiScaler's plugin API does not expose generated-frame ids,
  so the dedup cannot use a true frame id; `FgMode=Before FG` is the reliable
  way to avoid paying the filter per generated frame.

## 2. Architecture items from the review

### Lightweight shader variants (`LightweightShaders=1`, default on)

The final pass is compiled into specialised single-pass variants from the same
HLSL source by folding the feature flag word to a compile-time mask
(`CFX_FLAG_MASK`). The compiler removes every unused feature block. Measured
embedded DXBC sizes on ps_5_0 (ps_4_0 in parentheses):

| Variant | Used for | Size |
|---|---|---:|
| Full | anything, or two-pass | 184,144 B (180,952 B) |
| Color Fast | grade + vignette/grain, no LUT/detail/tone curve | 76,708 B (74,456 B) |
| Color LUT | Color + user or baked 3D LUT | 90,800 B (88,164 B) |
| Detail | Color + CAS/sharpen/clarity/deband | 80,824 B (78,364 B) |
| HDR | Color + RenoDRT/AutoHDR (and baked grade LUT) | 89,216 B (86,708 B) |

That is a 50-58% smaller shader body for the common paths and proportionally
less register pressure. Selection is automatic (`SelectShaderVariant`); the
two-pass path and anything outside a variant's mask fall back to Full. Vulkan
currently uses the Full GLSL shader.

### Internal baked static-grade LUT (`InternalLutMode`, opt-in: 0 off, 1 = 33^3, 2 = 65^3)

When enabled and eligible (SDR input only; no external `.cube` LUT active; no
auto exposure; at least one static grade control active), the renderer bakes
exposure, white balance/Kelvin, tint, brightness, contrast, saturation or
vibrance, gamma, Lift/Gamma/Gain, levels, midtone contrast and hue shift into
an internal 3D LUT and uploads it through the existing LUT texture slot.
`GradeWork` samples it with tetrahedral interpolation (`FLAG_BAKED_GRADE`)
instead of running the per-pixel pow/color math. Tone curves, HDR boost, gamut
mapping and RenoDRT stay in the shader. Default is Off so existing looks are
bit-for-bit unchanged unless the user opts in; the 33^3 table rebuilds in a
few milliseconds when a slider changes.

### Bloom resolution and compact targets

- `BloomDownscale` = 2 (half, default), 4 (quarter) or 8 (eighth). At 4K the
  bloom working set drops from 1920x1080 to 960x540 or 480x270.
- `BloomCompact=1` (default) uses **R11G11B10_FLOAT** bloom targets on D3D11
  and D3D12 when the device supports them as render targets/sampled textures
  (half the size/bandwidth of RGBA16F; bloom needs no alpha or negatives).
  Falls back to the internal format automatically. Vulkan keeps the internal
  format.

### Zero-loss bypass

- `NeedsFilter` is evaluated on the effective settings (quality tier + GPU
  budget applied) once per frame.
- **Histogram-only** mode: when only luminance statistics are needed (e.g.
  neutral look with the histogram visible), the renderers skip all filter
  passes and run only the 64x64 GPU luma pass. **Menu-only** draws just ImGui.
- Minimised windows (`IsIconic`) pause non-essential histogram sampling on
  D3D11/D3D12.
- Changing looks/presets no longer rebuilds the D3D11/D3D12 pipeline.

### GPU millisecond budget (`GpuBudgetMode`: 0 off, 1 = 0.2 ms, 2 = 0.5 ms, 3 = 1.0 ms, 4 = 2.0 ms, 5 = unlimited)

With GPU timing enabled, exceeding the budget for two consecutive samples
degrades optional effects one step at a time (1 s cooldown), and recovers one
step after a long under-budget window (70% threshold, ~2 s cooldown):

1. bloom resolution -> 1/4
2. bloom resolution -> 1/8
3. HDR local radius halved
4. clarity and deband off
5. HUD text mask replaced by the cheap edge band

The base grade, tone map and colour parameters are never changed, so the look
stays stable.

### Performance monitor panel

Shown in the standalone menu (above the hint line) and as a section in the
OptiScaler plugin tab:

- active API, resolution, filter/histogram/bypass state
- render path (merged single-pass / two-pass / histogram only / menu only)
- active shader variant, shader pass count, full-screen copies
- GPU total and per-stage times (grade, bloom, composite/copy, extra) from
  non-blocking timestamp queries (D3D11/D3D12; Vulkan shows N/A)
- CPU submit time (QPC around the present hook)
- allocated VRAM (texture targets, bloom, luma/readback, LUT)
- histogram readback mode and async flag
- frame-generation activity and mode
- GPU budget mode, current step and target

## 3. Verification

- `tools\build_vk_shaders.bat`: rebuilt all Vulkan shaders including the new
  `luma.frag` SPIR-V; succeeds.
- `tools\embed_dxbc.cpp`: embeds 22 DXBC blobs (5 final variants + luma for
  ps_4_0/ps_5_0 plus the existing passes).
- `tools\run_tests.bat`: **83/83 PASS**. New tests:
  - `tools/test_perf.cpp`: variant selection, baked LUT math/eligibility/size,
    bloom extents, zero-effect bypass, time-based sampling and dt auto
    exposure, GPU budget hysteresis and degradation, luma-grid histogram,
    performance snapshot.
  - New pixel tests: `pixels_baked-lut`, `pixels_baked-lut-65`,
    `pixels_bloom-quarter`, `pixels_bloom-eighth`, `pixels_bloom-compact`,
    `pixels_detail` (Color/Fast Detail variant), `d3d11_bloom` (D3D11 two-pass
    quarter-res compact bloom).
- Existing 75 tests (including all D3D12 pixel modes, D3D11 pixels/histogram/
  depth, histograms, host, i18n, settings BOM, shader dump) still pass.

## 4. Known limits / follow-ups

- D3D12 merged path still performs one same-format `CopyResource`; removing it
  needs an OptiScaler hook that exposes the upscaler's output texture as a
  filter input and the back buffer as the direct output. The present-hook path
  remains the compatibility fallback.
- Internal baked LUT is opt-in and SDR-only (33^3 default, 65^3 option).
- Vulkan uses the Full shader, internal-format bloom targets and has no GPU
  timestamp readback yet; histogram readback and auto exposure are aligned
  with the other backends.
- Frame-generation dedup has no real generated-frame id from the plugin API;
  use `FgMode=Before FG` for the cheapest reliable behaviour.
- On D3D11 the output histogram (UI panel only, ~4 Hz) falls back to copying
  the finished back buffer into the internal source texture before the GPU
  reduces it to 64x64, because D3D11 swap-chain back buffers cannot normally be
  bound as shader resources. Auto exposure reads the pre-filter source texture
  and never takes that path.
