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

Stability, coexistence, and launcher packaging maintenance release atop v5.1.0 (same 134 optional native modules and `GameHDR.cfpak`).

- **Render-stack overflow & tight-fiber protection**: moved large wide-path buffers off render/init stack frames and added a same-thread Win32 Fiber stack headroom guard around cold shader/PSO creation (D3D11, D3D12, Vulkan, `D3DCompile`), preserving OS thread identity, TLS, and `D3D11_CREATE_DEVICE_SINGLETHREADED` invariants.
- **Hook coexistence hardening**: fixed a `TryManualDetour` CAS race and skipped non-module vtable stubs before MinHook patching.
- **D3D12 depth barrier gating**: gated D3D12 depth capture on active `ResourceBarrier` hooking so depth sampling cleanly disables itself instead of issuing stale `StateBefore` barriers if `ResourceBarrier` hooking is skipped or fails.
- **Launcher compatibility metadata**: added root `compat.json` (`layoutSchema: 2`, `minLauncherVersion: "2.4.1"`).

### 中文更新说明

基于 v5.1.0 的稳定性、共存与启动器元数据维护版本（内置 134 个可选原生模块与 `GameHDR.cfpak` 保持不变）：

- **渲染栈溢出与小栈纤程保护**：将大宽字符路径缓冲区移出渲染/初始化栈帧，并为 D3D11 / D3D12 / Vulkan / `D3DCompile` 冷路径着色器与 PSO 编译增加同线程 Win32 Fiber 栈空间保护，保持 OS 线程 ID、TLS 与单线程 D3D11 约束。
- **钩子共存加固**：修复 `TryManualDetour` 的 CAS 竞态并在 MinHook 挂钩前跳过非模块虚表桩。
- **D3D12 深度屏障门控**：仅在 `ResourceBarrier` 挂钩成功启用后提供 D3D12 深度资源，避免在屏障挂钩跳过或失败时提交过期 `StateBefore` 状态转换。
- **启动器兼容清单**：在压缩包根目录附带 `compat.json`（`layoutSchema: 2`、`minLauncherVersion: "2.4.1"`）。

## Camera Filters v5.1.0

[Release and upgrade guide / 发布与升级](docs/RELEASE_51.md) · 134 optional native modules, 22 synthetic filter integrations, recent-stage diagnostics, recovery protection, grouped controls and local feedback ZIP.

## v5.0.1 授权与自签名更新

