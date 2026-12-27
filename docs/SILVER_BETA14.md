# CameraFilters 5.0.0 beta.14 · 白银之城

测试候选版，配置包 1.8.0。退出游戏后，将 CameraFilters.asi 和 CameraFilters 目录一起放入 OptiScaler/plugins，保留自己的 settings.json。升级时请同时覆盖 profile.json。回退时一起还原旧 ASI 和旧配置包，重启游戏。

## 活动页闪烁缓解

旧版游戏白 225、UI 白 203 时，默认界面增益会变为约 0.902，意外触发界面处理。现在 UI 白以 203 为中性点，独立于场景白。白银之城不再重复绘制两条透明 UI 管线，规避真实帧与插帧间覆盖率纹理变化。游戏 LUT 仍实时重建。代价是手动调节 UI、字幕时仅能用近似遮罩，不能精确分层。如需排除遮罩干扰，使用 UI 白 203、HUD 和字幕倍率 1。未能通过 F1 打开活动页，不能确认用户报告的闪烁已消失。

## 第三阶段实测

- 86 组回归通过。RX 9070 硬件 UE 测试通过。独立回放测试覆盖 64 次更新、6 个 FP16 体积和原始值恢复。
- 2560×1440，XeFG ×3，城市驻留。日志显示 UI=stable、3 条匹配管线全部替换、4 次重定向绘制及 4 次 LUT 重建，峰值 417.7、游戏白 225。无需切换通用 HDR。
- 从加载后第 100 秒开始按窗口结束时间统计。670 个 512 帧窗口，窗口 P50、P95、P99 的中位数分别为 0.3235、0.3346、0.3425 ms。250 个窗口 P99 超过 1 ms，最高 P99 4.3319 ms，最慢单帧 4.6990 ms。计时包含尾部等待，无法直接换算成开启插件后的帧率差。复查命令为 python tools/ue_gpu_report.py CameraFilters.log --after-ms 100000 --p99-limit 1，超标返回 1。
- 进程第 433 至 2444 秒每 30 秒采样，68 次均响应。工作集增加约 30 MiB，进程私有内存增加约 85 MiB。约 40 分钟后进程退出，未发现对应的新 UE 崩溃目录或 Windows 应用错误，原因未定。两小时长测、关闭帧生成对照、分辨率切换和活动页逐帧对比仍未验收。

## 第四阶段适配

在 capabilities 中指定 ue_extended、gpu_lut_replay、ue_version、replay_crc32。后者为八位十六进制字符串，需对应已启用、已转换且版本兼容的 PS 规则。仅在验证过 UI 管线时同时配置 ui_graphic_crc32 和 ui_text_crc32。性能日志不再开启 UI 调查，开发者可单独开启 UeUiSurvey。

使用 python tools/build_ue_replay.py RenoDX目录 dxc路径 --profile 配置目录 --source LUT源码，可用 --out 指定临时输出。当前仅支持兼容的 DX12 32³ LUT 和 root/wcs 常量数组布局。白银之城的两份重建结果与原文件逐字节一致。运行 python tools/validate_ue_replay.py profiles/Profiles/silverpalace 校验文件、阶段、版本和规则。95 个启用项及两份回放文件通过，另有六种异常输入测试。其他 UE 游戏仍需单独验证。
