# Diagnostics / 诊断与隐私

## 反馈前请检查

- “反馈 / 采集绘制信息（60 秒）”由用户手动启动，可提前停止。报告名为 `CameraFilters-Feedback-*.txt`，优先保存在游戏可执行文件旁，无法写入时尝试系统临时目录。点击“定位反馈文件”查看。
- 文本可能包含游戏进程名、进程 ID（文件名）、插件版本、游戏文件版本、初始化错误码、适配标识、HDR 状态、冲突标志、着色器 CRC、绘制次数、目标格式、分辨率、显卡型号、驱动版本、交换链色彩空间、系统 HDR 与帧生成状态及滤镜计时。没有原生绘制数据时，可能只有状态或计数。采集器不保存屏幕截图或着色器字节码，不会自动上传。
- 常规运行日志与反馈报告不同。插件会另存进程日志及上一轮日志，日志和截图可能暴露本地路径、用户名或游戏 UID。公开 Issue 和附件可被他人读取和复制。请先检查、遮盖敏感内容，只分享复现所需片段。无需提交完整游戏文件、崩溃转储或账号信息。
- 关闭游戏后可以删除本地报告和日志。删除本地文件不会删除已公开的副本。涉及安全问题请使用[私密入口](SECURITY.md)。

## Before sharing

The optional 60-second capture can be stopped early. Use **Show feedback file** to locate `CameraFilters-Feedback-*.txt` beside the game executable or in the temporary directory. The report may include the executable name, process ID in the filename, plugin and game executable versions, initialization error codes, profile, HDR state, conflict flags, shader CRCs, call counts, formats, dimensions, GPU model, driver version, output color space, system HDR, frame generation status and filter timings. Missing hooks limit coverage. This collector does not record screenshots or shader bytecode and does not upload reports automatically.

Normal logs are separate and may include paths. Check current and previous logs and screenshots for usernames and player IDs. Public issue attachments can be copied. Share only relevant, redacted excerpts. Do not attach game binaries, account data or full dumps. Delete local files after closing the game if desired. This does not remove public copies. Use [private reporting](SECURITY.md) for security concerns.
