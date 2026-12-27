# CameraFilters beta.81 原生后端实验包

仅用于本地验证。包含额外的 ReShade 运行时与 RenoDX 游戏模块，不能视为正式适配。不要在禁止模组、联机反作弊限制或已有 ReShade 的环境使用。请先备份插件目录。此包尚未完成发行许可复核，请勿转发。

退出游戏，解压到 OptiScaler/plugins。仅在进程名匹配且对应目录有 enable.flag 时启用原生模式。此模式不安装 CameraFilters 的图形钩子，原有滤镜暂停。原生后端失败时不会在同一进程重复接管。退出后移走 CameraFilters/Native81，或移走对应游戏的 enable.flag，再启动恢复标准路径。完整回退请恢复原 ASI 和数据库。

原生模式通过 Home 打开 ReShade 菜单。终末地另外提供 OptiScaler 六项控制。参数保存依赖正常呈现及退出。每款游戏首次运行会在自己的目录生成 ReShade.ini，实验包不覆盖该文件。请勿把别的 addon 文件放入模块目录。

catalog.json 的 probe 是测试用进程名。所有原生模块均为 verified=false。实验宿主验证模块加载和渲染共存，无法证明真实游戏命中或颜色正确。终末地原版 DX11 对照仅记录到 5 个管线替换，未观察到主后处理和界面替换。未确认新游戏完整支持。
