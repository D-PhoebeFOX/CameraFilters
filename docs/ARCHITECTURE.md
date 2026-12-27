# Architecture

CameraFilters runs entirely inside the game process. It never opens a second
window when OptiScaler is present: OptiScaler owns the menu window, input, fonts
and HDR state, and the plugin only registers a tab and draws through the
OptiScaler widget API.

```
game Present / QueuePresent
        |
        v
  swap-chain hook (D3D11 / D3D12 / Vulkan)
        |
        v
  Copy/transition source -> SRV
        |
        +--> [full-res]  Final pass: decode -> deband -> LGG/Levels ->
        |                grade -> tone curve -> encode -> sharpen ->
        |                DoF -> LUT -> vignette -> grain -> rt1
        |
        +--> [half-res] Brightpass (threshold) -> blurH -> blurV -> bloom
        |
        +--> [full-res]  Composite: CAS -> clarity -> HDR local tone ->
                         bloom -> tone map -> encode -> back buffer
```

## Pass budget

| Pass | Resolution | Reads | Writes | Work |
| --- | --- | --- | --- | --- |
| Final / grade | full | swap chain (SRV) | `rt1` | decode PQ/sRGB/scRGB, optional deband (4 taps), LGG/Levels, color grade, highlights/shadows/midtone/hue, tone curve, encode, optional sharpen (4 taps), optional DoF (12 taps, graded once), LUT (1 or 8 taps), vignette, grain, optional debug view |
| Brightpass | 1/2 | `rt1` | `bloom0` | decode + luma threshold + re-encode (no second grade) |
| Blur H | 1/2 | `bloom0` | `bloom1` | 9-tap separable Gaussian |
| Blur V | 1/2 | `bloom1` | `bloom0` | 9-tap separable Gaussian |
| Composite | full | `rt1`, `bloom0` | back buffer | optional CAS (4 taps), clarity (4 taps), HDR local tone (4 taps), bloom (5 taps), sharpen (4 taps), grain, tone map, encode |

- **Neutral bypass**: when every setting is neutral, `shaders::NeedsFilter()`
  returns false and the renderers return before acquiring a back buffer or
  building pipelines — **zero extra GPU passes**. `ForceFilter=1` overrides it
  for tests/debugging.
- **Merged path** (no bloom / HDR local tone): **1 full-resolution pass** that
  also tone maps, encodes and applies the LUT. D3D11 writes the back buffer
  directly; D3D12 copies same-format `rt1` to the back buffer. AutoHDR can fuse
  only when all preceding grading/spatial operations are neutral; Vulkan keeps
  its tested two-pass path.
- **Two-pass fallback** (bloom / HDR local tone, and Vulkan AutoHDR): 2
  full-resolution passes, plus 3 half-resolution passes when bloom is on.
- **AutoHDR luma reuse:** on FP16 D3D11/D3D12 intermediates, the final grade pass
  stores its post-grade luminance in alpha. The composite uses that scalar for
  its four neighbor taps instead of decoding four RGB samples from PQ again.
  Swap-chain-format and Vulkan paths retain the normal RGB decode.
- **D3D11:** one extra full-resolution `CopyResource`, because flip-model back
  buffers are usually not created with `D3D11_BIND_SHADER_RESOURCE`.
- **D3D12 / Vulkan:** the swap-chain image is transitioned to an SRV and sampled
  directly, so no source copy is needed.
- **UI/HUD mask:** when active, the final pass computes one 13-tap `thin` value
  (9 taps in half-rate mode). The grade/LUT use `thin` only; the composite uses
  only the cheap edge band, so the mask is not recomputed across both passes.

## Backend notes

### D3D11
- Captures the immediate context at the first `Present`.
- Saves and restores every pipeline state it touches (shaders, CBs, SRVs,
  samplers, RTVs, viewport, scissor, blend, depth-stencil, topology, input
  layout) so the game's next draw is unaffected.
- Uses a full-resolution source copy because the back buffer is not guaranteed
  to be SRV-bindable.

### D3D12
- Captures the exact command queue used by the swap chain from
  `CreateSwapChainForHwnd` / `CreateSwapChainForHwnd1` and verifies that the
  queue and swap chain share the same `ID3D12Device`.
- Uses `GetCurrentBackBufferIndex()` and one RTV/SRV pair per buffer.
- Records all passes into one command list, signals its own fence and submits on
  the captured queue. It never reuses another plugin's queue.
- Resources are normalized back to the expected state at the end of the frame,
  so the next `Present` starts from a known layout.
- Queues are tracked **per swap chain**. OptiScaler's frame generation creates
  a secondary swap chain with its own DIRECT queue; the renderer submits on the
  queue that belongs to the swap chain it filters, never mixing the FG queue and
  the game queue (which removes the device).
- The filter follows the **active output swap chain**: primary until a secondary
  (FG) output starts presenting, then that output. Filtering both would apply the
  grade twice.

### Vulkan
- Hooks `vkQueuePresentKHR` and rebuilds the swap chain on
  `VK_ERROR_OUT_OF_DATE_KHR` / `VK_SUBOPTIMAL_KHR`.
