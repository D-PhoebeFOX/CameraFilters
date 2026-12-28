# Camera Filters v5.2.0 RC1

**公开预览版。日常使用建议保留 5.1.1 正式版。**

- 保留 5.1.1 的稳定性修复、RedOtter 元数据、134 个可选模块与 GameHDR 数据库。默认仍为常规滤镜。白银之城、鸣潮、异环建议继续使用标准 UE 路径。
- 在 13 个 DX11 模块和其中 7 个 DX12 模块上开放实验性显示滤镜，可调曝光、对比度、饱和度、锐化和 LUT。模块名单与测试边界见包内 CameraFilters/docs/DISPLAY_52.zh.md。显示滤镜生效不代表游戏关键着色器已经命中。
- 孤岛惊魂 5 的 DX11 自动 UI 保护默认关闭，可能误保护部分场景。反馈采集会记录显示滤镜状态与近期 UI 采集情况，文件保存在本地。
- 测试使用后台模拟宿主和真实 GPU，未完成实机及帧生成验收。P5R 和 BioShock HD 模块在强制 DX12 模拟测试中异常退出，未开放新融合路径。仅在允许模组的游戏中使用。

**安装、回退与反馈**

ZIP 与 7z 解压内容相同，任选其一。7z 适合手动下载，启动器优先使用 ZIP。关闭游戏，备份旧 CameraFilters.asi 和 CameraFilters 整个目录至 plugins 外，保留游戏目录的 CameraFilters.ini。将完整压缩包解压至 OptiScaler/plugins/。ASI 为自签名，无需安装证书。下次启动试用原生 RenoDX 需主动选择并重启。异常时先关闭显示滤镜，必要时恢复常规滤镜并重启。回退时移出新目录和 ASI，恢复备份。反馈请注明游戏版本、API、HDR 和帧生成设置，复现后检查本地反馈包再分享。

## English

This public preview retains the v5.1.1 stability fixes, launcher metadata, 134 optional modules and game database. Standard filters remain the default. Experimental display grading is available for 13 DX11 modules and a subset of 7 on DX12. Far Cry 5 UI protection is opt-in and can also protect scenery. Synthetic GPU tests do not certify in-game shader matches or frame generation. P5R and BioShock HD exited abnormally in forced DX12 probes and are excluded from the new path. Use only where mods are permitted.

Choose either archive. Close the game, back up CameraFilters.asi and the CameraFilters folder outside plugins, keep CameraFilters.ini and extract everything into OptiScaler/plugins/. No certificate installation is needed. Native mode requires opt-in and restart. Restore the backup to roll back. Review locally collected diagnostics before sharing.

# Camera Filters v5.1.1

Stability, coexistence, and launcher packaging maintenance release atop v5.1.0 (same 134 optional native modules and GameHDR database):

- **Render-stack overflow protection**: moved large wide-path buffers off render/init stack frames (`shader_cache`, `logg`) and added a same-thread Win32 Fiber stack headroom guard (`src/stack_guard.h`, MIT, kernel32-only) around cold shader/PSO creation on D3D11, D3D12, Vulkan, and `D3DCompile`, preserving OS thread identity, `thread_local` TLS, and `D3D11_CREATE_DEVICE_SINGLETHREADED` invariants on tight game fibers (e.g. 192 KiB).
- **Hook coexistence hardening**: checked the `InterlockedCompareExchangePointer` result in `TryManualDetour` to prevent double-patch races and skipped non-module vtable stubs before MinHook patching.
- **D3D12 depth barrier gating**: gated `depth::GetD3D12()` on active `ResourceBarrier` detour installation so depth sampling is cleanly skipped instead of submitting stale `StateBefore` barriers when `ResourceBarrier` hooking is skipped or fails.
- **Launcher packaging contract**: added root `compat.json` (`component: "cameraFilters"`, `layoutSchema: 2`, `minLauncherVersion: "2.4.1"`) for clean 5.x companion directory management.

## Camera Filters v5.1.0

[Release and upgrade guide / 发布与升级](docs/RELEASE_51.md) · 134 optional native modules, 22 synthetic filter integrations, recent-stage diagnostics, recovery protection, grouped controls and local feedback ZIP.

## v5.0.1 Licensing and signing

- Eligible original work now uses MITNC-1.1. Anthropic and its affiliates receive no license under these terms when they meet the Excluded Party criteria. Existing MIT grants and third-party licenses remain unchanged.
- CameraFilters.asi carries an ephemeral self-signed Authenticode signature from the signing workflow introduced in `9883bd7`. Windows may report an untrusted publisher. No certificate installation is required. Verify the archive checksum before use.
- Same 134 experimental native modules as 5.0.0. No new in-game compatibility claims. Back up settings, close the game and extract into OptiScaler/plugins/.

## 5.0.0 Game HDR

Extract **CameraFilters-v5.0.0-win64.zip** into OptiScaler/plugins/. Back up settings and move any old Native82 folder outside plugins first. Standard mode remains recommended for Silver Palace, Wuthering Waves and NTE.

