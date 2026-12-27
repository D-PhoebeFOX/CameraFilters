# CameraFilters 5.0.0-beta.8 鸣潮诊断增强实验版

> beta.6 说明：鸣潮诊断增强内容与 beta.4 相同；beta.5 新增白银之城/RenoDX UE Extended 实验包（见 `docs/SILVER_PALACE_HDR.md`）并修复了 `CreateUnorderedAccessView` Hook 的 ABI（缺少 `pCounterResource` 参数）；beta.6 让白银之城在自动/游戏级 HDR 下默认启用 UE 运行时，并把对比度/饱和度等参数改为 0–2（1 = 中性）。

## 适用范围

仅《鸣潮》Windows DX12。使用 [Wuwano 与 RenoDX 社区的游戏适配源码](https://github.com/clshortfuse/renodx/tree/bfdb52d3c75a943690ab8eb9e6716bc2ed509492/src/games/wutheringwaves)，无需额外安装 ReShade。
该包保留 verified=false。其他五个原始导入包仍只映射参数。仅在游戏允许使用第三方图形插件时使用。

## wuwa.3 / wuwa.2 改动

- **Auto 模式即可安装被动 DX12 运行时（wuwa.3）**：WuWa 实验包在 `HdrWorkMode=0`（自动）或 `2`（游戏级）启动时都会安装 DX12 运行时（自动模式下不启用替换绘制），因此在菜单里把“自动”切到“游戏级 HDR”会在下一帧直接生效，不再需要重启游戏；启动日志也会显示 `DX12 runtime initialized` 与捕获统计。`1`（通用）和 `3`（原生）仍然完全不安装 Hook，作为安全回退。
- **未初始化状态更明确（wuwa.3）**：`gamehdr: DX12 runtime not started (mode=... enabled=... verified=... conflict=...)` 会说明为什么没有启动；面板状态显示 `DX12 runtime not initialized (restart required)`，不再显示模糊的 `Capture stats not reported yet`。
- **先匹配哈希，再检查目标格式**：旧版在计算哈希前就按 `R10G10B10A2_UNORM` 单目标过滤，可能直接跳过实际命中的 PSO。现在先匹配哈希；命中后若格式不兼容，计入“格式拒绝”并记录实际格式（如 `R8G8B8A8_UNORM`、`2 RTVs (...)`），绝不向任意中间纹理写入 PQ 数据。
- **FP16 单目标路径**：`R16G16B16A16_FLOAT` 与 `R10G10B10A2_UNORM` 一样作为单目标允许替换（PQ 码值在 [0,1]，经 FP16 复制保持不变）；匹配日志会带 `fp16=1`。其他格式（8 位、MRT 等）仍拒绝并记录。
- **捕获诊断计数**：新增 PSO 捕获数、唯一像素着色器数、哈希命中数、格式拒绝数、流式 PSO 数/解析失败数、Pipeline Library 创建/加载数。HDR 面板和 `Log diagnostics` 显示 `Capture`、`Status` 与 `Detected format`。
- **Pipeline Library 检查**：新增 `ID3D12Device1::CreatePipelineLibrary` 与 `ID3D12PipelineLibrary::LoadGraphicsPipeline` Hook，记录并尝试处理从管线库/PSO 缓存加载的管线；首次看到时写入日志。
- **修复启动日志**：启动状态行改为按实际选择的 `HdrWorkMode` 输出 `requested=... mode=...`，不再固定按自动模式显示成 Universal HDR。
- **新增日志**：
  - `gamehdr: first DX12 PSO captured (...)` / `first PS hash match <规则>`
  - `gamehdr: PS hash match <规则> rejected: target format <格式> ...`
  - `gamehdr: matched DX12 PSO/stream <规则> (source=... target=... [fp16=1])`
  - 周期汇总：`gamehdr: capture pso=... ps=... hashMatches=... formatRejected=... replaced=... draws=... stream=... library=... status="..." lastFormat=...`

## 使用和验证

1. 关闭游戏，备份旧 ASI。将压缩包中的 CameraFilters.asi 和 CameraFilters 文件夹放到 OptiScaler 的 plugins 文件夹。保留现有 INI。
2. 开启 Windows HDR。游戏使用 DX12、SDR 输入和十位交换链。请勿叠加其他 HDR 工具。
3. 在 OptiScaler 的 Camera Filters 页选择 HDR → 处理方式 → 游戏级 HDR。启用滤镜后重启游戏。自动模式不会主动启用实验包。
4. 进入实机场景，检查 HDR 面板。只有“已检测到替换绘制”且 Draw 随场景持续增长，才说明有替换绘制记录。PSO 只表示成功创建过替换管线。Draw 是命令录制次数，不保证已提交到屏幕。
5. 在同一场景对比通用和游戏级，检查天空、角色肤色、暗部、菜单、字幕、过场、切窗与帧生成。排查问题时先关闭插帧。屏幕发黑、UI 过亮或闪烁时切回通用模式并重启。恢复旧版可直接换回备份 ASI。

## 日志判断

查看游戏可执行文件旁 CameraFilters.log 最近一次启动的 gamehdr 记录。

- `requested=Game HDR mode=Game HDR` 表示启动时已读到游戏级 HDR 选择；`requested=Auto mode=Universal HDR` 表示还没切换或选择了自动/通用。
- `profile=none` 表示未识别。当前限制为 Client-Win64-Shipping.exe，路径含 Wuthering 或鸣潮，并要求 Client/Content/Paks 存在。
- `compiled=31` 表示读取了全部规则。未出现初始化记录时请检查是否在启动前已选游戏级、是否启用，以及是否有冲突。
- `WuWa PQ replacement armed` 表示上一帧确认 Windows HDR 与 SDR 输入的十位 PQ 输出。显示器 HDR 关闭、原生 PQ 输入、交换链不支持或冲突均可能阻止启用。
- `gamehdr: capture pso=... ps=... hashMatches=... formatRejected=... replaced=... draws=... stream=... library=... lastFormat=...` 是周期性汇总：
  - `pso=0`：Hook 安装后没有捕获到任何 PS 管线，可能是安装过晚，或游戏直接使用管线库/缓存加载。
  - `pso>0, hashMatches=0`：游戏实际像素着色器与 31 个上游哈希都不一致（游戏版本、驱动编译变体不同）。
  - `hashMatches>0, formatRejected>0, replaced=0`：哈希已命中但目标格式不兼容，查看 `lastFormat` / `Detected format`。
  - `hashMatches>0, replaced=0, formatRejected=0`：替换 PSO 创建失败，查看 `Last replacement error`。
  - `replaced>0, draws=0`：替换 PSO 已建立但尚未记录到重定向绘制；`draws>0` 才说明绘制被接管。
  - `library>0` 或日志出现 `CreatePipelineLibrary observed`：游戏使用了管线库/PSO 缓存；`library=0` 且 `pso=0` 时优先怀疑 Hook 时机。
- `matched DX12 ... target=... fp16=1` 表示命中的是 FP16 单目标路径；`PS hash match ... rejected: target format ...` 表示命中了哈希但格式被拒绝。

## 最新实测结果（wuwa.3）

- `DX12 runtime initialized`、11 个 Hook、`first DX12 PSO captured` 与 `WuWa PQ replacement armed` 均正常出现。
- 汇总：`pso=29537 ps=12836 hashMatches=0 formatRejected=0 ... stream=31435`，状态 `No shader hash match`。
- 结论：本机《鸣潮》版本的像素着色器 CRC32 与固定上游 RenoDX 适配的 31 个哈希均不匹配（Hook 时机与格式检查均不是瓶颈）。需要针对本机游戏版本更新 31 个输出着色器的哈希/源码后再生成 `.cso` 规则。
- beta.4 起，游戏级与原生 HDR 不再隐藏 HDR 控件；原生/鸣潮游戏级下被跳过的 HDR 控件会给出文字说明，颜色/特效滤镜在所有模式均可用。

## 启动闪退 / 残留进程排查

如果日志在 `target dll loaded: d3d12.dll (deferred inline hooking)` 附近结束，后面没有出现 `gamehdr: hook ...`、`gamehdr: DX12 runtime initialized`、`depth: ... hook installed` 或 `first Present intercepted`，说明游戏在创建交换链、进入 CameraFilters DX12 运行时之前就已经退出。此时 CameraFilters 只安装了进程启动阶段的 DXGI/D3D11 Hook（与 wuwa.1 相同，且 wuwa.2 未改动这一部分），不是新的游戏 Shader 替换 Hook 导致的。

排查步骤：

1. 在任务管理器“详细信息”页查找残留的 `Client-Win64-Shipping.exe` 以及名称含 `nr present` / `NvPresent` / `DLSS` 的进程，右键“打开文件所在的位置”确认来源后结束它们，或直接重启电脑。
2. CameraFilters 本身不会创建子进程（源码中没有任何 CreateProcess/ShellExecute），`nr present` 字样的残留进程来自其他组件：常见于 DLSS-NR / Neural Rendering Present 插件（如 OptiScaler 的 `dlssnr-amd.asi`）或 NVIDIA Smooth Motion（`NvPresent64.dll`）。测试前请关闭 DLSS-NR、Smooth Motion、NVIDIA 覆盖层和其他 Present Hook 工具。
3. 确认 `HdrWorkMode=1` 或移除 `OptiScaler\plugins\CameraFilters\Profiles\wutheringwaves` 后能正常启动；若能启动，再切回 `0` 或 `2` 测试。
4. 查看游戏崩溃转储：`<游戏>\Wuthering Waves Game\Client\Saved\Crashes` 或 `%LOCALAPPDATA%\Wuthering Waves\Saved\Crashes` 中的 `CrashContext.runtime-xml` / `.dmp`，以及 Windows 事件查看器 → Windows 日志 → 应用程序中 `Client-Win64-Shipping.exe` 的错误模块名。

## 能力边界

实验包把上游的游戏色调映射和 PQ 输出合到同一个像素着色器，固定纸白 203、峰值 1000 尼特。原有滤镜仍可进一步调整画面。未移植独立 UI、过场和 LUT 资源升级，后绘制的 SDR 界面可能过亮或偏色。当前只处理单目标 `R10G10B10A2_UNORM` 与 `R16G16B16A16_FLOAT`，支持传统、流式和经 Hook 的管线库加载；若管线库在 Hook 安装前已创建，仍可能漏掉从库中加载的旧 PSO。FP16 目标假定该输出直接进入最终复制/交换链，若游戏在后续通道再次调色或编码，画面可能不正确。上游版本目录不等于本机游戏版本。尚未在游戏内确认哈希命中、画质及帧时间。软件设备测试不代表游戏兼容认证。

## 重建

使用上方链接对应的固定 RenoDX Git 检出目录、DXC 和项目原有 MinGW 环境，在项目根目录运行下列命令。

    python tools/build_wuwa.py <RenoDX目录> <dxc.exe路径>
    build_mingw.bat
    tools\run_tests.bat
    tools\test_wuwa.bat <dxc.exe路径>

最后一项使用 WARP 创建 31 个 DXIL 管线，再用测试进程内的合成哈希检查流式替换、哈希先于格式过滤（RGBA8 被拒绝并计数）、FP16 单目标替换以及 Pipeline Library 创建 Hook。它没有读取真实游戏的 Shader。来源及许可见 THIRD_PARTY/RenoDX 和适配包内 LICENSE。
