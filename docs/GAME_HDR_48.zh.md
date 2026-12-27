# beta.48 · 统一游戏库与可选试用

退出游戏并备份旧文件，将玩家包解压到 OptiScaler/plugins/。玩家包已含统一的 CameraFilters/GameHDR.cfpak，不需要另行安装实验包或开发工具。原有《白银之城》《鸣潮》《异环》沿用原来的处理方式。

## 《盗贼之海》试用

当前新增的是 DX11 下的 UI 双渲染目标程序，仅用于测试。没有完整场景 HDR、色调映射或可调的 RenoDX 参数。进程名限定 SoTGame.exe。L3 表示在合成原始哈希的测试宿主中通过插件自动替换及回读，未在游戏中验证。不支持 DX12 版的这条 UI 规则。实际游戏的渲染目标、哈希或进程不同可能导致零命中。

在 HDR 面板中选择 RenoDX HDR，点击“开启未实机验证的适配（需重启）”，退出并重启游戏。保持滤镜开启。若不出现此按钮，当前没有匹配的试用配置。未授权、自动、通用和原生模式都不会启用这项试验。点击停用后停止使用试用配置，已安装的捕获钩子随进程退出释放。

授权与配置记录版本绑定，存放在 CameraFilters/Settings/游戏ID 下。记录变化后需重新授权。检测到上次运行标记残留时停用，用户可手动重新开启。强制结束、断电或同时运行第二个实例也可能触发保护，不能据此判断崩溃原因。运行时累计 120 个有拒绝、无成功替换的统计帧后停止试用；成功替换会清零，零命中帧不计数。未命中保留游戏原绘制。保护不保证拦截所有崩溃。

点击“导出 HDR 诊断”在游戏可执行文件目录生成 CameraFilters-HDR.txt，重复导出覆盖旧报告。含进程名、PID、配置、冲突和运行计数。发送前请检查内容。目录只读时可改用原有的写日志按钮。

## 独立更新

初次安装不需要独立数据库包。已安装匹配 ASI 时，可将数据库包内的 GameHDR-Update 文件夹解压至插件目录，与 CameraFilters.asi 同级。退出游戏，双击其中的更新器，或从插件目录运行以下命令。

    .\GameHDR-Update\Update-GameHDR.exe

还原上一份数据库可运行以下命令。

    .\GameHDR-Update\Update-GameHDR.exe --rollback

程序校验 ASI 与更新库的 SHA-256，替换数据库前保留 GameHDR.previous.cfpak，不修改 INI 与 Settings。回滚交换当前库与备份。校验用于发现不匹配和文件损坏，不能代替发行来源验证。仅使用可信来源的包。

## 开发者

使用 tools/reno_runtime.py 输出.zip --pilot profiles/Pilots/seaofthieves 构建带试用的完整安装包。普通 --release 仍要求正式验证。试用导入要求 L3、verified=false、明确 EXE、程序摘要匹配，禁止资源升级与克隆。等级声明需由维护者核对测试报告。tools/reno_update48.py 从完整包提取独立更新。tools/test_trial48.py 与 tools/test_update48.py 分别覆盖恢复和更新流程。

上游快照 b3ed369424f77005afe8e43825506f4f8ace7cf9。本轮 1639 条 DX11 候选均通过编译与 WARP 创建，141 条仍有临时槽。L1 至 L3 都不代表整款游戏已可用。未实测真实游戏画面或硬件 GPU 帧时间。