- 134 optional native RenoDX modules passed synthetic WARP readback. 125 expose controls. In-game compatibility is unverified. Where mods are permitted, choose “Try native RenoDX on restart” if detected. Most native modules suspend regular filters. Endfield main post-processing and Vulkan are unconfirmed.
- Collect 60 seconds of local HDR diagnostics in Camera Filters. Review the text before attaching it to a GitHub issue. Missing hooks limit diagnostics. No automatic uploads.
- For startup issues, close the game and remove CameraFilters/Native82/<game-id>/enable.flag.

[安装与恢复 / Guide](docs/GAME_HDR_5.0.0.md) · [模块清单 / Catalog](docs/GAMES_5.0.0.md)

## CameraFilters v4.1.2 (2026-12-21)

- On an HDR desktop, native HDR10 and scRGB inputs skip the stock RenoDRT curve in automatic container mode. Customized RenoDRT settings and explicit SDR-in-HDR mode remain available.
- When promoting SDR to HDR10 on DX11/DX12, the default 203-nit paper white now follows a brighter Windows SDR white level up to 500 nits, limited by the configured peak. Other paper-white values stay manual.
- The desktop HDR setting alone never marks an SDR input as PQ.

Replace CameraFilters.asi and keep CameraFilters.ini. Tested offline. Physical HDR display validation is still pending.

### 中文更新说明

- 缓解 Windows HDR 与插件 HDR 同时启用时画面偏暗的问题。自动识别容器时，原生 HDR10 和 scRGB 不再重复应用默认 RenoDRT 曲线，保留自定义曲线和显式 SDR 内容模式。
- DX11、DX12 将 SDR 转为 HDR10 时，默认 203 尼特纸白会跟随更亮的系统 SDR 白点，最高 500 尼特并受峰值限制。其他手动纸白值保持不变。
- 升级只需替换 CameraFilters.asi，保留原有配置。已进行离线测试，尚未在实体 HDR 屏幕上验证。

## CameraFilters v4.1.1 (2026-12-21)

- Zero auto exposure strength now removes residual gain immediately and allows internal LUT baking again.
- DX11, DX12 and Vulkan clear old adaptation and ignore pending exposure samples when switching auto exposure.
- Hidden HDR histograms no longer take alternating exposure samples during normal DX11/DX12 playback.
- Resetting exposure preserves the GPU budget controller's quality step.

## v4.1.0 - 2026-12-21

Performance, stability and rendering release based on the Codex static review.
Keeps every feature from 4.0.x and builds on the 4.0.0 response to The Automatic's
3.1.2 review. Full mapping: `docs/REVIEW_RESPONSE_4.1.0.md`; design notes and
limits: `docs/PERF_4.1.0.md`.

### GPU sync, readback and VRAM
- **GPU 64x64 luminance reduction on D3D11, D3D12 and Vulkan**: the histogram /
  auto-exposure sample now renders a 64x64 R32F luma target with a tiny shader
  and reads back only **16 KiB** asynchronously. Previously a full 4K frame was
  copied (31.64 MiB RGBA8 / 63.28 MiB FP16).
- D3D12 histogram poll stays non-blocking (fence value check); Vulkan uses a
  zero-timeout fence poll; new D3D12 per-stage GPU timestamps and CPU submit
  timing are collected without blocking.
- Bloom targets are allocated lazily and released after ~8 s unused (D3D12 /
  D3D11); `BloomDownscale` (1/2, 1/4, 1/8) and `BloomCompact` R11G11B10 targets
  cut bloom cost and memory further.
- D3D12 merged / two-pass render sets are built side by side, so toggling bloom
  or HDR options no longer rebuilds the pipeline or waits for the GPU to idle.
  FP16 and R11G11B10 format support are cached once per device.

### Exposure, frame generation and bypass
- Auto exposure sampling is time based (150 ms eye adaptation, 250 ms histogram
  UI) and smoothing uses real `dt` with separate dark (0.80 s) and bright
  (0.25 s) time constants; Vulkan shares the same path as D3D11/D3D12.
- `FgMode` = Auto / Before FG / After FG (legacy `FilterFgOutput=1` migrates to
  After); repeat-present dedup is same-chain, 1.5 ms and also present on D3D11.
- Zero-effect bypass: effective-settings `NeedsFilter`, histogram-only mode
  (luma pass only, no filter pass), menu-only mode (UI only), minimised-window
  sampling pause on D3D11/D3D12.

### New performance features
- **Lightweight shader variants** (Color Fast / Color LUT / Detail / HDR / Full)
  compiled from one source with a folded flag mask; 50-58% smaller DXBC for the
  common single-pass paths. Auto-selected on D3D11/D3D12 with Full fallback.
- **Internal baked static-grade 3D LUT** (`InternalLutMode` 33^3 / 65^3,
  opt-in, SDR inputs): replaces per-pixel static grade math with one tetrahedral
  LUT sample; includes HLSL and Vulkan GLSL paths.
- **GPU millisecond budget** (`GpuBudgetMode` 0.2 / 0.5 / 1.0 / 2.0 ms /
  unlimited): stepwise optional degradation with hysteresis while keeping the
  base grade.