- Uses explicit image-layout transitions for the swap-chain image, `rt1`,
  `bloom0` and `bloom1`.
- Precompiled SPIR-V objects are linked into the ASI, so the plugin does not
  need a shader compiler at runtime.

## v1.1.3 hardening (PR #1 by TheAutomatic)

- **Vulkan**: 3-slot fence/UBO ring with per-slot submission state, spec-correct
  `initialLayout`, 1×1 2D dummy bloom view, swapchain-format rebuilds, cleanup on
  `Destroy`/init failure.
- **D3D12**: ring-buffered CB (`kSlots`; 336-byte struct, 512-byte aligned
  slices), runtime DEFAULT-heap 3D LUT upload via
  staging + `CopyTextureRegion`, menu-only RTV/viewport/heap binding, `fgDedup`
  COM leak fix, `ImGui NumFramesInFlight = kSlots`, `OnPreResize` GPU wait.
- **D3D11**: release back-buffer RTVs and `Flush()` before `ResizeBuffers`, save
  and restore GS/HS/DS plus up to 16 viewports/scissors.
- **Hooks**: DLL notification work off the loader lock, explicit
  `QueryInterface` for extended DXGI vtable slots, atomic manual detours with RX
  trampolines, `SetColorSpace1` (10-bit SDR vs HDR10 PQ), clean `hooks::Shutdown`.
- **Shaders**: scRGB bloom decode, 5-tap multi-scale bloom, sharpen on graded
  `rt1`, CAS HDR headroom, composite grain, corrected DoF golden angle/bokeh.
- **LUT/UI**: `.cube` DOMAIN_MIN/MAX, C-locale parsing, CJK font sentinel OOB
  fix, debounced INI writes, runtime language switching.

## Profiling and workflow

- **GPU timing** (D3D11/D3D12): timestamp queries around the filter passes; the
  readback is mapped one frame later, so it never stalls the GPU. The last total
  time is shown in **Other**.
- **Compare**: holding **F10** makes the renderers treat the filter as disabled,
  so the game frame passes through unchanged. The status line shows `Comparing`.
- **Custom preset**: the 14 color/sharpen/vignette/grain/highlight/shadow/
  midtone/hue values are stored as `Custom*` keys; the **Custom** combo entry
  loads them.
- **Debug views**: `FLAG_HUD_DEBUG` + `debugView` select the HUD mask (red =
  text/icon, green = spatial, blue = edge), false-colour log luminance, or a
  container-encoded banding ramp. `FLAG_HUD_HALF` samples the same mask on a
  2x texel grid.
- **RenoDX-inspired extras**: `ToneCurve` indexes 4–7 are RenoDRT / DICE /
  Frostbite / Neutral and 8 is RenoDRT Full (luminance highlights/shadows/
  contrast/flare + Hermite peak rolloff + OkLab dechroma/saturation/hue
  correction). `FLAG_GRADE_EXT` gates highlights/shadows/midtone contrast/hue;
  `FLAG_LUT_TETRA` uses 8-corner tetrahedral interpolation; `FLAG_GRAIN_FILM`
  uses density-weighted coloured grain; `FLAG_RENODRT` skips the second display
  tone map because RenoDRT already produced display-relative output. Neutral
  values leave the previous pixel path unchanged.
- **FP16 intermediates**: `InternalFp16=1` creates the graded/bloom targets as
  R16G16B16A16_FLOAT (D3D11 typeless resource + typed FLOAT views). D3D12 uses
  the composite pass as a format-converting blit in merged mode; Vulkan uses a
  separate offscreen render pass format. `InternalFp16=0` restores the old
  swap-chain-format targets.
- **Global presets**: `src/preset_store.cpp` stores named user presets in
  `%LOCALAPPDATA%\CameraFilters\presets.ini`; `[Games] <exe>.Preset` selects one
  per game. Built-in presets stay in `presets.h`.
- **Display management**: `src/display_info.cpp` reads IDXGIOutput6
  (`MaxLuminance`, `MaxFullFrameLuminance`, colour space) and DisplayConfig
  (advanced colour / HDR state, SDR white level). The UI can toggle Windows HDR
  and copy the SDR white into the paper-white slider.
- **Shader tools**: `src/shader_tools.cpp` dumps the embedded HLSL and watches
  `CameraFilters_shaders/hlsl`; D3D11/D3D12 rebuild their pipelines when the
  generation counter changes. Vulkan keeps precompiled SPIR-V.
- **D3D11/D3D12 shader cache**: `src/shaders_dxbc.h` embeds precompiled DXBC
  for `vs/ps_4_0` and `vs/ps_5_0` (generated by `tools/embed_dxbc.cpp`).
  `src/shader_cache.cpp` uses the embedded blob, then
  `%LOCALAPPDATA%\CameraFilters\shadercache`, and only calls `D3DCompile` for a
  real HLSL override. This removes the ~1.36 s first-preset compile hitch.