- CameraFilters 原创内容在维护者有权授权的范围内采用 [MITNC-1.1](https://github.com/D-PhoebeFOX/CameraFilters/blob/v5.0.1/LICENSE)。Anthropic 及其关联方符合协议规定的“被排除方”条件时，不获得本协议授权。历史 MIT 授权和第三方许可不变。
- CameraFilters.asi 使用云端提交 `9883bd7` 的脚本生成临时 Authenticode 自签名。Windows 可能显示发布者不受信任，无需安装证书。请从本项目发布页获取安装包并核对 SHA-256。
- 延续 5.0.0 的 134 个实验性原生模块，未新增实机兼容性声明。退出游戏后解压到 OptiScaler/plugins/，升级前请备份设置。

## v5.0.1 Licensing and signing

- Eligible original work now uses MITNC-1.1. Anthropic and its affiliates receive no license under these terms when they meet the Excluded Party criteria. Existing MIT grants and third-party licenses remain unchanged.
- CameraFilters.asi carries an ephemeral self-signed Authenticode signature from the signing workflow introduced in `9883bd7`. Windows may report an untrusted publisher. No certificate installation is required. Verify the archive checksum before use.
- Same 134 experimental native modules as 5.0.0. No new in-game compatibility claims. Back up settings, close the game and extract into OptiScaler/plugins/.

## 5.0.0 游戏级 HDR

下载 **CameraFilters-v5.0.0-win64.zip**，完整解压到 OptiScaler/plugins/。从测试版升级请先备份设置并移走旧 Native82 文件夹。默认使用标准路径，白银之城、鸣潮、异环建议保持默认。

- 内置 134 个可选原生 RenoDX 模块，125 个提供参数接口。通过 WARP 合成回读，不代表 134 款游戏已实机验证。支持模组的游戏中，匹配后可在 Camera Filters 选择“下次启动试用原生 RenoDX”并重启。多数原生模块会暂停普通滤镜。终末地主后处理和 Vulkan 未确认。
- 出现偏色、黑屏或没命中时，点“反馈 / 采集绘制信息（60 秒）”，复现后点“定位反馈文件”。只生成本地文本，请检查后手动提交到 GitHub Issues，注明版本、图形接口和复现步骤。无原生挂接时仅能提供有限诊断。
- 如无法启动，退出游戏后删除 CameraFilters/Native82/对应游戏ID/enable.flag。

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

Replace CameraFilters.asi and keep your existing CameraFilters.ini.

### 中文更新说明

- 自动曝光强度归零后立即恢复手动亮度，并允许重新启用内部 LUT 烘焙。
- 三个渲染后端切换自动曝光时清除历史增益，忽略切换前尚未完成的测光结果。
- DX11 和 DX12 常规播放时，隐藏的 HDR 直方图不再占用一半自动曝光采样机会。
- 重置曝光时保留 GPU 预算控制器当前的画质档位。

升级时替换 CameraFilters.asi 即可，保留原有 CameraFilters.ini。

## CameraFilters v4.1.0 (2026-12-21)

Performance, stability and rendering release based on the Codex static review,
building on the 4.0.x fixes that answered **The Automatic's** 3.1.2 review.
All look features, presets, CAS, HDR/colour/bloom controls and the off-by-default
depth master switch are kept.

### Highlights
- **Histogram / auto-exposure readback: GPU 64x64 luma target, 16 KiB async
  copy** on D3D11, D3D12 and Vulkan (was a full-frame copy: 31.64 MiB at 4K
  RGBA8, 63.28 MiB FP16 - ~2000x less readback traffic). No blocking readback
  waits on any backend.
- **Bloom**: lazy allocation with ~8 s idle release, 1/2 / 1/4 / 1/8 working
  resolution (`BloomDownscale`) and compact R11G11B10 targets (`BloomCompact`)
  on D3D11/D3D12. Toggling bloom no longer rebuilds the D3D12 pipeline.
- **DX12 render sets split** (merged vs two-pass PSOs/targets); only format,
  size, FP16-setting or shader reload trigger a rebuild. FP16 / R11G11B10
  format support is cached once per device.
- **Time-based auto exposure** (150 ms adaptation, 250 ms histogram, dt-based
  smoothing with dark 0.80 s / bright 0.25 s time constants); Vulkan uses the
  same GPU luma and auto-exposure path as D3D11/D3D12.
- **Frame generation**: `FgMode` Auto / Before FG / After FG, 1.5 ms same-chain
  dedup on D3D12 and D3D11. Legacy `FilterFgOutput=1` maps to After FG.
- **Lightweight shader variants** (Color Fast, Color LUT, Detail, HDR) compiled
  by folding the feature flag mask; ps_5_0 shader body shrinks from 184,144 B
  to 76,708 / 90,800 / 80,824 / 89,216 B (50-58% smaller) for the common
  single-pass paths; Full fallback is automatic.
- **Internal baked static-grade 3D LUT** (`InternalLutMode`: Off / 33^3 / 65^3,
  opt-in, SDR inputs) replaces static grade math with one tetrahedral LUT fetch;
  disabled automatically with an external `.cube` LUT or auto exposure.
- **GPU millisecond budget** (`GpuBudgetMode`: Off / 0.2 / 0.5 / 1.0 / 2.0 ms /
  unlimited) with stepwise optional degradation and hysteresis; the base grade
  is never changed.
- **Performance monitor panel** in the standalone menu and OptiScaler tab: API,
  resolution, render path, shader variant, pass/copy counts, GPU total and
  per-stage time, CPU submit time, VRAM, histogram readback, frame-generation
  state, GPU budget step.
- **Zero-effect bypass**: histogram-only frames run only the luma pass,
  menu-only frames draw only UI, minimised windows pause sampling (D3D11/D3D12),
  and preset/look changes no longer rebuild the pipeline.

### Bounded items (honest limits)
- D3D12 merged path still performs one same-format `CopyResource`; direct
  back-buffer rendering while sampling the back buffer is invalid in D3D12 and
  the OptiScaler plugin API exposes no upscaler output texture. This is the
  documented compatibility fallback (no extra shader pass or format conversion).
- OptiScaler's plugin API has no frame-generation frame id; `FgMode=Before FG`
  is the reliable cheap option.
- Vulkan has the GPU luma path, time-based exposure, bloom resolution, baked
  LUT and monitor stats; lightweight variants, R11G11B10 bloom and GPU
  timestamps remain D3D11/D3D12 features (panel shows N/A for Vulkan timing).
- Baked grade LUT defaults to Off so existing looks stay unchanged.

### Package

```
CameraFilters.asi SHA-256
47B94DD08D71BC95700E3C0C427AE4AC31C6DBA7D2B14AE1655855395807D421
```

Asset: `CameraFilters-v4.1.0-win64.zip` (ASI, example INI, README/README.zh-CN,
CREDITS, LICENSE, THIRD_PARTY_NOTICES, CHANGELOG, RELEASE_NOTES, review
response and performance notes).

### Verified
- `tools\run_tests.bat`: **83/83 PASS** (new `test_perf` CPU checks, baked-LUT
  pixel tests, quarter/eighth/compact bloom pixel tests on D3D12, D3D11 compact
  bloom pixel test, Detail variant pixel test, plus all existing tests).
- `tools\build_vk_shaders.bat` (including new `luma.frag`) and
  `build_mingw.bat` succeed.
- No in-game GPU frame-time measurement was performed on this machine; use
  `GpuTiming=1` and the Performance monitor panel for real per-stage numbers.

Full detail: `docs/PERF_4.1.0.md`, `docs/REVIEW_RESPONSE_4.1.0.md`.

## CameraFilters v4.0.1 (2026-12-15)

Performance hotfix: restores the 3.1.2 frame rate and adds two exact shader fast
paths. No feature or UI changes.

### Why 4.0.0 dropped ~20 fps
The 4.0.0 RenoDRT fix made `hueCorrection = 1.0` enter the OkLab/ICtCp chroma
block on every pixel. Since RenoDRT (`ToneCurve=8`) and `RenoDrtHueCorrection=1`
are the defaults, every default pixel ran three colour-space transforms ? forward
OkLab of the output, forward OkLab of the source, inverse OkLab ? about nine
`pow`/cube-root operations per pixel (or PQ pairs with ICtCp). That was the cost.

### Fix
Hue correction only changes an image on the per-channel tone-map path
(`RenoDrtScaling != 0`). On the default luminance-preserving scaling the output
is `k ? input`, so OkLab chroma stays parallel to the source and the hue lerp +
length restore is the identity for any hue value. The chroma block now runs only
when it can change pixels: `dechroma > 0`, `saturation != 1`, or
`hueCorrection > 0.001 && scaling > 0.5`. Defaults skip it again; "full hue
correction" still works with per-channel RenoDRT tone mapping on D3D11, D3D12
and Vulkan.

### Extra win
The default 9-tap HUD mask now skips its four outer-ring taps when the inner
luminance range is ? 0.05 (the range smoothstep is exactly zero there). Flat
scene pixels ? most of a frame ? now cost 5 taps instead of 9, with identical
output.

### Package

```
CameraFilters.asi SHA-256
F8E42FF53A929F110781D27467A8D83A5DAE6D1C7C26329192FED77672644D68
```

Asset: `CameraFilters-v4.0.1-win64.zip` (ASI, example INI, docs, review response,
performance investigation).

### Verified
- `tools\run_tests.bat`: **75/75 PASS**, including new regression guards for the
  RenoDRT gating and the HUD early-out.
- `build_mingw.bat` and `tools\build_vk_shaders.bat` succeed.

Full detail: `docs/PERF_4.0.1.md`.
## CameraFilters v4.0.0 (2026-12-14)

Stability, correctness and performance release based on **The Automatic's** full
review of 3.1.2. Compared with the 3.1.2 branch, this release fixes the review's
seven blocking items and the secondary findings, and takes the low-cost
performance items.

### Highlights vs 3.1.2

**Depth is now safe and off by default**
- `DepthEnable` master switch (default 0). Off means zero depth work: no
  candidate scan, no SRV, no barriers, no COM refs.
- D3D12 depth state is never guessed. It is recorded at resource creation and
  updated only by explicit full-subresource transitions; unknown, deny-SRV and
  other-device targets are rejected. The state is refreshed every frame.
- D32_FLOAT_S8X24 + below-output-resolution depth (NTE/UE5) supported.
- Metres/pixels everywhere (near/far, fog, focus/range, blur) with one shared
  clamp, saved keys and a Depth debug view.

**D3D12 can no longer corrupt descriptors across frames**
- Per-slot depth SRV/resource/state.
- Back-buffer views tied to the SRV-heap generation, so a pipeline rebuild
  (bloom toggle, FP16 change, hot reload) repopulates the current back buffer.
- No cached `IDXGISwapChain3` strong reference.
- Bloom targets allocated only when bloom is actually used.

**HDR / colour management**
- Removed the guessed `GetColorSpace1` slot; only observed game declarations are
  trusted, output is conservative otherwise.
- Restore only touches chains CameraFilters changed; no arbitrary pointers.
- No redundant colour-space calls; no PQ↔SDR churn.
- AutoHDR gain: wide average + 1.35 cap, fixing the pumping/oversaturation seen
  on Wuthering Waves.

**Exposure and histogram**
- Separate input/output histogram channels; auto exposure reads input, UI reads
  output.
- D3D12/Vulkan readback never blocks Present; D3D11 uses the async event path.

**Shading**
- Two-pass no longer double-applies lens, chroma, depth DoF/fog, sun, anamorphic,
  halation or dither.
- RenoDRT hue correction 1.0 actually runs.
- Kelvin-only white balance no longer bypasses the filter.
- LUT strength 0 fully bypasses the LUT path.

**Performance**
- One effective-settings plan per frame for D3D11/D3D12/Vulkan.
- Adaptive tier clamped to the request and reset when timing is unavailable.
- Bilinear-paired bloom taps (5 to 3 per axis at radius 1).
- Four-corner tetrahedral LUT sampling.
- Cached FP16 support checks; Vulkan masks unsupported controls and honours
  LUT brightness.

### Package

```
CameraFilters.asi SHA-256
9F02C6CABDD811CE280CCF78809FD8EA4E11306A6C65EB2334C6FE7018456CBC
```

Asset: `CameraFilters-v4.0.0-win64.zip` (ASI, example INI, docs, review response).

### Verification
- `build_mingw.bat` + `tools\build_vk_shaders.bat` succeed.
- `tools\run_tests.bat`: **75/75 PASS** (depth state/units, deny-SRV, Kelvin,
  LUT-zero, adaptive tier, independent histogram channels, existing pixel suite).
- Not verified on this machine: real GPU debug layer, HDR displays, frame
  generation, Vulkan on hardware. The code now fails closed instead of guessing.

### Thanks
A very special thank-you to **The Automatic** for the detailed 3.1.2 review that
drove this release, the earlier v1.1.3 hardening PR, the OpenRR-ASI CJK-font
workaround, and the OptiScaler plugin documentation. Also thanks to **Matheus
Ferreira de Souza** for the original v2.2.1 review, and to crosire/ReShade, AMD
FidelityFX and the OptiScaler contributors for the techniques and APIs this
project builds on.

Full item-by-item response: `docs/REVIEW_RESPONSE_4.0.0.md`.
## CameraFilters v3.1.2 (2026-12-06)

Focused HDR UI and AutoHDR performance update.

- HDR fine-tuning controls, tone preview and histogram are visible only in
  HDR10 PQ / AutoHDR modes. The mode selector and resolved pipeline readout stay
  visible in Auto/SDR modes; SDR/Auto no longer triggers hidden HDR histogram
  sampling.
- FP16 D3D11/D3D12 AutoHDR paths reuse post-grade luminance stored in the
  intermediate alpha channel, reducing repeated neighboring PQ RGB decodes
  while preserving the tested RGB output.
- The neutral-grade fused AutoHDR path skips the full HUD text mask but retains
  the screen-edge guard. Effectful grades remain on the consistent two-pass
  analysis path. The fused SDR-input estimate mirrors HDR boost in source-luma
  samples.

Validation:
- Windows x64 build succeeds.
- `tools\run_tests.bat`: 61/61 PASS, three consecutive runs, including an
  OptiScaler host check that HDR fine controls are hidden in SDR mode.
- D3D12 GPU timestamp timing remains unavailable in the tested XeFG path; no
  GPU-ms or fixed FPS claim is made.
- License files and attribution are included in the release package. RenoFX is
  an MIT-licensed concept reference; no RenoFX source was copied.

Windows x64 ASI: 3,198,976 bytes
ASI SHA-256: `D43DC527C48450F4DFB208BE51E9E72F28257D7FDAEF2BA0D092C2AC73E4BEF9`

## CameraFilters v3.1.1 (2026-12-06)

Focused UI clarity and HDR-path performance update.

- HDR fine-tuning sliders, tone preview and histogram controls are visible only
  in HDR10 PQ / AutoHDR modes. The mode selector and resolved pipeline readout
  remain visible in Auto/SDR modes.
- SDR/Auto modes no longer trigger hidden HDR histogram readback.
- AutoHDR on FP16 D3D11/D3D12 paths reuses a post-grade luma value in the
  intermediate alpha channel, reducing repeated neighboring PQ decodes without
  changing the RGB grade. Unsupported/non-FP16 backends retain the original path.
- Neutral-grade AutoHDR fusion skips the full HUD text mask but retains the
  screen-edge guard; effectful grades stay on the consistent two-pass path.

Validation:
- Windows x64 build succeeds.
- `tools\run_tests.bat`: 60/60 PASS, three consecutive runs.
- NTE live SDR/PQ filter-off restoration was verified in v3.1.0; this release
  changes UI visibility and the AutoHDR luminance hot path. XeFG/D3D12 GPU timing
  remains unavailable for a precise GPU-ms benchmark.
- License and attribution files are included unchanged in scope; RenoFX remains
  an MIT-licensed concept reference with no source copied.

Windows x64 ASI: 3,196,928 bytes

ASI SHA-256: `93B6ABB37DA551BE3B5E56ECE851F0ED0697579A433B36C5FD725B51801ACD95`

## CameraFilters v3.1.0 (2026-12-06)

HDR output, AutoHDR, filter-off restoration and default sharpening fixes.

### Fixes

- Restores each active DXGI output to the game's original color space (or SDR
  default) immediately when filters are disabled; failed color-space changes
  are rolled back transactionally.
