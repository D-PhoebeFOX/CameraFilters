# CameraFilters 5.0.0 | 游戏级 HDR / Game HDR

## 安装与恢复
退出游戏，把 win64.zip 的内容完整解压到 OptiScaler/plugins/，保留 CameraFilters.asi 与 CameraFilters/ 的相对位置。使用支持插件菜单的 x64 OptiScaler 和可写的 NTFS 目录。升级前备份设置，将旧版 CameraFilters/Native82 整个移出插件目录，避免旧启用标记或硬链接残留。卸载时退出游戏，移走 ASI 和同名文件夹。

## 选择路径
默认使用标准路径。《白银之城》《鸣潮》《异环》已有玩家反馈，建议继续使用标准适配。原生模块是可选实验功能。Games.txt 列出候选进程，进程名可能因地区和版本不同而失配。模块通过离线测试也可能未替换游戏关键着色器。终末地 DX11 尚未确认主后处理，Vulkan 未验证。
仅在允许使用第三方模组的游戏中试用。不要叠加其他 ReShade 或 HDR 插件。进入 OptiScaler → Camera Filters，在匹配时选择“下次启动试用原生 RenoDX”，重启游戏。无需另装代理。原生路径独占 HDR，多数模块会暂停普通滤镜，部分参数不可调。遇到异常可在面板切回标准路径并重启。如无法启动，退出游戏后删除 CameraFilters/Native82/<游戏 ID>/enable.flag 或在该目录新建空文件 disable.flag。目录名 Native82 为兼容保留。

## 问题采集
在 Camera Filters 点击“反馈 / 采集绘制信息（60 秒）”，进入异常场景，移动视角并尝试调整曝光。完成后点“定位反馈文件”。报告保存在游戏程序目录或系统临时目录，仅本地保存，不自动上传，不包含屏幕画面。原生运行时可记录绘制与计算着色器指纹和目标格式。未挂接时信息有限，可能只有状态和计数。请先检查文本，再自愿附到 https://github.com/D-PhoebeFOX/CameraFilters/issues ，注明游戏版本、图形接口、显卡、Windows HDR、帧生成、复现步骤和实际表现。截图请自行遮挡个人信息。

## English
Close the game and extract the entire win64 archive into OptiScaler/plugins/ on writable NTFS with an x64 plugin-capable OptiScaler. Back up settings and move any previous Native82 directory outside the plugin folder first. Remove CameraFilters.asi and CameraFilters/ to uninstall.
Standard mode is the default and recommended for Silver Palace, Wuthering Waves and NTE. Games.txt lists experimental executable matches, not confirmed support. Endfield DX11 main post-processing and Vulkan remain unverified. Only use mods where allowed. Avoid other ReShade or HDR plugins. In Camera Filters choose “Try native RenoDX on restart” if available, then restart. Most native modules suspend other filters. To recover, close the game and remove CameraFilters/Native82/<id>/enable.flag or create disable.flag there.
Choose “Collect HDR feedback (60 s)”, reproduce the issue, then “Show feedback file”. Local text only, no screenshots or automatic uploads. Missing hooks limit the available data. Review before sharing on GitHub Issues with game version, API, GPU, Windows HDR, frame generation and reproduction steps.
