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
| Final / grade | full | swap chain (SRV) | `rt1` | decode PQ/sRGB/scRGB, optional deband (8 taps), LGG/Levels, color grade, tone curve, encode, optional sharpen (4 taps), optional DoF (24 taps, graded once), LUT (1 tap), vignette, grain |
| Brightpass | 1/2 | `rt1` | `bloom0` | decode + luma threshold + re-encode (no second grade) |
| Blur H | 1/2 | `bloom0` | `bloom1` | 9-tap separable Gaussian |
| Blur V | 1/2 | `bloom1` | `bloom0` | 9-tap separable Gaussian |
| Composite | full | `rt1`, `bloom0` | back buffer | optional CAS (4 taps), clarity (4 taps), HDR local tone (4 taps), bloom (5 taps), sharpen (4 taps), grain, tone map, encode |

- **Merged path** (no bloom / AutoHDR / HDR local tone): **1 full-resolution
  pass** that also tone maps, encodes and applies the LUT, plus one full-res copy
  (`rt1` → back buffer) on D3D12/Vulkan. D3D11 writes the back buffer directly.
  Vulkan uses this path too; its composite pass becomes a blit.
- **Two-pass fallback** (bloom / AutoHDR / HDR local tone): 2 full-resolution
  passes, plus 3 half-resolution passes when bloom is on.
- **D3D11:** one extra full-resolution `CopyResource`, because flip-model back
  buffers are usually not created with `D3D11_BIND_SHADER_RESOURCE`.
- **D3D12 / Vulkan:** the swap-chain image is transitioned to an SRV and sampled
  directly, so no source copy is needed.
- **UI/HUD mask:** when active, both full-resolution passes compute one 13-tap
  `thin` value (9 taps in half-rate mode). The grade/LUT use `thin` only, while sharpen/clarity/bloom/
  grain/vignette/DoF use `max(thin, edge band)`, so the edge band never leaves
  an ungraded frame around the picture.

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
- **D3D12**: ring-buffered CB (`kSlots`), runtime DEFAULT-heap 3D LUT upload via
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
- **Custom preset**: the 10 color/sharpen/vignette/grain values are stored as
  `Custom*` keys; the **Custom** combo entry loads them.
- **HUD mask debug**: `FLAG_HUD_DEBUG` outputs red = text/icon mask, green =
  spatial mask, blue = edge band. `FLAG_HUD_HALF` samples the same 13-tap pattern
  on a 2x texel grid.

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