- Activates HDR10 PQ even when all other filters and tone curves are neutral.
- Corrects scRGB menu/readout labeling and avoids reporting it as SDR.
- Makes HDR black lift, local tone mapping, AutoHDR radius/strength/target,
  HDR boost and peak controls effective on the tested shader paths, including
  RenoDRT.
- Sets CAS as the default sharpen method for new/missing settings and reset.
- Fuses AutoHDR into the D3D11/D3D12 final pass only when preceding grading is
  neutral, preserving the same local-luminance interpretation as the two-pass
  path. D3D12 avoids a second full-screen composite where same-format copying
  is safe.
- Vulkan preserves its swap-chain creation color space; forcing PQ from an SDR
  Vulkan swap chain is unavailable and is surfaced in the HDR status UI.

### Validation and distribution

- `tools\run_tests.bat`: **59/59 PASS**, three consecutive runs.
- NTE live test: filter-off restored SDR/G22 without restarting; XeFG x4 stayed
  active. D3D12 timestamp queries were unavailable, so no GPU-ms claim is made.
- License notices retain MIT attribution for RenoDX/RenoFX references; no
  RenoFX source was copied. See `CREDITS.md`, `THIRD_PARTY_NOTICES.md`, and
  `LICENSES/`.
- Windows x64 ASI: 3,189,760 bytes
- SHA-256: `AE968A9C83FEF309DC2CB87E1175B6230B958FD6DCF437E475EFC13C8B1243A6`