- **Performance monitor panel** in the standalone menu and OptiScaler tab: API,
  resolution, render path, variant, passes, copies, GPU total and per-stage
  time, CPU submit time, VRAM, histogram readback mode, frame-generation state
  and GPU budget step.

### Tests
- `tools\run_tests.bat`: **83/83 PASS** (new `test_perf`, `pixels_baked-lut`,
  `pixels_baked-lut-65`, `pixels_bloom-quarter`, `pixels_bloom-eighth`,
  `pixels_bloom-compact`, `pixels_detail`, `d3d11_bloom`, plus all existing
  regression tests).

## v4.0.1 ? 2026-12-15

Frame-time regression fix + two exact shader fast paths.

### Why 4.0.0 was slower than 3.1.2
- The 4.0.0 review fix "RenoDRT hue correction 1.0 must run" made
  `hueCorrection > 0.001` a trigger for the whole OkLab/ICtCp chroma block.
  Because `ToneCurve=8` (RenoDRT) and `RenoDrtHueCorrection=1.0` are the
  defaults, **every default pixel** then ran three colour-space transforms
  (forward OkLab of the tone-mapped pixel, forward OkLab of the source, inverse
  OkLab; nine `pow`/cube-root ops per pixel, or PQ encode/decode pairs with
  ICtCp). That is the ~20 fps drop reported across games.

### Fix (mathematically exact, not an approximation)
- Hue correction only changes pixels on the **per-channel tone-map path**
  (`RenoDrtScaling != 0`). With the default luminance-preserving scaling the
  tone-mapped output is `k * input`, so OkLab `a/b` of the output are exactly
  parallel to the source; the hue lerp followed by the length restore returns
  the original chroma for any `hueCorrection` value. The shader now runs the
  chroma block only when `dechroma`, `saturation != 1`, or
  `hueCorrection > 0.001 && scaling > 0.5`. Default settings skip the block
  completely again, while "full hue correction" still works with per-channel
  RenoDRT tone mapping (D3D11, D3D12 and Vulkan GLSL).
- Regression guard: `tools/test_cinematic.cpp` checks the default is inactive,
  the per-channel path is active, and the shipped HLSL contains the gating.

### Additional optimization
- `HudThin` (9-tap HUD mask, enabled by default via HUD protection) now returns
  before sampling the four outer-ring taps when the inner luminance range is
  <= 0.05. The range smoothstep is exactly zero there, so the result is
  unchanged; smooth scene pixels (most of a frame) now cost 5 taps instead of 9.
- All 4.0.0 optimizations remain: 3-tap-per-axis bloom blur, four-corner
  tetrahedral LUT, non-blocking histogram readback, LUT-0 bypass, on-demand
  half-res bloom targets, cached FP16 support checks.

### Verification
- `tools\run_tests.bat`: **75/75 PASS** (including the new RenoDRT gating and
  HUD fast-path guards).
- `tools\build_vk_shaders.bat` + `build_mingw.bat` succeed.

## v4.0.0 – 2026-12-14

Stability, correctness and performance release built on The Automatic's review of
3.1.2. Full item-by-item mapping: `docs/REVIEW_RESPONSE_4.0.0.md`.

### Depth (experimental, still off by default)
- Master switch `DepthEnable` (default 0). With it off, no DSV candidate scan,
  no SRV, no barriers and no COM traffic; D3D11/D3D12 bind a legal dummy only.
- D3D12 depth state is never guessed: the state is recorded from the resource
  creation call and only full-subresource transitions update it; unknown-state,
  `DENY_SHADER_RESOURCE` and other-device targets are rejected. The current
  state is read every frame, not latched on first use.
- Depth DSVs are keyed by resource (no duplicate refs for repeated views) and
  re-resolved when the output size becomes known.
- `D32_FLOAT_S8X24` scene depth and below-output-resolution rendering are
  supported (NTE/UE5: 1972x1108 depth for 2560x1440 output).
- Distance units are metres and pixels everywhere: near/far, fog start/end,
  focus/range and max blur use one shared clamp (`src/depth_settings.h`); the
  INI writes `DepthEnable`, `DepthNear`, `DepthFar` and the metric marker.
- `DebugView=Depth` (3) is accepted, saved and acts as a depth consumer.
- Tests assert 10 m (no fog), 72.5 m (half ramp), 80 m and 120 m (full) on both
  D3D11 and D3D12, plus switch-off and deny-SRV no-op cases.

### D3D12 correctness
- Per-frame-slot depth SRV/resource/state, so an in-flight frame can never read a
  descriptor that was just rewritten.
- Back-buffer RTV/SRV cache is tied to an SRV-heap generation: a pipeline rebuild
  (bloom toggle, FP16 change, shader hot reload) can no longer leave the current
  back buffer without views.
- The cached `IDXGISwapChain3` strong reference was removed; the back-buffer
  index is queried per present.
- Bloom half-resolution targets are allocated only when bloom is in the effective
  plan; otherwise a legal dummy is bound.

