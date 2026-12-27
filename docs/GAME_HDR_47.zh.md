# beta.47 · DX11 双目标、绘制标记与验证分级

玩家安装前退出游戏，备份原文件，将玩家 ZIP 解压至 OptiScaler/plugins/。玩家数据库仍为《白银之城》《鸣潮》《异环》。开发工具和实验 ZIP 无需安装到游戏。

## 运行时适配

- 沿用 beta.46 的已审核数据库要求。在 PS 规则中设置 second_target_format 表示严格要求两个连续的二维输出。主目标为 RGBA16F 或 RGBA32F，第二目标可为 RGBA16F、RGBA32F、RGBA8 UNORM。缺失、格式不符或额外目标时保留原绘制。不与 dx11_pair 克隆重放混用。生成数据库时核对 DXBC 的浮点 SV_Target 输出签名、槽位和数量。
- capabilities.dx11_title_hash 和 dx11_camera_hash 接受原始 PS 的 CRC32。两个参数槽 38、39 分别记录标题标记是否曾命中和上一帧是否未出现相机标记。仅追踪当前启用并且无冲突的立即上下文 Draw 和 DrawIndexed。标记按进程维护，尚未验证多设备、热重载、场景重置和其他绘制方式。
- DX11 请求交换链颜色空间失败且实际状态不符时，同一请求间隔两秒再尝试。模式变化可立即重试。隐藏窗口 WARP 测试使用 RGB10A2/PQ、RGBA16F/scRGB，检查能力、设置颜色空间并各提交三帧。读取的是 Present 前的缓冲区，不能验证真实显示器效果和帧生成链路。

## 导入及复现

沿用 b3ed369424f77005afe8e43825506f4f8ace7cf9 快照。两份专项映射检查 addon.cpp 和 shared.h 摘要，任何不一致都停止应用。atelierryzadx 采用该提交的模板参数与两个未绑定的静态零值，watchdogs 采用标题、相机标记。上游模板或全局模块变化仍需审查。192 条程序仍有临时参数依赖。所有候选保持未验证。

按 beta.46 步骤生成候选目录后执行以下命令。

    python tools/reno_grade47.py <候选目录>
    python tools/reno_dx11_queue.py <同步目录> <候选目录>

grades.json 记录 ASI 和每个程序的 SHA-256。L1 代表编译与 WARP 创建，L2 增加离线像素测试，L3 增加测试宿主的 ASI 自动替换，L4 需要实机验证。工具不自动授予 L4。五份像素测试各覆盖单条程序。seaofthieves 使用真实上游 UI 程序和合成源哈希验证自动替换。grimdawn、mafiade、p5r_archive 使用彩色输入验证通道交换或复制。dmc5 使用 PQ 灰阶基线。测试不涵盖整个游戏。

未测实际 GPU 帧时间。正式开放仍需验证真实游戏哈希、资源绑定、参数响应、画面及长期稳定性。