## CameraFilters v3.0.2 (2026-12-05)

Performance hotfix for the one-time FPS drop when the first preset is selected.
The review fixes and **TheAutomatic**'s upstream commit
[`9ede8d0`](https://github.com/TheAutomatic/CameraFilters/commit/9ede8d089221dc5ce1f753fbcb48a6dc307e6c53)
(PR #2, MIT) remain credited.

### What was wrong

The first non-neutral preset called `D3DCompile` for the full RenoDRT/ICtCp
shader inside `OnPresent`. On NTE D3D12 this took **~1.36 s**. That is the
"FPS drops when I switch presets" effect: a one-time compile hitch, not a
permanent filter cost. After the pipeline existed, steady FPS was essentially
the same as neutral (~175 vs ~183 in our test).

### Fix

- **Precompiled DXBC is now embedded in the ASI** for both D3D11
  (`vs_4_0`/`ps_4_0`) and D3D12 (`vs_5_0`/`ps_5_0`), generated by
  `tools/embed_dxbc.cpp` into `src/shaders_dxbc.h`.
- `shader_cache::Compile()` checks the embedded blob first, then
  `%LOCALAPPDATA%\CameraFilters\shadercache`, and only compiles when a real
  hot-reload override changes the source.
- Result on a cold install with no cache: **pipeline init ~47 ms** instead of
  ~1.36 s. The first preset switch no longer visibly tanks FPS.
- Embedded/cache hits and pipeline init time are logged.
- **Narrower tab plots**: 20x6 instead of 48x8. The old long rows wrapped in the
  narrow OptiScaler tab, which made the curve look like a vertical zigzag and
  the histogram look scattered. The standalone menu keeps its full ImGui plots.
- **Frame-generation fix**: filter the **real/primary** swap chain only by
  default. The old active-output selection could pick the FG swap chain and run
  the whole filter on every generated frame; with XeFG x4 that is 4x the work
  and looks like a sudden FPS drop when any preset is active. Set
  `FilterFgOutput=1` only if your FG output bypasses the primary filter.
- All 3.0.1 fixes remain: multi-row tone-curve/histogram, Traditional Chinese,
  Natural/Realistic presets, removed banding ramp, histogram gated to visible
  menus, half-rate HUD default.

### Tests

- **41/41 offline checks pass**, three consecutive runs.
- NTE D3D12: `shader embedded hit`, `pipeline init took 47 ms`,
  `single-pass (merged)`, stable filter, neutral bypass and active-preset FPS
  measured.

## CameraFilters v3.0.1 (2026-12-05)

Follow-up to 3.0.0 focused on visibility, localization and performance. The
v3.0.0 review fixes remain credited to **TheAutomatic**'s upstream commit
[`9ede8d0`](https://github.com/TheAutomatic/CameraFilters/commit/9ede8d089221dc5ce1f753fbcb48a6dc307e6c53)
(PR #2, MIT).

### Fixes and improvements

- **Tone-curve preview and histogram now actually show** in the OptiScaler tab:
  a multi-row 48x8 ASCII curve and a 32x6 histogram replace the single
  cramped sparkline. The standalone menu keeps its ImGui plots.
- **Histogram is tuning-only again**: readback happens only while the menu/tab
  is visible, every 60 frames. With the menu closed, a neutral setup remains
  a real zero-cost passthrough.
- **LUT defaults are RenoDX-style**: tetrahedral interpolation + display-linear
  sampling, with `(RenoDX)` labels. A tooltip warns to use Container for HDR
  LUTs that need headroom above paper white.
- **Natural and Realistic presets are back**: gentle Natural (vivid/crisp) and
  Realistic (slightly desaturated/clean), retuned for the current slider easing.
- **Traditional Chinese** is available as its own language next to Simplified
  Chinese. Auto detects zh-TW / zh-HK / zh-MO; Microsoft JhengHei / MingLiU are
  used for the standalone overlay. All existing Simplified strings are kept.
- **Banding-ramp debug view removed**: it replaced the entire frame and could
  lock users out. Debug views are now Off / HUD mask / False colour; an existing
  `DebugView=3` is reset to 0 on load.
- **Performance**: half-rate HUD mask (9 taps) is now the default. A hidden
  `PerfLog=1` diagnostic logs FPS + GPU filter time every ~2 seconds. Measured
  on NTE D3D12: neutral bypass ~180-186 fps; a Warm preset ~176 fps, i.e. only
  a few percent for the full active pipeline (the initial 5 fps sample was the
  game/shader warm-up, not steady state).

### Tests

- **41/41 offline checks pass**, including the new Simplified/Traditional
  conversion test and all existing pixel, HDR, LUT, FP16, RenoDRT and histogram
  tests.

## CameraFilters v3.0.0 (2026-12-05)

The look/HDR update, plus fixes for the complete independent code review in
[issue #1](https://github.com/TheAutomatic/CameraFilters/issues/1). Huge thanks
to **Matheus Ferreira de Souza ([@MatheusFerreiraS](https://github.com/MatheusFerreiraS))**
for the detailed review, severity triage and reproduction notes.

Several fixes are based on **TheAutomatic**'s upstream commit
[`9ede8d0`](https://github.com/TheAutomatic/CameraFilters/commit/9ede8d089221dc5ce1f753fbcb48a6dc307e6c53)
("SWF(bug): fix verified v2.2.1 review findings from issue #1 (#2)"),
merged and extended here under the project's MIT license. Thank you!

### What's new since v2.2.1

v3.0.0 is the largest color, HDR and workflow update since 2.2.1. The full
technical breakdown:

#### RenoDX / color pipeline

- **RenoDRT full** - a complete RenoDX-style display transform: luminance
  highlights, shadows, 18%-grey midtone contrast, flare, Hermite-spline peak
  rolloff, OkLab dechroma / saturation / hue correction, and luminance or
  per-channel scaling. Neutral defaults keep the previous look.
- **RenoDRT tone-map branches** - choose **Hermite**, **Daniele** or
  **Neutwo**. Daniele is normalized to peak = 1; Neutwo keeps
  paper-white-relative HDR headroom.
- **OkLab / ICtCp hue handling** - the RenoDRT hue stage can work in OkLab or
  ICtCp. ICtCp uses the Dolby BT.709 -> LMS matrix, PQ-encoded LMS and the
  standard IPT matrices.
- **New tone curves** - **DICE**, **Frostbite** and **Neutral** join the
  existing ACES, Reinhard and Filmic curves. Curve strength blends back to the
  uncurved image.
- **RenoDX-style grading** - highlights, shadows, midtone contrast and
  grey-axis hue rotation, all neutral by default.
- **LUT 2.0** - tetrahedral interpolation, LUT strength, a container / sRGB /
  display-linear colour-space bridge, PQ-shaped sampling so scRGB highlights
  above 80 nits survive, and a 65^3 size cap with exception-safe loading.
- **Film grain and debug views** - density-weighted, coloured grain with
  highlight falloff; HUD-mask, false-colour log-luminance and banding-ramp
  debug views (`HudDebug` migrates to `DebugView=1`).

#### HDR / display

- **HDR display management** - peak luminance, SDR white and Windows HDR state
  from IDXGIOutput6 + DisplayConfig, a one-click Windows HDR toggle, and
  "use display SDR white".
- **HdrContainer override** - force HDR10 PQ or SDR when a game never calls
  `SetColorSpace1` (late injection, launchers, engine quirks).
- **Gamut and scRGB fixes** - gamut mapping now actually compresses
  out-of-gamut colours, negative scRGB components survive, and the LUT no
  longer clips scRGB highlights above 80 nits.
- **Unknown 10-bit fallback** - a 10-bit swap chain with no observed colour
  space now defaults to G22 SDR instead of being decoded as PQ.
- **FP16 intermediates** - optional R16G16B16A16_FLOAT graded/bloom targets on
  D3D11 (typeless), D3D12 and Vulkan: less bandwidth, more precision for
  HDR/LUT work.
- **Real HDR luminance histogram** - 64 log2 bins, 64x64 sample readback of the
  final frame, -10..+6 stops around paper white, PQ / scRGB / sRGB / UNORM
  support on D3D11, D3D12 and Vulkan. Off by default; enable only while tuning.

#### Performance

- **Zero-cost neutral passthrough** - when every effect is neutral, the
  renderers skip the filter pipeline entirely: no back-buffer work, no PSOs,
  no intermediate targets, no shader passes.
- **Histogram opt-in** - `HdrHistogram=0` by default, so there is no periodic
  full-frame readback unless requested.
- **Existing 2.2.x wins remain** - merged single-pass grade/tone/LUT, Vulkan
  single-pass, LUT in the merged pass, and the 9-tap half-rate HUD mask.

#### Workflow / UI

- **Global user presets** - named looks in
  `%LOCALAPPDATA%\CameraFilters\presets.ini`, with load/delete and optional
  per-game auto-apply, shared by the standalone menu and the OptiScaler tab.
- **Updated built-in presets** - all presets carry the new RenoDRT / highlight /
  shadow / contrast / hue fields.
- **Shader dump / hot reload** - dump the embedded HLSL to
  `CameraFilters_shaders/hlsl`; D3D11/D3D12 recompile edited files without a
  restart. Vulkan stays precompiled SPIR-V.
- **CPU tone-curve preview** - an ImGui plot in the standalone menu and an
  ASCII sparkline in the OptiScaler tab, with no shader compile or extra pass.
- **DLSS / Streamline / FG status** - detects loaded upscalers and shows when a
  secondary frame-generation output owns the filter.
- **UI/QoL fixes** - focus-gated F10/F12, balanced cursor, scrollable menu,
  Reset preserves language/font, long-path-safe INI/log, and no failed-ImGui
  init leak.

### Stability / correctness (issue #1)

- Thread-safe ImGui input, Vulkan bloom orientation, and the D3D12 menu on the
  merged path.
- Safer unload: module + hooked DLL pinning, serialized hook installers, loader
  notification before the module scan, late-injection bootstrap swap chain, and
  direct Vulkan export hooks (`vkDestroyDevice` included).
- Vulkan: presented-swap-chain check, queue-family guard, per-image present
  semaphores, correct ImGui image count, success-only state updates, retry
  without a retired `oldSwapchain`.
- D3D12: 16 back buffers, recycled ImGui SRV slots, referenced queues,
  removed-device handling, swap-chain sentinel cleanup.
- D3D11: `GetBuffer(0)`, per-frame RTV release, full shader class-instance and
  pixel-UAV state restore.
- HDR: working gamut mapping, unclipped scRGB negatives, PQ-shaped LUT
  sampling, G22 fallback for unknown 10-bit color spaces, plus `HdrContainer`
  when `SetColorSpace1` was missed.
- Settings/LUT: save on deactivation, UTF-16 BOM creation and UTF-8-BOM
  migration, cap + exception safety, BOM/long-line/relative-path/domain
  handling.
- Build/CI: MinHook C sources, hash-failing downloader, SHA-pinned actions,
  read-only permissions, license files in artifacts.
- Smaller UI/hook fixes: focus-gated hotkeys, balanced cursor, scrollable menu,
  Reset preserves language, long-path-safe INI/log, no failed-init leak.

### New (quick list)

- **Global user presets** - save named looks to
  `%LOCALAPPDATA%\CameraFilters\presets.ini`, load/delete them, and optionally
  remember one per game.
- **RenoDRT full** - luminance highlights/shadows/contrast/flare, Hermite peak
  rolloff, OkLab dechroma/saturation/hue correction, luminance or per-channel
  scaling.
- **HDR display management** - peak / SDR white / Windows HDR state from
  IDXGIOutput6 + DisplayConfig, with a Windows HDR toggle and "use display SDR
  white".
- **FP16 intermediate targets** - D3D11 typeless + D3D12/Vulkan
  R16G16B16A16_FLOAT targets for the graded/bloom passes.
- **Shader dump / hot reload** - dump the HLSL passes and let D3D11/D3D12
  recompile edited files without restarting.
- **Upscaler / FG status** - detects DLSS, Streamline, FSR and XeSS modules and
  shows when a frame-generation output is active.
- **Tone-curve preview** - a CPU-drawn curve in the standalone menu and an ASCII
  sparkline in the OptiScaler tab, so it costs no shader compile time.
- **HDR luminance histogram** - real low-rate readback of the final frame on
  D3D11/D3D12/Vulkan, plotted in the HDR section.
- **RenoDRT branches** - Daniele and Neutwo tone-map methods and an ICtCp hue
  space option.
- **Zero-cost neutral passthrough** - with every setting at its default, the
  plugin performs no shader passes. The HDR histogram is off by default and can
  be enabled only when tuning.

### Compatibility

- Neutral defaults reproduce the 2.2.x image.
- Old INI keys keep working; FP16 can be disabled in **Other**.
- Vulkan still uses precompiled SPIR-V; shader hot reload is D3D11/D3D12 only.
- 40/40 offline checks pass.

### Install

1. Remove every old `CameraFilters.asi` from the game folder and other plugin
   folders. Keep exactly one:
   ```
   <game>\OptiScaler\plugins\CameraFilters.asi
   ```
2. Start the game and open the OptiScaler menu (**Insert** by default).
3. Open **PLUGINS -> Camera Filters**, tick **Enable filters**, then pick a
   preset.
4. The log should start with `CameraFilters 3.0.0 loaded`. The status line
   under the checkbox should read **Filter is running** (or
   **Filters are neutral (zero-cost passthrough)** when everything is neutral).

If your OptiScaler build does not render plugin tabs, add this to
`CameraFilters.ini` to keep the F12 standalone menu:

```ini
[CameraFilters]
StandaloneMenu=1
```

### SHA-256

```
CameraFilters.asi                  1070913B7AB67D33BED4D30ED228CEEA277CF14DF5473973C2BFE8A95C38386A
```

The hash of `CameraFilters-v3.0.0-win64.zip` is listed in `SHA256SUMS.txt`
(next to the ASI hash), so the zip can contain this note without a
self-referential hash.

## CameraFilters v2.3.0 (unreleased)

RenoDX-inspired look controls, still as a final-frame filter.

### New

- **Tone curves**: RenoDRT (Hermite rolloff), DICE, Frostbite and Neutral next
  to the original ACES / Reinhard / Filmic options. Strength blends back to the
  uncurved image.
- **Grading**: highlights, shadows, 18%-grey midtone contrast and grey-axis hue
  rotation. All neutral by default.
- **LUT**: optional tetrahedral interpolation, strength, and a container / sRGB /
  display-linear colour-space bridge.
- **Debug views**: HUD mask, false-colour exposure and a container-encoded
  banding ramp.
- **Film grain**: density-weighted, coloured grain with highlight falloff.
- **Presets**: built-in looks and Custom now include the new grading fields.

### Compatibility

- Neutral defaults reproduce the v2.2.1 image.
- `HudDebug=1` migrates to `DebugView=1`; old INI files keep working.
- D3D11, D3D12 and Vulkan shaders are updated together; the D3D12 constant
  buffer is 288 bytes with 512-byte aligned slices.

## CameraFilters v2.2.1

Small follow-up to v2.2.0.

### Fixes / improvements

- **HUD half-rate mask is now cheaper**: 9 taps (1 centre + 4 inner + 4 outer)
  instead of spacing the full 13-tap pattern. The debug view shows the half-rate
  result.
- **GPU timing shows N/A** on backends without support (Vulkan) and disables
  itself if query creation fails, instead of showing "waiting" forever.
- Docs/version sync.

## CameraFilters v2.2.0

Performance, profiling and workflow update over v2.1.1.

### New

- **GPU timestamp timing (D3D11/D3D12)** — enable **GPU timing** in **Other** to
  see the last total filter time in milliseconds. The value is read from GPU
  timestamp queries after the frame completes; Vulkan shows N/A for now.
- **Vulkan single-pass** — Vulkan now uses the merged final pass; the composite
  pass is a blit into the swapchain instead of a second full filter pass.
- **LUT in the merged pass** — loading a LUT no longer forces the two-pass
  pipeline.
- **Custom preset** — **Save current as Custom** stores the current color,
  sharpen, vignette and grain values; choose **Custom** in the preset combo to
  apply them later.
- **Before/after compare** — hold **F10** to bypass the filter temporarily; the
  status line shows **Comparing** while held.

### HUD mask

- Optional **half-rate** mask sampling (2x texel grid): softer and less
  sensitive to single-pixel UI.
- **Show HUD mask (debug)** draws the detected mask instead of the graded
  frame: red = text/icon, green = spatial mask, blue = edge band.

### Fixes

- Removed a duplicate settings reload from lazy standalone-menu init; it could
  overwrite live changes with stale INI values.

## CameraFilters v2.1.1

Small bug-fix and UX update over v2.1.0.

### Fixes

- **Preset crossfade vs manual edits**: touching a slider now cancels the
  remaining ~220 ms animation, so the value you drag stays.
- **Reset all** cancels the crossfade, clears the guard warning and resets the
  preset selection to Default in both menus.
- **Preset labels are generated from `presets.h` + i18n keys**, so adding a
  preset cannot read past a hand-written array or drift between the standalone
  menu and the OptiScaler tab.
- **Vulkan status** only counts a frame after `vkQueueSubmit` succeeds.
- **D3D11 MSAA** skip is logged once, so the red status line has a concrete
  reason in the log.

## CameraFilters v2.1.0

Quality-of-life and stability update over v2.0.5.

### New

- **Vivid / 鲜艳 preset** plus a full retune of every preset against the
  current slider easing. The presets now sit at gentle, balanced effective
  values: Warm 1.06 contrast / 1.11 saturation, Cool 1.07 / 1.08, Vivid
  1.15 / 1.35, Vintage 0.94 / 0.78, Black & White 1.14 contrast.
- **Runtime status line** under **Enable filters**: the menu now says whether
  the filter is running, off, waiting for the swapchain / first filtered frame,
  or has a failed pipeline.
- **Per-game HDR settings**: paper white and peak nits are stored in the
  `[Games]` section (`<game exe>.HdrPaperWhite`), so one ASI shared between
  games does not leak HDR tuning.

### Fixes / hardening

- **Log rotation**: `CameraFilters.log` rotates to `.old` at 8 MB.
- **INI backup**: `CameraFilters.ini` is copied to `.bak` at startup.
- **Shared preset table**: `presets.h` is the single source for both menus.
- **Vulkan crash guard**: Vulkan now matches the D3D11/D3D12 guard policy.
- Docs updated (20 tests, 60-frame guard, 13-tap HUD mask, current presets).

## CameraFilters v2.0.5

Bug-fix pass over v2.0.4.

### Fixes

- **Loader-lock safety**: `OptiPluginInit` / `InitializeASI` no longer read the
  INI or open the log while OptiScaler holds the loader lock. The saved
  language, `StandaloneMenu` override and diagnostic lines are applied on the
  install worker / render thread instead.
- **HDR peak nits applies immediately**: a manual `HdrPeakNits` value is read
  from the live settings every frame; `0` still uses the display query.
- **D3D12 crash guard**: only frames that actually drew count toward the
  60-frame guard, matching D3D11.
- Added `tests/test_tuning` to lock the contrast/saturation/exposure mappings
  (20 offline tests total).

## CameraFilters v2.0.4

Restores the style presets and gives the color sliders useful travel again.

### Sliders

- **Contrast** now covers `0.60..1.40` (was `0.90..1.10`).
- **Saturation** now reaches `1.75` (was `1.50`), and desaturation is 1:1 again
  (`0.75` is `0.75`).
- Both are still scaled, so small drags do not crush the image, but presets and
  manual tweaks are clearly visible again.

### Presets

- **Warm / 暖阳** — golden-hour warmth, slightly lifted exposure, soft vignette.
- **Cool / 冷调** — blue-hour coolness, a touch of teal, crisp detail.
- **Vintage / 复古** — faded film look: warm, desaturated, stronger vignette and
  grain.
- **Black & White / 黑白** — grayscale with a contrast lift and light grain.

The presets use ordinary slider values tuned against the current mapping, so the
sliders show exactly what is applied and the picture updates live. The old
"Cinematic" preset was intentionally left out, so it cannot be confused with the
game's own cinematic mode.

## CameraFilters v2.0.3

Hotfix over **v2.0.2**.

### Fixes

**Tab disappeared after updating from 2.0.0**

- v2.0.2 passed a localized (CJK) sidebar label to OptiScaler. On some
  OptiScaler builds the tab header is drawn with a font that has no CJK glyphs,
  so the label rendered blank and the tab could not be clicked; users reported
  that all options were gone while the old 2.0.0 build still showed them.
- The registered tab **name and description are ASCII again**
  (`Camera Filters`). The tab content is still localized.
- `TextColored` is now checked with `OPTI_API_HAS`, so a plugin API struct that
  ends before that field is never read past its end.

**Filter started disabled after a normal exit (crash-guard false positive)**

- `FilterGuard` is now cleared after **60** filtered frames instead of 300,
  immediately when the user turns the filter off, and on an explicit unload.
- Re-enabling resets the stable flag and frame counter, so the guard clears
  again after 60 frames.
- The tab and the standalone menu show an orange warning when the guard turned
  the filter off; the warning disappears after re-enabling.
- The saved UI language is read before `RegisterTab`, so the tab content agrees
  with the INI instead of the default Auto language.

## CameraFilters v2.0.2

Bug-fix + performance update over **v2.0.1**. It includes the single-pass merge
from 2.0.1 plus the fixes below, so 2.0.2 replaces 2.0.1.

### Fixes

**OptiScaler tab missing with `dxgi` / `winmm` injection**

- With the `dxgi`/`winmm` proxies, OptiScaler loads ASI plugins from its own
  `DllMain` while the loader lock is held. `OptiPluginInit` used to read INIs,
  wait for the hook worker and install hooks *before* registering the tab; if
  that path crashed, OptiScaler's SEH discarded the pending tab
  (`Crashed in OptiPluginInit, its tabs are removed`) and the tab never appeared.
- `OptiPluginInit` is now loader-lock safe: it schedules the worker and registers
  the tab immediately, with no file I/O or waiting. Verified in-game with the
  `winmm` proxy (Neverness To Everness) and `dxgi` (Wuthering Waves).

**Tab discoverability**

- The sidebar label is localized: `Camera Filters` / **相机滤镜** /
  `カメラフィルター`.
- The host module path is logged once (`opti_menu: host module: ...`), which
  identifies the OptiScaler build.
- New `StandaloneMenu=1` fallback: keeps the F12 overlay available even when the
  OptiScaler tab registered, for OptiScaler builds/menus that do not render
  plugin tabs.

**Paper white direction was inverted**

- Higher paper white is now brighter (203 = neutral). Native HDR uses
  `sqrt(paperWhite/203)`; SDR-in-HDR maps SDR white directly to paper white.
- `pixels_hdr-paper`: paper 400 -> ~0.5435 PQ (was ~0.4744).

**HDR black point was too sensitive**

- `TuneHdrBlack` is now 0.15x (`0..0.1` -> `0..0.015`), so the whole slider is
  very gentle. Default is still 0.

### Performance

- Exposure/temperature/tint `exp2` gains are precomputed in `FillCB`, removing
  4 `exp2` calls per pixel from the grade pass.
- Neverness To Everness (D3D12 HDR10, merged single-pass, Saturation 1.1 /
  Contrast 1.3 / Sharpen 0.2): ~184.5 FPS with HUD protection, ~185.3 without
  (was ~181.6 before the gains).

### Verification

- **19/19 offline tests pass** (`tools\run_tests.bat`).
- GitHub Actions: `main` and `v2.0.2` builds are green.
- Neverness To Everness: tab registered with the `winmm` proxy, merged path
  active, `D3D12 filter stable after 300 frames`.
- Wuthering Waves: `dxgi` proxy, `OptiPluginInit done`.

### Install

1. OptiScaler **v0.9.5+** or a nightly built after **2026-11-03**.
2. Copy `CameraFilters.asi` to `<game>\OptiScaler\plugins\`.
3. In `OptiScaler.ini`:
   ```ini
   [Plugins]
   LoadAsiPlugins=true
   ```
4. Remove any old `CameraFilters.asi` from the game root.
5. Press **Insert → PLUGINS → Camera Filters** (left sidebar, bottom).

If the tab still does not appear on a specific OptiScaler build, add
`StandaloneMenu=1` to `CameraFilters.ini` and press **F12**.

### Known limitations

- The merged path is D3D11/D3D12 only; Vulkan stays two-pass.
- Bloom, LUT, AutoHDR and HDR local tone keep the two-pass pipeline.
- UI/HUD exclusion is a screen-space heuristic (OptiScaler's plugin API does not
  expose a HUD-less buffer or UI mask).

### SHA-256

```
CameraFilters.asi               9D798DCB48916010A4524BF6622C93B8AE0769DD9C73DE88B752D5DD3B539F6A
CameraFilters-v2.0.2-win64.zip  513CDC78D632DB646D600E8665477933F2050B4A93FE0D7113B6C661E634FBCA
```

See `README.md`, `docs/AUTOHDR.md` and `docs/PERFORMANCE.md` for details.