### HDR / colour management
- Removed the guessed `GetColorSpace1` vtable slot. Only an observed
  `SetColorSpace1` is trusted as the game declaration; otherwise the output is
  chosen conservatively. A game re-declaring the same space no longer churns.
- Restore walks only the chains CameraFilters actually changed (sentinel-cleaned
  set), not arbitrary tracked pointers, and consumes the dirty flag when matched.
- Redundant `SetColorSpace1` calls are skipped when every chain already matches.
- AutoHDR's gain uses a wide screen-relative average and is capped at 1.35, which
  removes the pumping/oversaturation reported on Wuthering Waves.

### Auto exposure / histogram
- Separate input and output histogram channels. Auto exposure consumes only the
  input frame; the histogram UI consumes only the output frame.
- D3D12 and Vulkan readbacks are non-blocking: the copy is checked on a later
  present against its fence and skipped if not ready. No present-thread stall.
- D3D11 uses the existing event query for both, alternating samples when both are
  enabled, and never maps synchronously if the query is missing.
- Format flags and paper white are captured at copy time, not re-derived at map.

### Shading fixes
- Two-pass no longer applies lens distortion, chromatic aberration, depth DoF,
  depth fog, HDR sun, anamorphic, halation or dither twice. The first pass builds
  a clean graded source; the composite owns the screen-space effects once.
- RenoDRT hue correction > 0.001 now runs (1.0 is a real operation).
- Kelvin-only white balance now enables the filter instead of being bypassed.
- LUT strength 0 removes the LUT flag, HUD consumers and sampling.

### Performance
- Effective settings (additive quality + adaptive tier) are resolved once per
  frame and shared by resource planning and shader constants for D3D11/D3D12/
  Vulkan, so the internal format matches the tier that actually renders.
- Adaptive quality never exceeds the requested tier, resets when GPU timing is
  unavailable/stale, and clamps during cooldown.
- Bloom Gaussian uses bilinear weight pairing (5 to 3 taps per axis at radius 1).
- Tetrahedral LUT samples only the four vertices of the active tetrahedron.
- FP16 support is cached per device (D3D11/D3D12).
- Vulkan masks controls its shaders do not implement and now honours
  `LutBrightness`.

### Credits
- The Automatic for the full 3.1.2 review, the v1.1.3 hardening PR, the OpenRR-ASI
  CJK font workaround and years of OptiScaler plugin API documentation.
- Matheus Ferreira de Souza for the v2.2.1 review that shaped v3.0.0.
- crosire/ReShade, AMD FidelityFX and the OptiScaler contributors for the ideas
  and APIs referenced throughout.

# Changelog

## v3.1.2 — 2026-12-06

### HDR UI clarity and AutoHDR performance

- Show HDR fine controls, tone preview and histogram only in HDR10 PQ / AutoHDR
  modes; Auto/SDR keep the mode and resolved-pipeline status without misleading
  HDR tuning widgets. Hidden histogram readback is also gated off.
- Cache post-grade AutoHDR luma in the FP16 intermediate alpha channel on
  D3D11/D3D12, avoiding repeated neighboring RGB PQ decodes in the composite.
  Non-FP16/Vulkan paths keep the full decode. RGB results remain pixel-tested.
- In the neutral-grade fused AutoHDR case, skip the full HUD text mask while
  retaining the same edge-band protection.
- Added a host test for HDR fine controls being absent in SDR mode.
- Pixel suite: 61/61 PASS, three consecutive runs.

## v3.1.1 — 2026-12-06

### HDR controls and HDR hot-path refinement

- Hide HDR fine-tuning controls in Auto/SDR modes; keep the HDR mode selector
  and resolved input/output readout visible. HDR histogram sampling is also
  gated off outside HDR10 PQ / AutoHDR modes.
- Reduce AutoHDR composite ALU cost on FP16 D3D11/D3D12 intermediates by storing
  post-grade luminance in alpha once, then sampling that scalar instead of
  decoding four neighboring PQ RGB values again. Non-FP16 and Vulkan paths keep
  the prior full-precision decode path.
- In the neutral-grade fused AutoHDR path, skip the expensive text mask while
  preserving the same screen-edge guard used by the composite path.
- Pixel suite: 60/60 PASS, three consecutive runs.

## v3.1.0 — 2026-12-06

### Filter-off HDR restore, HDR controls, and D3D12/AutoHDR hot-path fix

- **Turning filters off restores the game's color space** on the primary and
  OptiScaler FG swap chains. Unfiltered frames are no longer left in PQ; the
  passthrough path only checks an atomic flag and does not allocate per frame.
- **AutoHDR is fused into the D3D11/D3D12 final pass** only when grading and
  spatial effects leave its local luminance estimate unchanged. D3D12 uses a
  same-format intermediate plus copy instead of a second full-screen composite.
  Vulkan keeps its existing two-pass path.
- **Neutral HDR10 PQ now activates filtering** even when the tone curve and all
  other effects are neutral; previously `NeedsFilter()` omitted `HdrMode=1`.
- **scRGB is identified as HDR in the menu**, not mislabeled as SDR.
- **Swap-chain color-space changes are transactional**: on a failed multi-chain
  request, already changed chains are rolled back before output encoding is
  resolved from the primary chain.
