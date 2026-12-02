# CameraFilters（中文说明）

[English](README.md) | **简体中文**

ReShade 风格的相机滤镜插件，作为 **OptiScaler ASI 插件**加载时会在 OptiScaler 菜单里
注册 **Camera Filters** 标签页（**Insert → PLUGINS → Camera Filters**），对最终画面做
调色、锐化、去色带、泛光、景深、暗角、颗粒、LUT 和 HDR10 tone mapping。

不经过 OptiScaler、用普通 ASI 加载器注入时，插件保留自己的 **F12** 菜单。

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
| 高级调色 | Lift / Gamma / Gain、Levels、ACES / Reinhard / Filmic |
| 锐化 | 非锐化掩膜 或 CAS |
| 去色带 | Deband（边缘保护 3×3） |
| 局部对比度 | Clarity |
| 泛光 | 阈值/强度/半径 + 多尺度（3-tap） |
| 景深 | 屏幕空间近似 |
| 暗角 / 颗粒 | 强度、半径、颜色 / 动态噪点 |
| LUT | 3D `.cube` |
| HDR | HDR10 (PQ) 解码→线性调色→软肩 tone map→编码；scRGB；可选 sRGB 输入 |
| 预设 | 暖阳 / 冷调 / 电影感 / 复古 / 黑白 |
| 界面语言 | 英文 / 简体中文 / 日本語（自动跟随 Windows；CJK 需要 `OptiScaler.ini` 字体） |
| 安全 | 有界安装等待、重复副本检测、崩溃保护、FG 去重 |

## 要求

- Windows 10/11 x64；
- **OptiScaler v0.9.5+**，或 **2026-11-03 之后**构建的 nightly（插件 API 从那时加入）；
  旧的 `v10.0.0-dev (20261030_…)` 没有 `OptiPluginInit`/`RegisterTab`，不会出现标签页；
- HDR 路径需要 HDR10 (PQ) 或 scRGB 交换链。

## 安装（推荐：OptiScaler 插件）

1. 更新 OptiScaler 到 v0.9.5+ 或最新 nightly；
2. 把 `CameraFilters.asi` 放到 `<游戏>\OptiScaler\plugins\`；
3. `OptiScaler.ini` 里设置：
   ```ini
   [Plugins]
   LoadAsiPlugins=true
   ```
4. 删除游戏根目录里旧的 `CameraFilters.asi`（两份会安装两套 Present 钩子）；
5. 进游戏按 **Insert → PLUGINS → Camera Filters**。

### 独立加载（不经过 OptiScaler）

用 Ultimate ASI Loader（`dinput8.dll`）等注入 `CameraFilters.asi`，进游戏按 **F12** 打开
插件自己的菜单。两种方式的设置都保存在 `<游戏>\CameraFilters.ini`。

## HDR10 (PQ) / scRGB

在 HDR10 PQ 交换链上：解码 PQ → 纸白相对线性 → 在线性空间调色 → 软肩 tone mapping
（`0.85 × peak` 以下恒等）→ 重新编码 PQ。`Peak nits=0` 自动读显示器峰值
（`IDXGIOutput6`，失败回退 1000）；paper white 默认 203。

默认参数对正常画面是恒等的，不会破坏游戏原本的 HDR 观感，只在你拉高曝光时保护高光。
`R16G16B16A16_FLOAT`（scRGB）按线性 HDR 处理（1.0 = 80 nits）；`_SRGB` 由 GPU 转换，
`sRGB input` 只用于 `R8G8B8A8_UNORM` 但内容是 sRGB 编码的游戏。

**这不是 RenoDX。** RenoDX 逐游戏替换 tonemapper、读取内部未 tonemap 的 HDR 信号；
本插件只处理最终交换链画面，无法恢复游戏已裁掉的高光，也无法分离 UI。这里是
HDR10 感知调色 + tone mapping，不是完整 HDR remaster。

## 兼容性

- D3D11 / D3D12 / Vulkan；
- 与 **dlssnr / MFGUnlocker / XeFG / FSR FG** 共存：D3D12 从 `CreateSwapChainForHwnd`
  捕获交换链队列，并校验队列与交换链是同一设备，绝不使用其他插件的队列；
- 翻转模型多后缓冲用 `GetCurrentBackBufferIndex()`；
- `ResizeBuffers` / `ResizeBuffers1` 都挂钩；
- **Filter once per frame**：1 ms 内同一后缓冲重复 Present 时跳过；
- **崩溃保护**：首次绘制前 `FilterGuard=1`，稳定 300 帧后清除；上次崩溃则下次启动先关滤镜；
- OptiScaler 路径只用标签页，不会启用 F12 菜单。

## 性能（RX 9070 级，估算）

| 功能 | 1440p | 4K |
| --- | --- | --- |
| Deband / CAS（合入现有 pass） | +0.02–0.1 ms | +0.04–0.2 ms |
| LGG / Levels / ACES / Vibrance | <0.02 ms | <0.02 ms |
| Clarity | +0.03–0.1 ms | +0.06–0.2 ms |
| 多尺度 Bloom | +0.05–0.15 ms | +0.1–0.3 ms |
| sRGB / scRGB | <0.02 ms | <0.02 ms |
| 全开 | ~+0.2–0.5 ms | ~+0.4–1.0 ms |

每个效果都可独立关闭；着色器编译（管线创建）约 0.4–0.5 秒，仅启动/分辨率变化时一次。

## 构建

```bat
build_mingw.bat   rem MinGW-w64（已验证 w64devkit）
build_msvc.bat    rem x64 Native Tools
cmake -B build && cmake --build build --config Release
```

Vulkan 着色器已预编译（`shaders/vk/*.o`）；修改 `.glsl` 后运行
`tools/build_vk_shaders.bat`（需要 glslang + MinGW ld）。

## 离线测试

见 `README.md` 的 Offline tests 一节（`test_opti_host`、`test_dup_host`、
`test_d3d12_host`、`test_d3d12_pixels gray/bloom/hdr/hdr-exp/advanced`），全部输出
`RESULT: PASS` 即通过。

## 排查

日志：`<游戏>\CameraFilters.log`。

- **没有标签页** → OptiScaler 太老（2026-11-03 之前）或 `LoadAsiPlugins=false`；
- **`OptiScaler Plugin API is too old`** → 同上；
- **`duplicate copy detected`** → 删掉多余的 `CameraFilters.asi`；
- **启动后滤镜是关的** → 上次崩溃触发了保护，在标签页重新开启；
- **`captured queue ... different device`** → 插件已跳过而不是移除设备，把日志发出来；
- **`D3D12 pipeline FAILED`** → 着色器编译失败，日志会写阶段和 HRESULT。

## 许可

MIT，见 `LICENSE`。第三方组件见 `THIRD_PARTY_NOTICES.md`。

## 免责声明

仅建议单人游戏或明确允许 Mod 的游戏使用。注入 DLL/ASI 可能违反反作弊规则，风险自负。