- **Injection safety**: the ASI has no load-time dependency on `d3d12.dll`,
  `dxgi.dll` or `d3dcompiler_47.dll`. `src/dynimports.cpp` resolves
  `D3D12SerializeRootSignature`, `CreateDXGIFactory1` and `D3DCompile` on first
  use (`-Wl,--wrap=...` under MinGW, `/DELAYLOAD` under MSVC). Early injection
  from OptiScaler's `DllMain` therefore cannot fail with
  `ERROR_DLL_INIT_FAILED` (0x45A) when the game's local graphics proxy is not
  ready yet. `tools/test_dynimports.cpp` covers this without linking those DLLs.
- **Upscaler status**: module probes for DLSS / Streamline / FSR / XeSS and the
  secondary-FG-swap-chain state are exposed in the Other section.
- **Tone-curve preview**: `src/curve_preview.h` mirrors the creative curve modes
  on the CPU; the standalone menu uses ImGui `PlotLines` and the OptiScaler tab
  uses a compact ASCII sparkline. No shader pass or readback is needed.
- **HDR histogram**: `src/histogram.cpp` + `src/luminance_readback.cpp`. The
  renderers copy the final frame to a staging/readback resource about once per
  second, sample a 64x64 grid, convert PQ/scRGB/sRGB to paper-white-relative
  luminance and submit 64 log2 bins. D3D11 maps a STAGING texture; D3D12 uses a
  READBACK buffer after the slot fence; Vulkan copies the swapchain image to a
  host-visible buffer and waits on the slot fence. `HdrHistogram=0` disables it.
- **RenoDRT branches**: `renoDrtToneMap` selects Hermite / Daniele / Neutwo;
  `renoDrtHueMethod` selects OkLab / ICtCp. The ICtCp path uses Dolby BT.709 ->
  LMS matrices, PQ-encoded LMS and the standard IPT matrix.

## Safety

| Guard | Behaviour |
| --- | --- |
| Crash guard | `FilterGuard=1` is armed before the first filtered frame and cleared after 60 stable frames. A session that died while filtering starts with filters off. |
| Frame-generation dedup | A repeat `Present` of the same back buffer within 1 ms is skipped. |
| Duplicate copy detection | A named mutex makes the first ASI copy own the hooks/tab; extra copies stay inert. |
| Bounded install wait | The OptiScaler entry point waits at most a few ms for the worker to start, never the old 10 s. |
| Queue/device isolation | D3D12 refuses to submit on a queue that belongs to a different device. |
| Resize handling | `ResizeBuffers` and `ResizeBuffers1` are hooked; targets and descriptors are rebuilt. |
| Exception boundary | The OptiScaler tab draw callback is wrapped in `try/catch`; a widget error cannot take down the game. |

## UI and localization

The tab is drawn through OptiScaler's C widget API (`Section`, `SliderFloat`,
`Combo`, `InputText`, ...). Strings come from `src/i18n.cpp`:

- `Tr(Key)` for the original table.
- `Tr3(en, zh, ja)` for labels added later.
- `Language` = Auto / English / Chinese / Japanese.
- `SetCjkAvailable()` is set per UI: the standalone overlay knows whether its
  own ImGui atlas has CJK glyphs; the OptiScaler tab knows whether
  `OptiScaler.ini` points at an existing TTF.

Next to **Enable filters**, a one-line status shows whether the filter is
actually running (`Running`), off, waiting for the swapchain / first filtered
frame, or has a failed pipeline. Renderers call `filter::NotifyFilteredFrame()`
when a frame was filtered and `filter::NotifyPipelineFailed()` when their
pipeline cannot be created.

OptiScaler has no plugin font API, so the tab cannot inject a font. The
`Configure CJK Font in OptiScaler.ini` button writes:

```ini
[Menu]
UseHQFont=true
TTFFontPath=C:\Windows\Fonts\msyh.ttc   ; or Yu Gothic / Meiryo / SimHei
```

and asks for a restart. Until then the tab stays English, so it never draws
missing-glyph boxes. A 2-second guard restores the path if OptiScaler resets it
to `auto` while saving its config.

## Game HDR (v5.0.0)

- src/json_lite.* - minimal JSON parser/writer used by profile files.
- src/profile.* - profile package schema (settings, shader rules, resource
  upgrade rules), JSON conversion, validation, discovery, glob/module game
  detection and settings.json persistence.
- src/game_hdr.* - HDR work modes (Auto/Universal/Game/Native), conflict
  scanning, native-HDR protection, output-PQ policy, settings-only fallback
  mapping and diagnostics. Called from FillCB, the three renderers, main.cpp
  and both menus.
- src/game_hdr_d3d12.* - DX12 runtime: root-signature CBV mapping, PS hash
  matched replacement PSOs, per-draw GameHdrParams root-CBV override/restore,
  SRV/UAV/RTV view remap hooks, upload ring and per-frame stats.
- src/resource_upgrade.* - pure resource upgrade rule engine plus the
  upgraded-resource registry used by depth_capture.cpp creation hooks and the
  DX12 view hooks.
- profiles/ - bundled RenoDX-derived profile packages + import report;
  	ools/renodx_importer.py regenerates them; details in
  docs/GAME_HDR_5.0.0.md.