- **FP16 is retained for HDR black-point processing** when that option is on,
  even though the feature requires the two-pass composite.
- **HDR controls now work with RenoDRT**: HDR black lift and local tone mapping
  were skipped by the RenoDRT branch; `HdrLocalRadius` had been forced to at
  least 24 px; the black-point merge decision also inspected the zero-initialized
  CB instead of the setting. All are fixed and covered by pixel tests.
- **CAS is the default sharpen mode**, including missing-key INI loads and reset.
- **DXBC embedding is rebuilt by both build scripts** from the current shared HLSL,
  preventing a release ASI from shipping stale embedded shaders after a shader
  source change.
- NTE live A/B: disabling filters logged `HDR output: restored game colour
  space=0`; the SDR title image returned without restarting and XeFG x4 remained
  active. Frame-rate samples varied with scene/preset state; the plugin's
  `PerfLog` does not recognize this XeFG chain (`fg=0`) and D3D12 GPU timestamp
  timing was unavailable, so no benchmark claim is made.
- Offline suite: **59/59 PASS**. Added HDR10-neutral activation, boost, peak,
  black-point, local-map, AutoHDR strength, radius and fused-path pixel checks.

### SDR-to-HDR output, FG swap-chain colour space, and UI simplification

- **HDR10 PQ / AutoHDR now actually switch DXGI output to HDR10 PQ.** The
  D3D11/D3D12 renderer calls `SetColorSpace1` on the primary and active
  OptiScaler FG swap chains, so a PQ primary is no longer presented through an
  SDR FG swap chain. Vulkan keeps the color space selected at swap-chain
  creation; an SDR Vulkan chain cannot be upgraded in place.
- **SDR games are converted instead of being misread as PQ.** An SDR input is
  decoded as sRGB, expanded toward the display peak, and encoded to PQ. This is
  what AutoHDR was supposed to do; it now works with the SDR container too.
- **Container override removed from the UI.** Input is auto-detected; the
  advanced `HdrContainer` key remains only for a game that renders PQ without
  declaring it. Users see "Output: HDR10 PQ / SDR | Input: ...".
- **HDR boost** (`HdrBoost`, default 1.5): lifts the upper SDR range toward the
  HDR peak while keeping shadows/midtones. Inspired by the MIT RenoFX HDR
  Toolkit (paper-white/peak/HDR-boost model); the implementation is original.
- **TheAutomatic-style legal hygiene**: RenoFX MIT notice added to
  `LICENSES/MIT-RenoFX.txt`, `CREDITS.md` and `THIRD_PARTY_NOTICES.md`.

### HDR container detection: display HDR is not a PQ signal

- **Root cause**: an earlier fallback treated "10-bit swap chain + HDR display +
  unknown colour space" as HDR10 PQ. NTE (and similar titles) actually present a
  10-bit **SDR/G22** container while the Windows desktop is in HDR; the fallback
  decoded SDR as PQ and crushed the image. Changing Container override to **SDR**
  fixed it, proving the container is SDR.
- **Fix**: an unknown 10-bit container now follows DXGI's default (SDR/G22).
  A game that really renders PQ but never calls `SetColorSpace1` must set
  `HdrContainer=1` (HDR10 PQ container). `HdrMode=1/2` no longer overrides the
  container, so an SDR frame is never decoded as PQ; the pipeline line and the
  warning show the SDR fallback.
- Added `pixels_hdr-unknown-auto` and `pixels_hdr-unknown-autohdr`: both must
  produce the SDR result on a 10-bit swap chain with no declared colour space,
  even when the test display is HDR.

### HDR RenoDRT black-crush fix

- **Root cause**: `RenoDrtToneMapCurve`'s Hermite branch used a fixed target
  white of 1.0 (paper white) with `white = display peak / paper white`. On HDR
  displays where that ratio is greater than 3, the normalised target fell below
  the curve knee; the Hermite rolloff then returned **0 for every shadow**.
  HDR10 PQ / AutoHDR + RenoDRT Full therefore turned the whole dark part of the
  image black (NTE title screen, night scenes).
- **Fix**: for `white > 2.0`, put the Hermite target at the display peak and the
  shoulder at 1.5x that peak. Shadows and midtones stay identity; only highlights
  roll off. The SDR mapping is unchanged (`white <= 2.0`). The Daniele branch
  gets the same HDR peak scaling; Neutwo already preserved headroom.
- Added `pixels_hdr-reno`, `pixels_hdr-reno-daniele`, `pixels_hdr-reno-neutwo`
  and `pixels_autohdr-reno`: a 20-nit HDR input must come back near 0.357
  (HDR) / 0.379 (AutoHDR), not 0.

### Early-injection / non-D3D12 fix

- **Root cause**: `CameraFilters.asi` statically imported `d3d12.dll`,
  `dxgi.dll` and `d3dcompiler_47.dll`. OptiScaler loads ASI plugins from its
  own `DllMain`, before the game's local graphics proxy is ready; the dependency
  then failed in `DllMain` and `LoadLibrary` returned
  `ERROR_DLL_INIT_FAILED` (`0x45A`), so the plugin never ran. This is why only
  late/D3D12 injection appeared to work.
