# beta.38.1 启动兼容性

跳过 nr_present_probe.exe、CrashReportClient.exe、CrashReportClientEditor.exe、UnrealCEFSubProcess.exe、ShaderCompileWorker.exe。正常进程的日志在游戏程序旁，文件名为 CameraFilters.程序名.exe.log。上一次启动保存在 .previous.log，若同名实例仍在运行则额外生成带 PID 与启动计时的文件。旧版 CameraFilters.log 不再追加。

日志记录本地时间、进程、PID、初始化线程、设置、配置、Hook 开始与结束时的 dlssnr-amd、MFGUnlocker 和 ReShade64 加载情况。只检测已加载模块，不禁用其他插件。若仍崩溃请保留当次日志和崩溃包。
