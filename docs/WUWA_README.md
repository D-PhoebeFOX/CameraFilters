# CameraFilters 5.0.0-beta.8 测试说明（鸣潮实验版）

《鸣潮》Windows DX12 游戏级 HDR 诊断增强实验版（本地测试包，未发布到 GitHub）。

## 压缩包内容

```
CameraFilters.asi                       主程序（替换旧 ASI）
CameraFilters\Profiles\                 配置包（含 wutheringwaves 实验包和 5 个原导入包）
README-WUWA.md                         本说明
docs\WUWA_EXPERIMENT.md                实验版技术说明与能力边界
tests\                                 测试源码（见文末）
CameraFilters.example.ini               示例配置
LICENSE / LICENSES\ / THIRD_PARTY\      许可与来源
SHA256SUMS.txt                          全部文件的 SHA-256
```

## 安装

1. 关闭游戏。
2. 备份 `OptiScaler\plugins\CameraFilters.asi`（如需回滚，直接换回备份即可）。
3. 将压缩包解压到游戏的 `OptiScaler\plugins\` 目录，确认最终存在：
   - `OptiScaler\plugins\CameraFilters.asi`
   - `OptiScaler\plugins\CameraFilters\Profiles\wutheringwaves\profile.json`
   - `OptiScaler\plugins\CameraFilters\Profiles\wutheringwaves\shaders\*.cso`（31 个）
4. 保留现有 `CameraFilters.ini`，确认：
   - `Enable=1`
   - `HdrWorkMode=2`（或在 Camera Filters 页 → HDR → 处理方式 → 游戏级 HDR）
   - 修改后重启游戏。
5. 开启 Windows HDR；游戏使用 DX12、SDR 输入和十位交换链；不要叠加 ReShade、RenoDX、Special K 等其他 HDR 工具。排查问题先关闭帧生成。

## 测试步骤

1. 启动游戏并进入可自由移动的实机场景（不要停在登录/加载界面）。
2. 打开 OptiScaler → Camera Filters → HDR，确认 Game HDR 面板显示：
   - 识别到 `wutheringwaves`（experimental, verified=0, tier=B）
   - 处理方式为 游戏级 HDR
   - 面板顶部出现 `DX12: <Status> | <格式>`（wuwa.2 新增）
3. 展开 `HDR diagnostics`，等待约 10 秒后截图，记录其中的：
   - `Rules / PSO replaced / Draws / Fallbacks`
   - `Capture: PSO ... | PS ... | Hash matches ... | Format rejected ... | Stream ... | Library ...`
   - `Status: ... | Detected format: ...`
   - `Last replacement error`（如有）
4. 在同一场景切换“通用 HDR”和“游戏级 HDR”对比天空、角色肤色、暗部、菜单/字幕、过场、切窗；如果屏幕发黑、UI 过亮或闪烁，切回通用 HDR 并重启游戏。
5. 退出游戏后，取游戏可执行文件旁 `CameraFilters.log` **最近一次启动**的段落（从 `CameraFilters 5.0.0-beta.8 loaded` 开始到文件末尾即可）。

## 新日志怎么看

启动状态行现在会输出实际选择：

```text
gamehdr: exe=Client-Win64-Shipping.exe detected=1 profile=wutheringwaves (...) usable_shaders=31/31 requested=Game HDR mode=Game HDR
```

如果这里出现 `requested=Game HDR`，说明启动时已正确读到游戏级 HDR 设置。

周期性捕获汇总（大约每 300 帧且数值变化时输出一次）：

```text
gamehdr: capture pso=... ps=... hashMatches=... formatRejected=... replaced=... draws=... stream=... library=... status="..." lastFormat=...
```

| 现象 | 含义 | 下一步 |
| --- | --- | --- |
| `pso=0` | Hook 安装后没有捕获到任何带像素着色器的 PSO | 可能是 Hook 时机过晚，或游戏从旧管线库/缓存加载；把日志发给开发者 |
| `pso>0, hashMatches=0` | 游戏实际像素着色器与上游 31 个哈希都不一致 | 需要按实际捕获到的 PS 哈希重新适配 |
| `hashMatches>0, formatRejected>0, replaced=0` | 哈希命中但目标格式不兼容 | 看 `lastFormat`（例如 `R8G8B8A8_UNORM`、`2 RTVs (...)`），下一步移植对应格式升级 |
| `hashMatches>0, replaced=0, formatRejected=0` | 替换 PSO 创建失败 | 看 `Last replacement error` |
| `replaced>0, draws=0` | 替换 PSO 已建立但未记录到重定向绘制 | 把日志发给开发者 |
| `draws>0` | 绘制已被重定向 | 对比画质并反馈视觉问题 |
| `library>0` 或 `CreatePipelineLibrary observed` | 游戏使用了管线库/PSO 缓存，已尝试处理 | 若仍 `pso=0`，说明库在 Hook 前创建 |

其它新增日志：

- `gamehdr: first DX12 PSO captured (ps=... bytes target=... source=...)`
- `gamehdr: first PS hash match <规则> (target=... source=...)`
- `gamehdr: PS hash match <规则> rejected: target format <格式> (...)`
- `gamehdr: matched DX12 PSO/stream <规则> (source=... target=... fp16=1)`
- `gamehdr: WuWa PQ replacement armed / disabled`

## 反馈模板

请附上：

1. `CameraFilters.log` 最近一次启动的完整段落；
2. 展开的 `HDR diagnostics` 截图或 `Log diagnostics` 输出；
3. 游戏版本 / 显卡 / 驱动版本 / 是否开启光追 / DLSS 或帧生成设置；
4. `Capture` 与 `Status` 两行的文字（可直接复制）。

## wuwa.3 / wuwa.2 相对 wuwa.1 的改动

- **wuwa.3**：Auto 模式启动时也会安装被动 DX12 运行时（不启用替换绘制），在菜单里切换到游戏级 HDR 立即生效，无需重启；通用/原生模式仍不安装 Hook。新增 `DX12 runtime not started` 日志与 `DX12 runtime not initialized (restart required)` 状态提示。
- 哈希匹配提前到目标格式过滤之前；格式不兼容时计数并记录实际格式，不再静默跳过。
- 新增 FP16 单目标路径：`R16G16B16A16_FLOAT` 与 `R10G10B10A2_UNORM` 一样允许替换（日志带 `fp16=1`）；RGBA8、多目标等仍拒绝并记录。
- 新增 PSO 捕获 / 唯一 PS / 哈希命中 / 格式拒绝 / 流式 / Pipeline Library 统计与日志。
- 新增 `ID3D12Device1::CreatePipelineLibrary` 与 `ID3D12PipelineLibrary::LoadGraphicsPipeline` Hook。
- 修复启动日志固定显示 `Universal HDR` 的问题，改为输出 `requested=... mode=...`。
- 菜单和 `Log diagnostics` 增加 `Capture`、`Status`、`Detected format`。

## 最新鸣潮日志结论（wuwa.3）

实测启动日志显示运行时已正常安装并工作：

```text
gamehdr: hook ID3D12Device::CreateGraphicsPipelineState ... ID3D12Device1::CreatePipelineLibrary
gamehdr: DX12 runtime initialized (shaderRules=31 compiled=31 ...)
gamehdr: first DX12 PSO captured (ps=184144 bytes target=R10G10B10A2_UNORM source=legacy)
gamehdr: WuWa PQ replacement armed
gamehdr: capture pso=29537 ps=12836 hashMatches=0 formatRejected=0 ... stream=31435 ... status="No shader hash match"
```

- 捕获与 Hook 时机正常（29537 个传统 PSO、31435 个流式 PSO、12836 个不同 PS 都看到了）；
- `hashMatches=0`：当前安装的《鸣潮》版本的实际像素着色器字节码 CRC32 与固定上游 RenoDX 适配的 31 个输出着色器哈希**全部不一致**（不是格式拒绝，也不是 Hook 没抓到）；
- 需要更新到匹配本机游戏版本的 RenoDX 输出着色器哈希/源码（上游目前只到 3_4/3_5 输出着色器）或从实际游戏导出输出 PS 后再制作替换；在此之前请使用通用 HDR。

## 滤镜控件在游戏级 / 原生 HDR 下不可调的问题（beta.4 已修）

此前界面在 `HdrWorkMode=3`（原生 HDR）或 `WuwaRequested(2)`（鸣潮游戏级 HDR）时直接 `return`/跳过整个 HDR 控件块，导致 HDR 页只剩说明文字。beta.4 改为始终显示 HDR 控件，并附模式提示：

- **原生 HDR**：为保留游戏自身 HDR，输出编码/纸白/峰值/提升等 HDR 控件会被跳过；颜色、LUT、锐化、Bloom 等滤镜在所有模式下都生效；
- **游戏级 HDR（鸣潮实验包）**：色调映射与 203/1000 尼特由替换着色器固定，因此 HDR 页的通用 HDR 控件会被覆盖（仍可调整，切回通用 HDR 后生效）；后处理滤镜用“调色与 LUT / 细节与镜头”等页；
- **游戏级 HDR（白银之城等仅设置配置包）**：HDR 面板里的 Tone Mapper / Peak / Game Brightness / Contrast / Saturation 等配置滑块直接生效。

## 启动闪退 / 残留进程

如果日志在 `target dll loaded: d3d12.dll (deferred inline hooking)` 附近结束，没有出现 `gamehdr: hook ...`、`gamehdr: DX12 runtime initialized`、`depth: ... hook installed` 或 `first Present intercepted`，说明游戏在进入 CameraFilters 的 DX12 运行时之前就退出了；这一阶段只装了启动用的 DXGI/D3D11 Hook（与 wuwa.1 相同）。

1. 任务管理器 → 详细信息，结束残留的 `Client-Win64-Shipping.exe` 以及名称含 `nr present` / `NvPresent` / `DLSS` 的进程（右键“打开文件所在的位置”确认来源），或重启电脑。
2. CameraFilters 不会创建任何子进程；`nr present` 字样通常来自 DLSS-NR / Neural Rendering Present 插件（如 `dlssnr-amd.asi`）或 NVIDIA Smooth Motion（`NvPresent64.dll`）。测试前关闭 DLSS-NR、Smooth Motion、NVIDIA 覆盖层及其他 Present Hook 工具。
3. 可先设置 `HdrWorkMode=1`（通用，不安装 Hook）验证能否启动，再改回 `0` 或 `2`。
4. 需要进一步定位时，请提供 `<游戏>\Wuthering Waves Game\Client\Saved\Crashes` 或 `%LOCALAPPDATA%\Wuthering Waves\Saved\Crashes` 中的 `CrashContext.runtime-xml` / `.dmp`，以及事件查看器里 `Client-Win64-Shipping.exe` 的错误模块名。

## 已知限制

- 尚未在真实游戏内验证画质与帧时间；目前只完成离线测试和 WARP 软件设备测试。
- 只处理单目标 `R10G10B10A2_UNORM` 和 `R16G16B16A16_FLOAT`；8 位目标、多渲染目标会被拒绝并记录。
- FP16 目标假定该输出直接进入最终复制/交换链；如果游戏后续还有再次调色或编码的通道，画面可能不正确。
- 未移植独立 UI、过场和 LUT 资源升级；后绘制的 SDR 界面可能过亮或偏色。
- 管线库 Hook 在设备捕获之后安装；如果游戏在 Hook 安装之前就已创建管线库，仍可能漏掉旧 PSO。
- 31 个着色器来自固定 RenoDX 提交的上游版本目录，不等于本机游戏版本。

## 测试文件

压缩包 `tests\` 内是 WuWa 测试相关的源码副本（与源码树 `tools\` 一致）；重建或重新运行需要源码仓库、MinGW（g++/gcc，含 MinHook 源码）和 DXC。

| 文件 | 作用 |
| --- | --- |
| `tests\test_wuwa_pso.cpp` | WuWa 专用 WARP 集成测试：31 个 DXIL 流式 PSO 替换、哈希先于格式过滤（RGBA8 被拒并计数）、FP16 单目标替换、Pipeline Library 创建 Hook |
| `tests\test_wuwa.bat` | 编译并运行 `test_wuwa_pso.cpp`（参数：dxc.exe 路径） |
| `tests\test_wuwa_vs.hlsl` | 测试用顶点着色器 |
| `tests\test_hdr_system.cpp` | Game HDR 离线系统测试（配置包、模式、冲突、资源规则、诊断、导入器） |
| `tests\test_d3d12_game_hdr.cpp` | DX12 运行时 WARP 测试（替换 PSO、参数覆盖、CBV 恢复、回退、资源升级） |
| `tests\run_tests.bat` | 完整离线测试入口（在源码仓库根目录运行，共 85 项） |

在源码仓库根目录运行：

```bat
tools\test_wuwa.bat build_tmp\port\bin\x64\dxc.exe
tools\run_tests.bat
```

最近一次本地结果：`tools\run_tests.bat` 为 85/85 PASS；`test_wuwa.bat` 输出 31 条 WARP DXIL 管线、31 条流式替换、格式拒绝 PASS、FP16 替换 PASS、Pipeline Library Hook PASS。

## 来源与许可

WuWa 实验包改写自 [RenoDX](https://github.com/clshortfuse/renodx/tree/bfdb52d3c75a943690ab8eb9e6716bc2ed509492/src/games/wutheringwaves)（Wuwano 等，MIT）。完整许可见 `THIRD_PARTY\RenoDX\`、`LICENSES\` 及 `CameraFilters\Profiles\wutheringwaves\LICENSE`。