- **Fix**: `src/dynimports.cpp` resolves `D3D12SerializeRootSignature`,
  `CreateDXGIFactory1` and `D3DCompile` on first use. MinGW builds use
  `-Wl,--wrap=...`; MSVC builds use `/DELAYLOAD`. The ASI now imports only
  system DLLs at load time.
- Added `tools/test_dynimports.cpp` and `tools/test_early_load.cpp` (42nd/43rd
  offline checks): one calls the wrappers without linking the DLLs, the other
  proves `LoadLibrary(CameraFilters.asi)` succeeds in a process that has not
  loaded `d3d12.dll`. `build_mingw.bat` also rejects an import table that still
  contains d3d12/dxgi/d3dcompiler.
- Reproduced with a deliberately failing local `d3d12.dll` proxy: the old ASI
  failed with `0x45A`, the new ASI loaded normally in the same folder.
- If both a game-folder copy and an `OptiScaler\plugins` copy are present, keep
  only one; `OptiPluginInit` rejects the duplicate by design.

### HDR container fixes

- The swap-chain colour space is now authoritative when it was actually
  observed. A declared G22 10-bit container stays SDR even if **HDR10 PQ** or
  **AutoHDR** is selected; previously those modes decoded the SDR frame as PQ,
  which looked washed out or far too dark.
- Unknown 10-bit containers (late injection, wrapped swap chains, games that
  never call `SetColorSpace1`) still fall back to PQ when the display is in HDR.
  `HdrContainer=2` remains the explicit SDR override.
- The OptiScaler tab now shows the resolved pipeline and warns when an HDR mode
  falls back to SDR, so a no-op mode is visible instead of looking like a bug.
- A manual peak above the display peak is flagged in the HDR section; values
  that high can clip highlights even when the rest of the pipeline is correct.
- Logs include `known` / `displayHdr` alongside the existing `pq` flag.

### UI / defaults

- Tone curve and HDR histogram previews open on a full-tab page with a larger
  plot and a close button. OptiScaler's plugin API (v3) has no popup/window
  primitive, so a floating modal is not available to plugins.
- The default tone curve is **RenoDRT Full** (8).
- Sharpening / CAS radius minimum is now **0.5** (default remains 1.0).

### Tests

- 51/51 offline checks pass. The `hdr-known-sdr`, `hdr-unknown-auto`,
  `hdr-unknown-mode1` and `hdr-unknown-autohdr` pixel tests cover the
  SDR→HDR10 PQ upgrade, while `hdr-reno`, `hdr-reno-daniele`,
  `hdr-reno-neutwo`, `hdr-sdr-reno` and `autohdr-reno` guard every RenoDRT
  HDR/SDR-in-HDR tone-map branch against shadow crush. The `dynimports` and
  `early_load` tests verify early injection without graphics DLL imports.

## v3.0.2 — 2026-12-05

