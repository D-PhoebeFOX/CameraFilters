# CameraFilters beta.83 原生实验包

本地验证用。默认沿用现有 CameraFilters 适配，不会给未启用的游戏加载原生运行时。仍使用 Native82 数据目录和 ABI。仅用于允许第三方图形插件的环境。

## 安装和升级

退出游戏并备份 OptiScaler/plugins 下的 ASI 和配置，再解压到该目录。不要叠加旧版原生模块或另一个 ReShade 代理。若用过 beta.82 的原生模式，先将对应游戏子目录下旧的 ReShade.asi 硬链接移出插件目录，保留 ReShade.ini。旧链接指向不同文件时会拒绝加载。

原生实验需要在 CameraFilters/Native82 下对应游戏子目录建立 enable.flag 文件。删除它或添加 disable.flag 后重启恢复常规路径。没有通过实机验收的游戏不建议启用。需要可写 NTFS 目录。使用公共 runtime/ReShade-Addons.dll 和独立的游戏配置。

## 运行行为

原生模式内置修改版 ReShade，仅用作 RenoDX 图形运行时。没有额外的常驻程序，系统仍能正常列出所加载的模块。保留日志与第三方许可。无启动横幅、Home 面板、截图快捷键、独立 FX 预设或内置更新提示。跳过 ReShade 的界面绘制、通用深度检测、预设同步和额外 FX 画面复制。RenoDX 自身的着色器、资源、交换链和输入回调仍会运行。仅对反复出现的同类克隆缺失警告限频。

通过 OptiScaler 的 Camera Filters 调节已桥接参数。部分游戏需要先切换至中级或高级设置。没有桥接的选项无法通过 Home 调整。原生模式仍与常规滤镜互斥。外部独立安装的 ReShade 不受本包控制。

《终末地》和《鸣潮》的原生路径尚未完成画面验证。本次调整不改变游戏着色器匹配规则。累计绘制命中不等于完整 HDR。
