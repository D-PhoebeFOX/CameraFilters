# 白银之城 · CameraFilters 5.0.0 beta.12

将 CameraFilters.asi 和 CameraFilters 文件夹一起覆盖到 OptiScaler/plugins，保留已有设置。使用 DX12、Windows HDR、游戏级 HDR 和 RenoDRT。切换版本后重启游戏。

本版只为 24132875 这条 UE 5.4.1 LUT Builder 路径增加动态重建。捕获游戏常量及采样坐标，保留原始 FP16 LUT，在下一次有效提交时按需重建。参数不变且游戏未重绘时跳过重算。已重建时关闭末端重复的色调曲线和调色。关闭滤镜时独立提交恢复操作。新增饱和度校正、高光色彩恢复和色相偏移。

## 如何确认

查看本次启动的 CameraFilters.log，依次找 UE replay inputs captured 和 UE replay dispatched。只有匹配 PSO 或通用 HDR 生效不足以确认动态重建。切换关闭后检查 UE replay restored original LUT，再开启应重新出现 dispatched。

## 实测范围

- 初版 beta.12 在 RX 9070、游戏 1.0.0.36、XeFG ×3 和 FSR 4.1.2 环境下录到 4 次捕获与重建提交，峰值 417.7 尼特，游戏白 203 尼特。未做显示器校色或逐帧对照。
- 约每两秒一次的 90 个滤镜 GPU 计时样本，中位数 0.35 ms，P95 2.83 ms，最高 4.01 ms。110 秒后 38 个样本的中位数 0.35 ms，P95 0.38 ms。未覆盖额外捕获和重建，不代表整帧损耗。尖峰原因未确定。
- 修订版增加关闭时的独立恢复提交和资源屏障快速筛选。86 组测试通过。tools/test_replay.cpp 使用合成输入实测 RX 9070，开启、关闭、重开时红通道半精度位值为 3d4a、3c00、3d4a。修订版未在游戏内重复切换验证。
- UI 与字幕仍为画面遮罩估计。其他 94 条规则使用预编译路径。尚未验证全部参数的视觉响应、多队列状态跟踪及长期运行。保留实验标记。

## 构建

RenoDX 源码基准 bfdb52d3c75a943690ab8eb9e6716bc2ed509492。运行 python tools/build_ue_replay.py <RenoDX源码根目录> <dxc.exe路径> 生成两份 Shader Model 6.6 文件，随后运行 build_mingw.bat 和 tools/run_tests.bat。硬件回读测试需要单独构建运行。