Performance follow-up: the first preset switch no longer compiles the full
D3D11/D3D12 shader on the render thread. The v3.0.0/v3.0.1 review work and
**TheAutomatic**'s upstream commit
[`9ede8d0`](https://github.com/TheAutomatic/CameraFilters/commit/9ede8d089221dc5ce1f753fbcb48a6dc307e6c53)
(PR #2, MIT) remain credited.

### Root cause

Selecting the first non-neutral preset called `D3DCompile` for the full
RenoDRT/ICtCp shader inside `OnPresent`. On NTE D3D12 this took **~1.36 s**,
which looked like a sudden FPS drop right after changing presets. The filter
itself was not the problem: once the pipeline was ready, steady-state FPS was
the same as neutral within measurement noise (~175 vs ~183 on the test GPU).

### Fix

- **Embedded DXBC blobs**: `src/shaders_dxbc.h` now contains precompiled
  DXBC for the D3D11 (`vs_4_0`/`ps_4_0`) and D3D12 (`vs_5_0`/`ps_5_0`) shaders,
  generated by `tools/embed_dxbc.cpp`.
- `shader_cache::Compile()` uses the embedded blob first, then a disk cache
  (`%LOCALAPPDATA%\CameraFilters\shadercache`), and only calls `D3DCompile`
  for a real hot-reload override. The first preset switch now creates the
  pipeline in **~47 ms** instead of ~1.36 s.
- Pipeline init time and embedded/cache hits are logged, so regressions are
  visible in `CameraFilters.log`.
- **Narrower tab plots**: the 20x6 grid now fits the OptiScaler tab width. The
  48-column 3.0.1 plot wrapped into a vertical zigzag because ImGui wrapped each
  long text row; the standalone menu still uses the full ImGui plots.
- **Frame generation cost**: the default is now to filter the **real/primary**
  swap chain only. Previously the active-output logic could pick the FG
  swap chain and run the full filter on every generated frame (2-4x the work
  with XeFG x4), which looked like a large FPS drop when a preset was active.
  `FilterFgOutput=1` restores the old behaviour for FG setups that bypass the
  primary filter.
- Disk cache also avoids recompiling edited HLSL overrides on later runs.
- All previous 3.0.1 fixes remain: visible tone-curve/histogram, Traditional
  Chinese, restored Natural/Realistic presets, removed banding ramp, gated
  histogram readback, half-rate HUD default.

### Tests

- **41/41 offline checks pass**, three consecutive runs.
- NTE D3D12: cold start with no shader cache `pipeline init took 47 ms`,
  `shader embedded hit`, `single-pass (merged)`, steady ~175 FPS with Warm;
  neutral bypass ~183 FPS.

## v3.0.1 — 2026-12-05

Follow-up to 3.0.0: UI/visibility fixes, Traditional Chinese, the restored
Natural/Realistic presets, and performance work. The v3.0.0 review fixes are
still based on **TheAutomatic**'s upstream commit
[`9ede8d0`](https://github.com/TheAutomatic/CameraFilters/commit/9ede8d089221dc5ce1f753fbcb48a6dc307e6c53)
(PR #2), merged under the MIT license.

### Fixes

- **Tone-curve preview and histogram are visible again**: the OptiScaler tab now
  draws a multi-row 48x8 ASCII curve and a 32x6 histogram instead of a single
  cramped line; the standalone menu keeps its ImGui plots.
- **Histogram no longer costs gameplay FPS**: readback is gated to while the
  standalone menu / OptiScaler tab is visible, and refreshed every 60 frames
  instead of every 60. A neutral configuration stays a true zero-cost bypass
  when the menu is closed.
- **LUT defaults now follow the RenoDX-style path**: tetrahedral interpolation
  and display-linear sampling are selected by default and labelled
  `(RenoDX)`. The UI warns to use Container for HDR LUTs that need headroom
  above paper white.
- **Natural and Realistic presets restored**: the old gentle Natural
  (vivid/crisp) and Realistic (slightly desaturated/clean) looks are back,
  adapted to the current eased slider ranges.
- **Traditional Chinese**: added as a separate language next to Simplified
  Chinese. Auto detects zh-TW / zh-HK / zh-MO; the Traditional UI is generated
  from the Simplified table with `LCMapStringEx` and uses Microsoft JhengHei /
  MingLiU fonts.
- **Banding-ramp debug view removed**: it replaced the whole frame and could
  lock users out. Debug views are now Off / HUD mask / False colour; stale
  `DebugView=3` values reset to 0 on load.
- **Performance**: half-rate HUD mask is now the default (9 taps instead of 13),
  and a hidden `PerfLog=1` diagnostic logs present-hook FPS + GPU filter time
  every ~2 seconds. Neutral bypass and active-preset cost were measured on the
  NTE D3D12 build.

### Tests

- **41/41 offline checks pass**, including the new Simplified/Traditional
  conversion test, all LUT/FP16/HDR/RenoDRT pixel tests, histogram readback and
  the neutral passthrough.

## v3.0.0 — 2026-12-05

3.0.0 rolls up the 2.3/2.4 look and HDR work and fixes the full independent
code review in [issue #1](https://github.com/TheAutomatic/CameraFilters/issues/1)
by **Matheus Ferreira de Souza ([@MatheusFerreiraS](https://github.com/MatheusFerreiraS))**.
Thank you for the detailed review and reproduction notes.

Several of the review fixes are based on TheAutomatic's upstream commit
[`9ede8d0`](https://github.com/TheAutomatic/CameraFilters/commit/9ede8d089221dc5ce1f753fbcb48a6dc307e6c53)
("SWF(bug): fix verified v2.2.1 review findings from issue #1 (#2)"). That work
was merged and extended here under the project's MIT license. Thank you,
**TheAutomatic**.

### Review fixes (issue #1)

- **ImGui thread safety**: the window thread now uses
  `ImGui_ImplWin32_WndProcHandlerEx`, an input mutex around `NewFrame`, and
  atomics for capture state, so it never swaps the process-wide context while
  the render thread draws.
- **Vulkan bloom orientation**: the fullscreen vertex shader uses Vulkan NDC Y,
  so bloom no longer lands upside down.
- **D3D12 menu on the merged path**: the standalone menu always re-binds the
  back-buffer RTV/viewport/scissor before drawing.
- **Unload safety**: the ASI pins itself once hooks are installed; hooked DLLs
  are pinned so probing/`FreeLibrary` cannot leave stale MinHook entries.
- **D3D11 swap chains**: always use `GetBuffer(0)`, release the back-buffer RTV
  after each frame, and restore shader class instances + pixel UAVs.
- **Vulkan correctness**: only touch the presented swap chain, bypass on a
  queue-family mismatch, submit uploads on the present queue, use one
  render-finished semaphore per image, raise the ImGui image count to the slot
  count, update swap-chain state only after success, and clear `oldSwapchain`
  on retry.
- **D3D12 resources**: 16 back-buffer slots, a recycled ImGui SRV free list,
  queue `AddRef`/release, removed-device detection, and a swap-chain sentinel
  that destroys the renderer when the game releases it.
- **HDR correctness**: gamut mapping is no longer a no-op, negative scRGB
  components stay intact, the LUT is PQ-shaped on scRGB, and an unknown
  10-bit color space falls back to G22 SDR. `HdrContainer` (Auto / HDR10 PQ /
  SDR) is the explicit override when `SetColorSpace1` was missed.
- **Hooking**: serialized vtable installers, loader notification registered
  before the module scan, direct Vulkan export hooks (`vkCreateDevice`,
  `vkGetDeviceQueue(2)`, `vkCreateSwapchainKHR`, `vkQueuePresentKHR`,
  `vkDestroyDevice`), a bootstrap swap chain for late injection, and device
  teardown when the game destroys its `VkDevice`.
- **Settings / LUT**: LUT paths and colors save on deactivation, new INIs are
  UTF-16LE with a BOM, UTF-8-BOM INIs are migrated to UTF-16, `.bak` is
  refreshed every launch, LUTs are capped at 65³ with `bad_alloc` protection,
  UTF-8 BOM/long lines/relative paths/invalid domains are handled.
- **Build**: CMake enables C for MinHook, the downloader fails on a hash
  mismatch, and CI actions are SHA-pinned with `contents: read` and license
  files in the artifact.
- **Smaller fixes**: focus-gated hotkeys, balanced cursor visibility, a
  scrollable menu height, Reset preserving language/font, safe WndProc restore,
  long-path-safe INI/log paths, and a failed ImGui init no longer leaks.

### Features (2.3.0 / 2.4.0 roll-up)

- **Settings UI / global presets**: named user presets in
  `%LOCALAPPDATA%\CameraFilters\presets.ini`, save/load/delete, auto-apply per
  game (`[Games] <exe>.Preset`), shared by the standalone menu and the
  OptiScaler tab.
- **RenoDRT full**: luminance highlights/shadows/contrast/flare, Hermite peak
  rolloff, OkLab dechroma/saturation/hue correction, luminance or per-channel
  scaling. Neutral defaults keep the old look.
- **HDR display management**: IDXGIOutput6 + DisplayConfig readout for peak,
  SDR white and Windows HDR state, plus a one-click Windows HDR toggle and
  "use display SDR white".
- **FP16 intermediates**: D3D11 typeless / D3D12 / Vulkan R16G16B16A16_FLOAT
  graded and bloom targets (option, default on).
- **Shader dump / hot reload**: dump the embedded HLSL to
  `CameraFilters_shaders/hlsl`; D3D11/D3D12 recompile edited files on the fly.
  Vulkan remains precompiled SPIR-V.
- **DLSS / Streamline / FG status**: detects loaded upscalers and reports when a
  secondary frame-generation output owns the filter.
- **Tone-curve preview**: an ImGui plot in the standalone menu and a compact
  ASCII sparkline in the OptiScaler tab, computed on the CPU (no shader pass).
- **HDR luminance histogram**: real 64x64 sample readback from the final frame
  on D3D11/D3D12/Vulkan, low-rate, plotted in the menu. `HdrHistogram=0`
  disables the periodic readback.
- **RenoDRT branches**: Daniele and Neutwo tone-map methods plus an ICtCp hue
  space option, selectable from the RenoDRT section.
- **Zero-cost passthrough**: when every setting is neutral, the renderers skip
  the filter pipeline entirely (no shader passes, no intermediate targets).
  `ForceFilter=1` is available for debugging/tests.
- **Histogram off by default**: `HdrHistogram=0` unless the user enables the
  low-rate readback in the HDR section.
- **Tests**: 40/40 offline checks, including the 10-bit unknown-color-space
  SDR fallback, zero-cost neutral passthrough, D3D11/D3D12 SDR+HDR histogram
  readback, RenoDRT Daniele/Neutwo/ICtCp, FP16 off, global presets, BOM
  migration and shader dump/hot-reload detection.

## v2.3.0 — unreleased

- **RenoDX-inspired tone curves**: the existing ACES / Reinhard / Filmic curve
  gained RenoDRT (Hermite-spline rolloff), DICE, Frostbite and Neutral options.
  Existing indexes are unchanged, so old configs keep their look.
- **RenoDX-style grading**: highlights, shadows, 18%-grey midtone contrast and a
  grey-axis hue rotation. Neutral defaults reproduce the previous grade exactly.
- **LUT upgrade**: optional tetrahedral interpolation, LUT strength and a
  container / sRGB / display-linear colour-space bridge. Trilinear + container
  remains the default.
- **Debug views**: HUD mask, false-colour log luminance and a container-encoded
  banding ramp. The legacy `HudDebug` key migrates to `DebugView=1`.
- **Film grain model**: density-weighted, coloured grain that fades in
  highlights; the original grain remains the default.
- **Presets**: built-in looks now carry the new highlight/shadow/contrast/hue
  fields, and Custom saves/restores them.
- **Tests**: 27/27 offline checks, including D3D11 `ps_4_0` compile and D3D11
  pixel-readback tests, identity LUT (trilinear/tetrahedral), RenoDRT, false
  colour and film grain pixel tests.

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
