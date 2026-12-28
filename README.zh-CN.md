# CameraFilters（中文说明）

**5.2.0 RC1 公开预览** · [测试范围与回退说明](RELEASE_NOTES.md) · 日常使用仍推荐正式版 5.1.1。

[English](README.md) | **简体中文**

ReShade 风格的相机滤镜插件，作为 **OptiScaler ASI 插件**加载时会在 OptiScaler 菜单里
注册 **Camera Filters** 标签页（**Insert → PLUGINS → Camera Filters**），对最终画面做
调色、锐化、去色带、泛光、景深、暗角、颗粒、LUT 和 HDR10 tone mapping，
并可选 **色域映射** 与 **UI/HUD 保护**。

不经过 OptiScaler、用普通 ASI 加载器注入时，插件保留自己的 **F12** 菜单。

[下载最新版](https://github.com/D-PhoebeFOX/CameraFilters/releases/latest) · [反馈问题](https://github.com/D-PhoebeFOX/CameraFilters/issues/new/choose) · [安全与校验](SECURITY.md) · [诊断隐私](PRIVACY.md) · [更新记录](CHANGELOG.md)

请遵守游戏的第三方插件规则。本项目由社区独立维护。

> **源码使用须保留署名，仅限非商业用途。** [查看许可](LICENSE)

> [5.1.x 兼容性分级和升级指南](docs/RELEASE_51.md) · [逐模块测试](docs/MODULES_51.zh.md)。22 个模块通过四项融合合成测试。升级前将旧 CameraFilters 文件夹和 ASI 备份到 plugins 外，保留游戏目录内的 INI。

## 5.1.1 游戏级 HDR

ASI 使用临时自签名，Windows 可能显示发布者不受信任，无需安装证书。

下载 **CameraFilters-v5.1.1-win64.zip**，完整解压到 OptiScaler/plugins/。从测试版升级请先备份设置并移走旧 Native82 文件夹。默认使用标准路径，白银之城、鸣潮、异环建议保持默认。

- 内置 134 个可选原生 RenoDX 模块，125 个提供参数接口。通过 WARP 合成回读，不代表 134 款游戏已实机验证。支持模组的游戏中，匹配后可在 Camera Filters 选择“下次启动试用原生 RenoDX”并重启。多数原生模块会暂停普通滤镜。终末地主后处理和 Vulkan 未确认。
- 出现偏色、黑屏或没命中时，点“反馈 / 采集绘制信息（60 秒）”，复现后点“定位脱敏反馈 ZIP”。只生成本地 ZIP，请检查后手动提交到 GitHub Issues，注明版本、图形接口和复现步骤。无原生挂接时仅能提供有限诊断。
- 如无法启动，退出游戏后删除 CameraFilters/Native82/对应游戏ID/enable.flag。

[安装与恢复 / Guide](docs/GAME_HDR_5.0.0.md) · [模块清单 / Catalog](docs/GAMES_5.0.0.md)

## 标准滤镜概览

| 指标 | 数值 |
| --- | --- |
| 渲染后端 | **D3D11 / D3D12 / Vulkan** |
| 可调项 | **50+** 个滑块 / 开关 / 取色器 |
| 预设 | **7** 个（默认、暖阳、冷调、鲜艳、复古、黑白、自定义） |
| 界面语言 | **3** 种（English、简体中文、日本語） |
| 着色器 pass | 全中性时 **0**；合并路径 **1**，两遍路径 **2**，泛光另加 **3 个半分辨率** |
| 泛光 | 半分辨率 brightpass + 9-tap 可分离高斯 + 5-tap 合成 |
| 最坏纹理采样 | 约 63 次/像素（四面体 LUT），只计算已启用的效果 |
| 分发 | ASI、游戏数据库和按需加载的原生模块 |
| 宿主集成 | OptiScaler **Plugin API v3** + 经典 ASI 回退 |

> **界面语言：英文 / 简体中文 / 日本語。** 标签页默认跟随 Windows 显示语言，
> 也可在 *其他 → 语言* 里手动选择。OptiScaler 只有在菜单加载了包含 CJK 字形的
> 字体时才能显示中文/日文，所以第一次选择中文/日文后，请点
> **在 OptiScaler.ini 中配置 CJK 字体** 并重启游戏。插件会自动写入
> `[Menu] UseHQFont=true` 和 `TTFFontPath=<系统字体>`；重启前会回退到英文，
> 避免出现方框乱码。

## 功能

| 分类 | 内容 |
| --- | --- |
| 颜色 | 曝光、色温、色调、亮度、对比度、饱和度/鲜艳度、伽马 |
| 高级调色 | Lift / Gamma / Gain、Levels、ACES / Reinhard / Filmic / RenoDRT / DICE / Frostbite / Neutral、高光、阴影、中间调对比、色相偏移 |
| 锐化 | CAS（默认）或非锐化掩膜 |
| 去色带 | Deband（边缘保护 3×3） |
| 局部对比度 | Clarity |
| 泛光 | 阈值/强度/半径 + 多尺度（5-tap） |
| 景深 | 屏幕空间近似 |
| 暗角 / 颗粒 | 强度、半径、颜色 / 动态噪点或 RenoDX 风格胶片颗粒 |
| LUT | 3D `.cube`，三线性或四面体、强度、容器 / sRGB / 线性色彩空间 |
| HDR | HDR 模式 Auto / HDR10 PQ / AutoHDR / SDR；SDR→HDR10 PQ 升级与 HDR 提升；PQ 解码→线性调色→tone map→编码；scRGB；FG 交换链色彩空间 |
| 色域 | 保色相/保亮度的超色域压缩；SDR-in-HDR 做 BT.709 → BT.2020 |
| UI / HUD | 纯屏幕空间、柔和过渡、无时域的遮罩，让文字、图标和边缘 HUD 不参与调色与空间效果 |
| 预设 | 默认 / 暖阳 / 冷调 / 鲜艳 / 复古 / 黑白 / 自定义 + 全局命名用户预设 |
| 界面语言 | 英文 / 简体中文 / 日本語（自动跟随 Windows；CJK 需要 `OptiScaler.ini` 字体） |
| 工具 | FP16 中间目标、着色器导出/热重载（D3D11/D3D12）、HDR 显示信息、DLSS/Streamline/FG 状态 |
| 安全 | 有界安装等待、重复副本检测、崩溃保护、FG 去重 |

**全局用户预设**保存在 `%LOCALAPPDATA%\CameraFilters\presets.ini`，所有游戏共用；
勾选 **本游戏自动应用** 可按游戏记住一个预设。**着色器导出 / 热重载**会写到游戏
目录下的 `CameraFilters_shaders\hlsl`；D3D11/D3D12 会重编译编辑过的 pass，
Vulkan 继续使用预编译 SPIR-V。

## 要求

- Windows 10/11 x64；
- **OptiScaler v0.9.5+**，或 **2026-11-03 之后**构建的 nightly（插件 API 从那时加入）；
  旧的 `v10.0.0-dev (20261030_…)` 没有 `OptiPluginInit`/`RegisterTab`，不会出现标签页；
- HDR 路径需要 HDR10 (PQ) 或 scRGB 交换链。

## 安装（推荐：OptiScaler 插件）

1. 更新 OptiScaler 到 v0.9.5+ 或最新 nightly；
2. 退出游戏，将发布页的 win64 ZIP 完整解压到 `OptiScaler/plugins/`，确保直接包含 `CameraFilters.asi` 和 `CameraFilters/`。

3. `OptiScaler.ini` 里设置：
   ```ini
   [Plugins]
   LoadAsiPlugins=true
   ```
4. 移走重复的 ASI，启动游戏后按 **Insert → PLUGINS → Camera Filters**。

卸载时关闭游戏，备份设置，将 ASI 和同名文件夹移出插件目录。

### 独立加载（不经过 OptiScaler）

用 Ultimate ASI Loader（`dinput8.dll`）等注入 `CameraFilters.asi`，进游戏按 **F12** 打开
插件自己的菜单。两种方式的设置都保存在 `<游戏>\CameraFilters.ini`。

## HDR10 (PQ) / scRGB

在 HDR10 PQ 交换链上：解码 PQ → 纸白相对线性 → 在线性空间调色 → 软肩 tone mapping
（`0.85 × peak` 以下恒等）→ 重新编码 PQ。`Peak nits=0` 自动读显示器峰值
（`IDXGIOutput6`，失败回退 1000）；paper white 默认 203。

默认参数对正常画面是恒等的，不会破坏游戏原本的 HDR 观感，只在你拉高曝光时保护高光。
`HdrPaperWhite` / `HdrPeakNits` 还会按游戏保存在 `[Games]`（`<exe>.HdrPaperWhite`），
共用一个 ASI 时不会把 HDR 设置带到别的游戏。
`R16G16B16A16_FLOAT`（scRGB）按线性 HDR 处理（1.0 = 80 nits）；`_SRGB` 由 GPU 转换，
`sRGB input` 只用于 `R8G8B8A8_UNORM` 但内容是 sRGB 编码的游戏。

通用 HDR 处理最终交换链画面，无法恢复已裁掉的高光。UI 保护依赖屏幕空间估计。游戏适配包和原生模块可在命中时参与更早的渲染阶段。以下性能数据针对标准滤镜。

## 兼容性

- D3D11 / D3D12 / Vulkan；
- 与 **dlssnr / MFGUnlocker / XeFG / FSR FG** 共存：D3D12 从 `CreateSwapChainForHwnd`
  捕获交换链队列，并校验队列与交换链是同一设备，绝不使用其他插件的队列；
- 翻转模型多后缓冲用 `GetCurrentBackBufferIndex()`；
- `ResizeBuffers` / `ResizeBuffers1` 都挂钩；
- **Filter once per frame**：1 ms 内同一后缓冲重复 Present 时跳过；
- **帧生成兼容**：OptiScaler FG 会创建带独立 DIRECT 队列的二级交换链。v1.1.3
  按交换链记录队列，并用时间窗跟踪当前输出交换链，FG 开关/重建不会把滤镜锁死
  在旧交换链上，也避免把滤镜提交到 FG 队列（修复鸣潮 `0x887A002B` 设备移除）；
  FG 开启时最终 FG 输出会被过滤，独立的登录/UI 交换链可能不在过滤范围内；
- **崩溃保护**：首次绘制前 `FilterGuard=1`，稳定 60 帧后清除；上次崩溃则下次启动先关滤镜；
- OptiScaler 路径只用标签页，不会启用 F12 菜单。

## 性能

整个滤镜是一条融合的最终帧 pass，加一条半分辨率泛光链；中间纹理只有 `rt1` 和
两张泛光 ping-pong，不存在“每个效果一张 RT / 一次 draw”。完整 pass、采样和显存
表见 [`docs/PERFORMANCE.md`](docs/PERFORMANCE.md)。

| 指标 | 数值 |
| --- | --- |
| 全分辨率 pass | 2（final + composite） |
| 半分辨率 pass | 3（bright + blurH + blurV，仅泛光） |
| 最坏纹理采样 | 约 56 次/像素（只计算启用项） |
| 1440p、8 字节 HDR 格式显存 | 约 44 MB（D3D12/Vulkan），约 74 MB（D3D11 含源拷贝） |
| Vulkan SPIR-V 总计 | 159,932 字节 |
| 着色器编译 | 管线创建时约 0.4–0.5 秒，仅一次，不逐帧 |

RX 9070 级参考开销（估算，实际以你的显卡为准）：

| 功能 | 1440p | 4K |
| --- | --- | --- |
| Deband / CAS（合入现有 pass） | +0.02–0.1 ms | +0.04–0.2 ms |
| LGG / Levels / ACES / Vibrance | <0.02 ms | <0.02 ms |
| Clarity | +0.03–0.1 ms | +0.06–0.2 ms |
| 多尺度 Bloom | +0.05–0.15 ms | +0.1–0.3 ms |
| sRGB / scRGB | <0.02 ms | <0.02 ms |
| 全开 | ~+0.2–0.5 ms | ~+0.4–1.0 ms |

### v1.1.1 着色器优化

- **景深只调色一次，而不是 24 次**：24 个采样先平均，再统一走 `GradeRaw()`；
  DoF 开启时每像素少做 23 次完整调色（`exp2`、对比度、饱和度、逐通道 `pow`）。
- **泛光 brightpass 不再二次调色**：`rt1` 已经调过色，现在只做解码 → 阈值 → 编码；
  Vulkan `bright.frag.spv` 从 14,928 字节降到 10,160 字节（−31.9%）。
- **Release 构建定义 `NDEBUG`**：ImGui 断言不会在正式版里弹框或终止游戏。

### v1.1.3 加固（TheAutomatic 的 PR #1）

- **Vulkan**：3-slot fence/UBO 环、每 slot 提交状态、规范正确的 `initialLayout`、
  1×1 2D dummy bloom view、交换链格式重建与资源清理。
- **D3D12**：CB 环缓冲、DEFAULT 堆 3D LUT 运行时上传、仅菜单时的 RTV/viewport/heap
  绑定、`fgDedup` COM 泄漏修复、`OnPreResize` GPU 等待。
- **D3D11**：resize 前释放后缓冲 RTV 并 `Flush()`，完整保存/恢复 GS/HS/DS 和
  最多 16 个 viewport/scissor。
- **钩子**：DLL 通知移出 loader lock、扩展 DXGI vtable 前显式 `QueryInterface`、
  原子 manual detour、`SetColorSpace1` 区分 10-bit SDR 与 HDR10 PQ、干净卸载。
- **着色器**：scRGB 泛光解码修复、5-tap 多尺度泛光、锐化移到已调色的 `rt1`、
  CAS 保留 HDR headroom、颗粒移到合成 pass、DoF 黄金角/宽高比修正。
- **LUT/UI**：`.cube` DOMAIN_MIN/MAX、C locale 解析、CJK 字体数组越界修复、
  INI 写入防抖、运行时语言切换。

## 构建

```bat
build_mingw.bat   rem MinGW-w64（已验证 w64devkit）
build_msvc.bat    rem x64 Native Tools
cmake -B build && cmake --build build --config Release
```

Release 构建使用 `-O2 -DNDEBUG`（MinGW）或 `/O2 /DNDEBUG`（MSVC），避免 ImGui
断言在正式版里弹框。CI（`.github/workflows/build.yml`）会在每次 push 时用
MinGW-w64 构建并跑完整离线测试。

Vulkan 着色器已预编译（`shaders/vk/*.o`）；修改 `.glsl` 后运行
`tools/build_vk_shaders.bat`（需要 glslang + MinGW ld）。

## 离线测试

构建 ASI 后运行 `tools/run_tests.bat`。检查退出码和失败数量，原生模块另按[发布清单](RELEASE.md)测试。

## 排查

进程日志在游戏可执行文件旁，名为 `CameraFilters.*.log`，上次启动记录使用 `.previous.log`。分享前请脱敏。

- **没有标签页** → OptiScaler 太老（2026-11-03 之前）或 `LoadAsiPlugins=false`；
- **`OptiScaler Plugin API is too old`** → 同上；
- **`duplicate copy detected`** → 删掉多余的 `CameraFilters.asi`；
- **启动后滤镜是关的** → 上次崩溃触发了保护，在标签页重新开启；
- **`captured queue ... different device`** → 插件已跳过而不是移除设备，请提供脱敏日志片段；
- **`D3D12 pipeline FAILED`** → 着色器编译失败，日志会写阶段和 HRESULT。

<details>
<summary>历史版本亮点</summary>

## 3.0 新增

- **完整审查修复**：已修复独立 v2.2.1 代码审查
  [issue #1](https://github.com/TheAutomatic/CameraFilters/issues/1) 的全部问题。
  感谢 **Matheus Ferreira de Souza（[@MatheusFerreiraS](https://github.com/MatheusFerreiraS)）**！
  同时感谢 **TheAutomatic** 的上游修复 commit
  [`9ede8d0`](https://github.com/TheAutomatic/CameraFilters/commit/9ede8d089221dc5ce1f753fbcb48a6dc307e6c53)
  （PR #2），已按 MIT 许可证合并。
- **全局用户预设**：命名预设保存在 `%LOCALAPPDATA%\CameraFilters`，可按游戏自动应用。
- **RenoDRT 完整**：高光/阴影/对比/光晕、Hermite 峰值 rolloff、OkLab 去色/饱和度/色相修正。
- **HDR 显示管理**：峰值、SDR 白、Windows HDR 状态与一键开关。
- **SDR → HDR 输出**：HDR10 PQ / 自动 HDR 会把所有活动交换链（含 OptiScaler 帧生成）切到 HDR10 PQ，并把 SDR 游戏升级到 HDR；高级 `HdrContainer` 仅用于游戏未声明输入色彩空间时。
- **FP16 中间目标**：调色/泛光 pass 使用 FP16（D3D11 typeless / D3D12 / Vulkan）。
- **着色器导出 / 热重载**（D3D11/D3D12）、CPU 色调曲线预览，以及真正的三后端 HDR 亮度直方图。
- **RenoDRT 分支**：Daniele / Neutwo 色调映射与 ICtCp 色相修正。
- **DLSS / Streamline / FG 状态**显示。
- **全中性零开销直通**：所有效果默认中性时不执行任何滤镜 pass；HDR 直方图默认关闭，需要时再开。

## 2.3 新增

- **RenoDX 风格色调曲线**：RenoDRT（Hermite 肩部）、DICE、Frostbite、Neutral，保留原 ACES / Reinhard / Filmic。
- **RenoDX 风格调色**：高光、阴影、18% 灰中间调对比、灰轴色相旋转；中性默认值完全保留原画面。
- **LUT 升级**：四面体插值、强度混合、容器 / sRGB / 显示线性色彩空间。
- **调试视图**：HUD 遮罩、伪色曝光、色带渐变。
- **胶片颗粒模型**：按密度加权、带颜色、高光减弱。

</details>

## 致谢

- **[OpenRR-ASI](https://github.com/TheAutomatic/OpenRR-ASI) — TheAutomatic**：
  通过 `OptiScaler.ini` 的 `UseHQFont` / `TTFFontPath` 实现 CJK 字体的思路；
  同时贡献了 v1.1.3 的审查/加固 PR #1（Vulkan 同步、D3D12/D3D11 资源生命周期、
  HDR 着色器、LUT、CJK 越界修复）。本项目只借鉴 CJK 做法，没有包含 OpenRR-ASI
  代码（其许可证为 PolyForm Noncommercial）。
- **[ReShade](https://github.com/crosire/reshade)**：效果顺序、`.cube` LUT 约定、
  预设交互（BSD-3-Clause）。
- **[OptiScaler](https://github.com/optiscaler/OptiScaler)**：宿主、插件 API 和
  MIT 授权的 Plugin SDK 头文件。
- **[AMD FidelityFX CAS](https://github.com/GPUOpen-Effects/FidelityFX-CAS)**：
  对比度自适应锐化思路（MIT）。
- **Krzysztof Narkowicz**：ACES filmic tone curve 拟合。
- **Dear ImGui**、**MinHook**、**DirectX-Headers**、**Vulkan-Headers**。

完整致谢见 [`CREDITS.md`](CREDITS.md)，第三方许可证见 `THIRD_PARTY_NOTICES.md`。

## 许可

本次修订起，有权授权的原创内容适用 [CameraFilters 署名与非商业许可 1.0](LICENSE)。商用须事先另获相关权利人的书面许可。Anthropic 及其关联方符合协议规定的排除条件时不获授权。历史 [MIT](LICENSES/MIT-CameraFilters-legacy.txt)、[MITNC-1.1](LICENSES/MITNC-1.1-legacy.txt) 授权和第三方许可保持不变。

公开使用、集成或分发时，请在适用的 README、随附文档、下载页和软件的“关于”或“致谢”中明确标注来源，写明修改内容及日期，保留完整许可和附录。个人本地使用无需公开声明。付费整合包、收费安装、商业服务及企业内部用于经营的场景均需另获书面授权。

> 本项目使用了 D-PhoebeFOX 及贡献者开发的 CameraFilters · https://github.com/D-PhoebeFOX/CameraFilters

随附组件保留各自许可证：Dear ImGui（MIT）、MinHook（BSD-2-Clause）、
Microsoft DirectX-Headers（MIT）、Khronos Vulkan-Headers（Apache-2.0/MIT）、
OptiScaler Plugin SDK 头文件（MIT）。完整文本在
[`LICENSES/`](LICENSES/README.md)。

可选原生路径包含修改版 ReShade 运行时和 RenoDX 模块。详见
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) 和
[`CONTRIBUTORS.md`](CONTRIBUTORS.md)。

## 免责声明

仅建议单人游戏或明确允许 Mod 的游戏使用。注入 DLL/ASI 可能违反反作弊规则，风险自负。
