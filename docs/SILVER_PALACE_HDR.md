# 白银之城（Silver Palace）RenoDX UE Extended 实验包（5.0.0-beta.10）

## 这是什么

`profiles\Profiles\silverpalace\` 是 **RenoDX UE Extended 实验移植包**（`verified=false`，仅离线/WARP 与本机启动快速验证，尚无完整游戏内验证）：

- 适配目标：`SilverPalaceClient-Win64-Shipping.exe`（Unreal Engine 5.4，DX12）。
- 上游：RenoDX 的 **Unreal Engine（UE Extended）通用插件**，`clshortfuse/renodx` 提交 `bfdb52d3c75a943690ab8eb9e6716bc2ed509492` 的 `src/games/unrealengine`（`RenoDX for Unreal Engine`，MIT 许可）。
- 配置文件 `profile.json` 由 `tools/build_ue_extended.py` 生成：把上游 `lutbuilders/sm6` 的 94 个着色器（76 个 `ps_6_6` + 7 个 `ps_6_0` + 11 个 `cs_6_6`）用默认 UE Extended 常量（`ShaderInjectData`：RenoDRT、peak 1000、game 203、hue correction 100 等）烘焙编译为 `.cso`；另外编译 1 个白银之城本地替换着色器 `tools/ue_extended_local/lutbuilder_0x24132875.ps_6_6.hlsl`（游戏实际 LUT Builder 的 DXIL→HLSL 机械转写 + RenoDX 注入，见下节）。最终写入 **95 条** `ps`/`cs` 替换规则（84 PS + 11 CS）与 1 条 32×32×32 3D LUT 资源升级规则。
- 只移植了 SM6 规则；上游的 SM5（`ps_5_x`/`cs_5_x`）与各游戏 `games/` 专属规则未包含。

## 四个实现块（beta.5 起，beta.6/7 修正）

1. **SM6 PS LUT 替换**：`src/game_hdr_d3d12.cpp` 在 `CreateGraphicsPipelineState` 与 `ID3D12Device2::CreatePipelineState`（stream）捕获 PS，CRC32 命中 `ue_lut_<HASH>` 规则后创建替换 PSO，`SetPipelineState`/`Draw*` 时临时切换到替换 PSO，画完恢复原 PSO。替换失败回退原 PSO 并计入 fallback。
2. **CS Hook**：Hook `CreateComputePipelineState`、stream 里的 `CS` 子对象，以及 `ID3D12GraphicsCommandList::Dispatch`。命中的 Compute Shader（LUT Builder 的 11 个 `cs_6_6`）在 `Dispatch` 时临时换成替换 PSO，结束后恢复；图形 Draw 不会误用 CS 替换。
3. **3D LUT → FP16 升级**（beta.7 修正）：只升级 **32×32×32 的 `R10G10B10A2_UNORM` 3D LUT 纹理**为 `R16G16B16A16_FLOAT`（上游通用 UE Extended 的目标），并重映射该资源的 SRV/UAV 视图（3D 维度）。**不再**升级 2D 的 BGRA8/R10G10B10A2 RenderTarget，也不改写 PSO 的 RTV 格式——原因见下方“beta.6 闪退排查”。
4. **Swapchain Proxy**（beta.7 修正）：Hook `IDXGISwapChain::GetBuffer`，游戏拿到一个与真实交换链 backbuffer **相同尺寸、相同格式**（如 `R10G10B10A2_UNORM`）的代理纹理（在该交换链自己的 `ID3D12Device` 上创建），不做任何格式改写；CameraFilters 的 D3D12 present pass 通过线程局部 bypass 取真实 backbuffer 作输出 RTV、读代理作输入 SRV（按 SDR gamma 输入处理），执行 SDR→HDR10（RenoDRT）后写入真实交换链。`ResizeBuffers/ResizeBuffers1` 与交换链销毁时释放代理缓存。

其它修复：`ID3D12Device::CreateUnorderedAccessView` Hook 缺少 `pCounterResource` 参数导致的 ABI 错位（beta.5 修复）。

## beta.6 闪退排查结论（beta.7 已修）

- 现象：beta.6 启动约 4–5 秒后闪退；`CameraFilters.log` 停在 `D3D12 secondary swap chain ignored...`，没有任何 `UE proxy backbuffer` 或 Present 记录。
- UE 崩溃目录 `SilverPalace\Saved\Crashes\UECC-*\CrashContext.runtime-xml` 三次记录完全一致：
  `Fatal error: D3D12Util.cpp:1077 hr failed at D3D12CommandList.cpp:268 with error E_INVALIDARG`
  —— UE 5.4 的 `D3D12CommandList.cpp:268` 是异步 **`CopyCommandList->Close()`** 失败：命令列表里记录了非法拷贝命令。
- 根因：beta.6 把 UE 的 **所有** 2D `BGRA8/R10G10B10A2` RenderTarget 都换成 FP16，并把所有同格式 PSO 的 RTV 格式改写为 FP16。UE 会在 CopyCommandList 里把已升级的 FP16 目标与未升级的 BGRA8/R10 资源/缓冲互相拷贝（行距、格式、PSO RTV 对不上），于是 `Close()` 返回 `E_INVALIDARG` 并触发 UE Fatal error。RenoDX 上游靠资源/视图克隆保证一致；本移植没有实现克隆，不能全局升级 2D RT。
- 修复：把资源规则收窄为仅 32³ 3D LUT（不参与 2D RTV/拷贝管线）；代理保持真实格式；CameraFilters 自己的渲染器加线程局部 bypass，其 PSO/RT/视图不受 UE 规则影响；`CreateCommittedResource/CreatePlacedResource` 升级失败时自动回退原格式并写日志（不会因规则导致创建失败）；另加 `UeReplace/UeUpgrade/UeProxy` 三个 ini 开关便于排查。
- 修复后用真实游戏 exe 直接启动（会因缺少启动器登录在约 13 秒后自行优雅退出，足以覆盖启动阶段）反复验证：不再闪退（退出码 0，无新 UE 崩溃目录），日志到达 `first Present1 intercepted`、`D3D12 pipeline ready (fmt=24 internal=10 ...)`、`HDR output: HDR10 PQ`、`first DX12 PSO captured (ps=... stream)`、`capture pso=197 ps=182 hashMatches=0 formatRejected=0 replaced=0 draws=0 stream=140(parseFail=0) library=1(loads=0)`；`D3D12 filter stable after 60 frames; crash guard cleared`。

## LUT Builder 捕获 / shader dump（beta.8）

beta.7 的完整会话日志显示：运行时、代理、3D LUT 升级、HDR10 输出都正常，但全程 `hashMatches=0`（21,237 个 PSO / 13,442 个不同着色器），即上游 94 条 LUT Builder 规则没有一个匹配白银之城（UE 5.4.1）的着色器。要为它生成自己的规则，需要抓到游戏实际使用的 LUT Builder 着色器，beta.8 增加了诊断转储（默认关闭，排查时在 `CameraFilters.ini` 加 `UeDump=1` 开启）：

- 目录：`<游戏 exe 目录>\CameraFilters_uedump\`（与 `CameraFilters.log` 同目录）
  - `cs_<CRC32>.cso`：每个**唯一的 Compute Shader** 的原始字节码（DXBC/DXIL 容器，最多 2000 个）；
  - `index.txt`：CS 索引，每行 `crc=<CRC32> size=<字节> source=legacy|stream file=cs_<CRC32>.cso written=1`；
  - `dispatch.txt`：每个 CS 第一次被 `Dispatch` 时追加 `crc=<CRC32> groups=<x>,<y>,<z> t=<毫秒，相对运行时初始化>`；
  - `ps_all.bin` + `ps_index.txt`：**所有单一 RTV（RTV ≤ 1）的唯一 Pixel Shader** 的字节码（`ps_all.bin` 为连续记录：`uint32 crc, uint32 size, bytes`；`ps_index.txt` 每行 `crc=.. size=.. source=..`，上限约 512 MB）。LUT Builder 用单 RTV 画进 3D LUT，所以只保留单 RTV 的 PS 就能覆盖它并把体积压到可接受范围；
  - `lutdraw.txt`：当一次 Draw 绑定的 RTV 正是升级后的 32³ LUT 资源时记录 `crc=<PS CRC32> t=<毫秒>`。
- 实测（beta.8，UE 5.4.1 白银之城）：启动阶段升级后的 LUT 资源上先出现 `RTV view` 再出现 `SRV view`，没有 `UAV view` → 该引擎版本是用 **Pixel Shader 画进 3D LUT（RTV）**，不是 Compute UAV，所以增加了 PS 转储与 LUT RTV 绑定追踪（`OMSetRenderTargets` + `CopyDescriptorsSimple` 传播句柄）。
- `CameraFilters.log` 新增对应标记（`UeDump=1` 时）：
  - `gamehdr: UE Extended options replace=.. upgrade=.. proxy=.. dump=1`；
  - `gamehdr: cs dispatch crc=XXXXXXXX groups=x,y,z t=..`（与 `dispatch.txt` 同步）；
  - `gamehdr: PS draw into 3D LUT volume crc=XXXXXXXX t=..`（与 `lutdraw.txt` 同步，即 LUT Builder 的 PS 候选）；
  - `gamehdr: UAV/SRV/RTV view created on upgraded 3D LUT volume`：哪一种视图绑定到了升级后的 32³ LUT 资源上；
  - `gamehdr: LUT RTV descriptor copied to 0x...`：UE 把 LUT RTV 描述符拷贝到其它堆时同步追踪；
  - `resource_upgrade: committed/placed ... (32x32 depth=32 dim=4 flags=0x..)`：LUT 资源的创建标志。
- 用途：拿到 `lutdraw.txt` 里的 PS CRC 后，从 `ps_all.bin` 按 `crc/size` 取出对应字节码（`dxc -dumpbin` 可反汇编并看到 Resource Bindings），再按 RenoDX 方式反编译/替换并写入 `profile.json`。
- 注意：`Draw*` Hook 在 beta.8 之前只有存在生效的替换规则（`g_activeReplacements>0`）时才进入 `DrawWithReplacement`，因此 `hashMatches=0` 时 `lutdraw.txt` 曾为空；现已改为只要 `UeDump` 开启就继续走诊断路径。另外 D3D12 的 `ID3D12GraphicsCommandList` **没有** `OMSetRenderTargetsAndUnorderedAccessViews`（那是 D3D11 的方法），47 号槽位是 `ClearDepthStencilView`，不要 Hook 47 号槽位。

### 捕获结果与本地规则（beta.8）

- `lutdraw.txt` 在启动阶段（约 4.8 s）记录到**唯一**一个画进 3D LUT 的 PS：`crc=24132875`（`ps_24132875.cso`，12,596 字节，`source=stream`）。从 `ps_all.bin` 提取并用 `dxc -dumpbin` 分析：
  - 输入签名 `TEXCOORD0 xy` / `SV_Position` / `SV_RenderTargetArrayIndex`，输出 `SV_Target`；
  - 绑定 `cb0`（740 字节 `_RootShaderParams`）与 `cb1`（324 字节 `FWorkingColorSpaceConstants`），无纹理/采样器；
  - 即 UE 5.4.1 的标准 LUT Builder（`LUTSize` 在 `c0[36].x`、`OutputGamut` 在 `c0[46].x`，`ColorSaturation..Offset` 在 `c0[15..34]`，多了一段 `c0[35]` 的后置饱和度/对比度/增益，之后是 BlueCorrection、两种色调映射分支、ACES 1.3 色域压缩、`MappingPolynomial/OverlayColor/InverseGamma` 与 sRGB 输出）。
- 新增本地替换源 `tools/ue_extended_local/lutbuilder_0x24132875.ps_6_6.hlsl`：由 `ps_24132875` 的 DXIL IR **机械转写**为等价 HLSL（状态机 CFG，保持原指令语义与常量），并在标准位置注入 `SetUngradedAP1(...)`（WCS_ToAP1 后）、`SetUntonemappedAP1(...)`（调色后、BlueCorrection 前）、`SetTonemappedAP1(...)`（最终 BlueCorrection 后）、`if (RENODX_TONE_MAP_TYPE != 0) return GenerateOutput(...)`（`InverseGamma` 幂运算后，与原 `Generic UE 5.3` 规则一致）。`tools/build_ue_extended.py` 会把它并入 `lutbuilders/sm6` 一起烘焙编译为 `shaders\24132875.cso`（27,336 字节），写入规则 `ue_lut_24132875`（`crc32:24132875`，`source=local`）。
- 这样默认启动后只要游戏创建/绘制该 LUT Builder PSO，运行时就会命中规则、临时切换到替换 PSO，日志出现 `matched DX12 stream ps ue_lut_24132875 ...` 与 `PS draw into 3D LUT volume crc=24132875`，LUT 内容改由 RenoDX 的 `GenerateOutput` 生成。
- 说明：该规则仍属实验性（`verified=false`）：转写后未与原着色器做逐像素对比（仅保证 IR 级等价），且白银之城这份 LUT Builder 没有 `OutputDevice` 字段、始终生成 SDR/OutputGamut 编码的 LUT，最终 HDR10 输出仍依赖 CameraFilters 的 present pass（SDR→HDR10 RenoDRT），不是上游的 HDR LUT 路径；实际观感与 LUT 命中需完整游戏会话验证。

## 使用体验与运行修复（beta.9）

- **滤镜总开关真正生效**：此前白银之城的代理 backbuffer 一直在被 present pass 处理，关掉“启用相机滤镜”后画面仍是滤镜后的样子。现在关闭滤镜（或按住 F10 对比）时，UE 着色器替换与 3D LUT 资源升级立即停用（游戏恢复原版 LUT/画面），present pass 只把游戏渲染到的代理缓冲**原样拷贝**到真实交换链缓冲并恢复游戏自己的色彩空间；重新勾选后重新武装替换。代理缓冲本身保持存活，避免游戏缓存的 backbuffer 指针失效。
- **对比度更平滑**：面板与 `settings.json` 仍显示/保存 0–2（1 = 中性），但实际应用到画面的对比度被平滑到 **0–1.5**：小于 1 的部分不变，大于 1 的部分以半速变化（例如面板 1.5 → 实际 1.25，面板 2.0 → 实际 1.5），不再过分敏感。
- **参数按工作模式互斥显示**：
  - 选“通用 HDR”时只显示通用 HDR 控件（输出编码、纸白、峰值、局部色调映射等），隐藏 RenoDX HDR 的适配包参数；
  - 选“RenoDX HDR”（原“游戏级 HDR”）时只显示适配包参数（色调映射器、峰值/游戏/UI 亮度、高光保留、曝光、对比度、饱和度、高光、阴影），隐藏通用 HDR 控件；
  - 选“原生 HDR/SDR”时两组参数都隐藏，只显示原生模式说明。
- **重命名**：“游戏级 HDR” → **RenoDX HDR**；“原生 HDR” → **原生 HDR/SDR**。
- **RenoDX HDR 参数增加“重置”与“？”**：每个适配包参数（含色调映射器下拉框）右侧都有单独的重置按钮和“？”悬停帮助，重置只恢复该参数到适配包内置默认值；底部仍有“重置适配包参数”一键重置全部。
- **原生 HDR/SDR 行为与说明**：该模式保留游戏自身输出。**只有游戏本身支持并已开启 HDR 时才输出 HDR；否则保持 SDR（本模式不会把 SDR 游戏强制转成 HDR）**。白银之城在本机为 SDR 输出：选原生 HDR/SDR 时日志为 `HDR output: SDR ...`，画面不再强制套 HDR10 PQ；若游戏自身声明了 PQ/scRGB 输出则保持其 HDR 输出。色彩、LUT、特效滤镜仍可叠加（建议用“启用相机滤镜”总开关整体关闭）。
- **修复切换到通用 HDR / 原生 HDR/SDR 后画面卡死与鼠标拖影**：原因是游戏通过 `GetBuffer` 拿到了代理 backbuffer 并缓存，但切到通用/原生模式后旧逻辑让 `ProxyActive()` 变回 false，新的 `GetBuffer` 返回真实 backbuffer，而 present pass 仍在读取不再更新的旧代理缓冲（画面冻结，桌面光标留下拖影）。现在只要某个交换链已经拿到过代理缓冲，`GetBuffer` 就**持续返回这些代理缓冲**（直到 `ResizeBuffers`/交换链销毁才释放）；同时三种模式下的 present pass 都从代理读取：RenoDX HDR 走 RenoDX 调色，通用 HDR 走通用 HDR 管线，原生 HDR/SDR 在需要时只做原样直通或仅应用用户色彩滤镜。这样在游戏内来回切换模式不再冻结/拖影，切回 RenoDX HDR 立即恢复。
- 说明：UE 运行时仍需**首次启动**时处于“自动”或“RenoDX HDR”才会安装（用于替换 LUT Builder 与创建代理）；一旦安装，游戏内可自由切换三种模式。若启动时就选“通用 HDR”或“原生 HDR/SDR”，则全程不安装 UE Hook（想用 RenoDX HDR 需重启游戏并把处理方式改回自动/RenoDX HDR）。

### beta.10：修复 RenoDX HDR 面板误报“回退中，暂无替换绘制”

- 现象：进入游戏后打开面板，处理方式是 RenoDX HDR、滤镜运行中、`PSO 3 / 绘制 4`、捕获状态也是“替换已生效（已重定向绘制）”，但当前路径显示“回退中，暂无替换绘制”、模式原因显示“等待匹配的 DX12 绘制”。
- 原因：白银之城的 LUT Builder 只在启动/重建 LUT 时绘制（不是每帧绘制），而 `ReportRuntimeStats` 每帧都用“本帧 `drawDelta > 0`”覆盖 `g_frameReplaced`；LUT 画完后所有帧 `drawDelta = 0`，诊断状态就被清成 false，UI 于是误判回退。并不是替换真的失效（启动日志里 `ue_lut_24132875` 命中、重定向绘制和 LUT 升级都已发生）。
- 修复：新增 `ReportUeReplacementState(active)`：只要 UE 替换处于武装状态，且历史上已经发生过重定向绘制（`g_drawsRedirected > 0`），`g_frameReplaced` 在无绘制帧中保持为 true；关闭滤镜总开关或切到通用/原生模式时（`active=false`）立即变回 false，重新启用后立即恢复 active，面板路径/模式原因/捕获状态重新一致。鸣潮/旧运行时仍按每帧 `drawDelta` 更新，不受影响。
- 说明：如果关闭滤镜或停留在通用/原生模式期间游戏恰好重建了 LUT（例如切场景/读图），重建时使用的是原版 LUT Builder；切回 RenoDX HDR 后需要等游戏下次重建 LUT 才会重新写入 RenoDX LUT（present pass 的适配包色调映射设置仍会立即生效）。正常情况下在游戏内开关滤镜/切换模式不会触发 LUT 重建，切回后立即恢复。

## 如何启用（进去就能用）

1. 安装：把 `CameraFilters.asi` 放入 `OptiScaler\plugins\`，把整个 `Profiles\silverpalace\`（含 `shaders\*.cso`）放到 `OptiScaler\plugins\CameraFilters\Profiles\silverpalace\`（压缩包解压到 `OptiScaler\plugins\` 即可）。
2. **默认即可**：`HdrWorkMode` 不写或为 `0`（自动）/ `2`（RenoDX HDR）时，白银之城都会在启动时启用 UE Extended 运行时。`1`（通用 HDR）与 `3`（原生 HDR/SDR）在启动时不安装 UE 运行时（保持无 Hook 对照）；若运行时已启动，之后在游戏内切换 `HdrWorkMode` 无需重启即可生效（代理缓冲保持存活）。
3. 需要 **Windows HDR 已开启**，UE 才会创建 10 位交换链（`R10G10B10A2_UNORM`，日志 `fmt=24`），present pass 才能输出 HDR10 PQ。若交换链是 8 位，present pass 仍会把代理画面写到真实缓冲，但只能输出 SDR。
4. 建议移走其它 Present Hook/超分工具（如 `dlssnr-amd.asi`）；检测到 ReShade/RenoDX 或其它 HDR 工具时 UE 运行时不会启动。

### 排查开关（CameraFilters.ini 的 `[CameraFilters]` 节，可选）

| 键 | 默认 | 说明 |
| --- | --- | --- |
| `UeReplace` | 1 | 0 = 不安装 LUT Builder 的 PS/CS 替换 Hook（只读日志/代理） |
| `UeUpgrade` | 1 | 0 = 关闭 32³ 3D LUT 的 FP16 升级与视图重映射 |
| `UeProxy` | 1 | 0 = 不接管 `GetBuffer`（游戏直接写真实交换链，present pass 原地处理） |
| `UeDump` | 0 | 1 = 写 `CameraFilters_uedump` 的 CS/PS 字节码、dispatch、LUT draw 转储（排查用，完整会话可能写到几百 MB） |

修改后需重启游戏；日志会打印 `gamehdr: UE Extended options replace=%d upgrade=%d proxy=%d`。

## 参数（RenoDX HDR 面板）

| 参数 | 范围 | 默认 | 说明 |
| --- | --- | --- | --- |
| Tone Mapper | None / ACES / RenoDRT / Reinhard | RenoDRT (3) | 映射到 `ToneCurve` |
| Peak Brightness | 48–4000 nits | 1000 | `HdrPeakNits` |
| Game Brightness | 48–500 nits | 203 | `HdrPaperWhite` |
| Highlight Preservation | 0–100% | 100 | RenoDRT `HueCorrection` |
| Exposure (x) | 0.25–4.0 | 1.00 | 线性倍率，映射到曝光档位 `log2(x)`（±2 档） |
| Contrast | **0–2，1 = 中性**，步进 0.01 | 1.00 | 实际应用值平滑到 **0–1.5**（>1 部分半速：面板 1.5 → 1.25，2.0 → 1.5；旧版 0–100 刻度已废弃） |
| Saturation | **0–2，1 = 中性**，步进 0.01 | 1.00 | 1:1 映射到 `s.saturation` |
| Highlights | **0–2，1 = 中性**，步进 0.01 | 1.00 | `s.highlights = value - 1`（-1..+1） |
| Shadows | **0–2，1 = 中性**，步进 0.01 | 1.00 | `s.shadows = value - 1`（-1..+1） |

- 所有 9 个参数直接在 Game HDR 面板显示，并有**始终可见的“重置适配包参数”按钮**（在通用/游戏级/原生 HDR 下都可点击）。
- **旧 settings.json 自动迁移**：beta.5 及更早保存的 `colorGradeContrast/Saturation/Highlights/Shadows` 若大于 2（旧 0–100 刻度，50 = 中性），读取时自动乘以 0.02（50→1.0、100→2.0），再夹到 0–2；`Reset profile values` 重置为默认 1.0。每个 RenoDX HDR 参数右侧都有单独的重置按钮与“？”帮助。
- 白银之城的 present pass 只应用上述配置参数 + 用户自己的颜色页滤镜；CameraFilters 通用的 SDR→HDR 额外增强（`HdrBoost`、`GamutExpand`、`HdrLocal`、`HdrBlack`、`AutoHdrStrength`）在白银之城配置下会被中和为中性（`HdrBoost=1`、其余 0），避免与 RenoDRT 叠加造成过对比/过饱和。若想恢复这些增强，请切换到通用 HDR（此时不安装 UE 运行时）。

## 界面中文与诊断

- 模式名称（自动 / 通用 HDR / 游戏级 HDR / 原生 HDR）、当前路径、捕获状态、诊断行、适配包标题与参数标签均有简体中文/日文（需要 OptiScaler 加载 CJK 字体，否则按原设计回退英文）。

## 关于日志里的 `hashMatches`

beta.7 的完整会话里 `hashMatches=0`：上游 94 条 LUT Builder 规则（来自其它 UE 游戏）都不匹配白银之城。beta.8 根据 `lutdraw.txt` 找到并加入了本地规则 `crc32:24132875`（`ue_lut_24132875`）；启动阶段应当能看到 `hashMatches>=1`、`matched DX12 stream ps ue_lut_24132875` 以及 `PS draw into 3D LUT volume crc=24132875`。若完整会话中仍为 0，把 `CameraFilters.log` 和 `CameraFilters_uedump\lutdraw.txt` 发来即可继续排查。

## 已在本机验证的内容（离线 + 启动快速验证）

- `tools\run_tests.bat`：`test_hdr_system` 校验 95 条规则（84 PS + 11 CS，其中含 `crc32:24132875`）、1 条 32³ 3D LUT 规则（dimension=3、32×32、非 ignore_size）、新参数范围、对比度平滑映射（1.5→1.25、2→1.5、0.5→0.5）与原生 SDR 不强制 HDR；`test_ue_extended`（WARP D3D12）：
  - 3D 规则不参与 `RemapPsoRtvFormat`（BGRA8/R10 2D 格式保持原样）；32³ 3D R10 → FP16 命中，16³ 3D、2560×1440 2D R10、BGRA8 均不命中；合成的 2D 族规则仍能正确触发 RTV 重映射（保留给未来的资源/视图克隆升级）；
  - 真实 Hook：只有 32³ 3D LUT 升级为 FP16，2D BGRA8_TYPELESS/BGRA8_UNORM/R10G10B10A2 RT 保持原格式；3D UAV 视图重映射；代理与真实 backbuffer 同格式、视图不被重映射；合成 PS/CS 规则替换、Dispatch、诊断计数、Auto 模式武装、旧设置迁移、0–2 映射与高光增强中和、模式切换；
  - beta.9：代理缓冲存在时切换通用/原生模式 `ProxyActive()` 保持为真（不再让游戏拿到真实 backbuffer 而 present 读旧代理）；关闭滤镜总开关会停用 UE 替换与资源升级（重新开启后恢复）；
  - shader dump：合成 CS 的 `cs_<CRC>.cso` 内容与字节码一致、`index.txt` 与 `dispatch.txt`（groups=1,1,1）正确写入；PS 转储与 `ps_index.txt`/`ps_all.bin` 字节一致。LUT RTV 绑定的 Draw 写入 `lutdraw.txt` 在真实游戏直接启动中验证（启动约 4.8 s 记录到 `crc=24132875 t=4750`）。
- 真实游戏完整会话（beta.7，约 13.6 分钟、817 s）稳定运行、无崩溃，`3D LUT → FP16` 升级与 `HDR10 PQ` 输出正常，`hashMatches=0`；beta.8 捕获确认 LUT Builder 为单 RTV PS `crc32:24132875` 并加入本地替换规则，直接启动测试无崩溃（完整游戏内命中与观感待验证）。

## 尚未验证 / 已知差异与限制

- **没有完整真实游戏内验证**（`verified=false`）：beta.8 的本地 LUT Builder 规则 `ue_lut_24132875` 由 DXIL 机械转写而来，未做逐像素对比，也尚未在完整游戏会话中确认观感、是否持续命中、FG/DLSS-NR 同开时的表现。
- **最终色彩一致性是近似**：用 CameraFilters 的 SDR→HDR10（RenoDRT）present pass 代替上游 `SwapChainPass`，代理输入按 gamma 编码 SDR 处理。
- **常量是烘焙的**：没有做上游 `b13, space50` `ShaderInjectData` 动态注入。
- **只含 SM6 规则**；没有实现 RenoDX 的资源/视图克隆，因此不能安全升级 2D BGRA8/R10 RenderTarget（这是 beta.6 闪退的根因）。
- **代理与原交换链耦合**：FG 多交换链、8 位交换链、运行中切换模式等边缘情况需实机确认。

## 上游与致谢

- **RenoDX**（<https://github.com/clshortfuse/renodx>，MIT）：`src/games/unrealengine` 通用 UE Extended 适配与 `lutbuilders/sm6` 着色器；作者 Carlos Lopez（clshortfuse）与 RenoDX 贡献者。
- **The Automatic**：CameraFilters 3.1.2 评审与 PR #1。
- **Codex**：CameraFilters 路线图评审。
- 社区参考：`ItsTheSewerRat/rats-enhancer` 白银之城 RenoDX UE Extended 预设说明。

## 复现着色器构建

```bat
python tools\build_ue_extended.py <RenoDX 检出目录> <dxc.exe 路径>
```

脚本会校验 RenoDX 提交为 `bfdb52d3c75a943690ab8eb9e6716bc2ed509492`，把 `src/games/unrealengine` 与 `src/shaders` 复制到临时目录，在 `shared.h` 中把 `ShaderInjectData` 默认值烘焙为常量，再把 `tools/ue_extended_local/*.hlsl`（白银之城本地转写的 LUT Builder）复制进去，用 dxc 编译 `lutbuilders/sm6/*.hlsl`（SM6.2+ 加 `-enable-16bit-types`，`ps_6_0` 不加），输出 95 个 `.cso` 并更新 `profile.json`（含 0–2 刻度与 3D LUT 资源规则）。需要 DXC 与 Python 3；不修改上游检出。
