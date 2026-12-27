# CameraFilters 5.0.0-beta.23-ue · 鸣潮

本地测试版。以白银之城 UE Extended 分支 1ff35e5 为基础。仅针对 DX12，仍待真实游戏验证。将 CameraFilters.asi 和 CameraFilters 目录一起放入 OptiScaler/plugins。选择自动或 RenoDX HDR 后重新启动一次。旧 wutheringwaves 包不会参与匹配，新设置保存到 ue_waves/settings.json。回滚时同时还原旧插件和旧配置包。

## 共享路径

- 识别保留 Client-Win64-Shipping.exe、游戏目录名和 Content/Paks 检查。游戏目录名需包含 Wuthering 或鸣潮。
- 六条 PS 来自 RenoDX 的 Wuwano 游戏适配。仅匹配 LUT 构建，不替换场景输出和 UI。保持游戏原有纹理格式及采样范围。未复用白银之城专有的 24132875 重放程序、FP16 资源规则或 HUD 遮罩。原游戏 LUT 何时重建仍由游戏决定。
- 游戏完成后处理和 UI 合成后，由共用 UE 显示阶段应用动态曝光、对比度、饱和度和 RenoDRT。动态控制会影响合成后的画面，不提供独立 UI 或字幕亮度。该路径不等同于上游完整原生 HDR，无法恢复合成前已裁剪的高光。
- 系统 HDR 未启用时不主动提升到 PQ。支持的十位 SDR 交换链在 HDR 桌面由显示阶段做一次 PQ 编码。默认自动峰值，纸白 203 尼特，曝光、对比度、饱和度默认 1。
- 重新开启后无需等新 LUT 绘制才能调节显示参数。菜单单独显示等待 LUT 的状态，累计绘制不能用来判定当前已重新命中。

## 验证和复现

tools/build_ue_waves.py 接收固定版本的 RenoDX 源码目录和 dxc.exe。配置包记录了上游提交和许可。工具按白银之城的参数定义选择通用显示控件，不继承游戏特有的资源规则。

tools/run_tests.bat 中的 ue_waves 用本地测试进程代替真实游戏路径检查，验证六条 LUT 在 WARP 上的 PSO 创建、显示常量变化、SDR 保护、PQ 标记和 20 次状态恢复。测试 VS 和 GS 来自 tools/ue_waves_fixture.hlsl，使用 dxc -T vs_6_0 -E vert 和 -T gs_6_0 -E geom 编译。模拟测试未验证实机光照、帧生成、UI 或 GPU 耗时。
