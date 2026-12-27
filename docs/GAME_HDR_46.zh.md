# beta.46 · DX11 帧事件和输出验证

玩家包解压到 OptiScaler/plugins/，升级前退出游戏并备份旧文件。仍仅内置《鸣潮》《异环》《白银之城》。没有自动开放新游戏。离线实验包不安装到游戏。

## 帧事件接口

沿用 beta.45 已验证的 DX11 配置要求。受追踪的 Present 更新帧号和毫秒数，起点为命中后首次受追踪的 Present。现有 GameHdrParams 的浮点索引 17、18、19 分别表示帧号、毫秒和已有的单通道随机数。新增 capabilities.dx11_events 时，预留 param_slot 40 至 43（即 GameHdrParams 的最后四个浮点数），前 3 项为帧内稳定的独立伪随机通道。通过明确的上游绑定或匹配的归一化公式识别，随机序列与上游并不逐值相同。

仅当上游明确采用 HDR10 为 1、scRGB 为 0 的约定，且已核对输出管线，才可同时启用 dx11_encoding。最后一个通道使用最近受跟踪 Present 记录的交换链颜色空间。未声明、SDR 或未知时跳过依赖此标志的替换。不会自动改变显示模式。多交换链场景仍需单独验证。

配对路径对 Context1 的 CopySubresourceRegion1、UpdateSubresource1、DiscardResource、DiscardView、DiscardView1 和 ClearView 额外失效。保守失效可能降低命中率。没有消除额外重放的 GPU 成本。

## 离线结果

采用 b3ed369424f77005afe8e43825506f4f8ace7cf9 快照。1639 条 PS 5.0 全部编译并经 WARP 创建。341 条仍需要临时槽，涉及 28 份配置、40 种字段。候选分析不会生成已验证声明。events46.json 记录额外动态绑定，callbacks46.json 列出剩余注册回调与可识别赋值，缺失记录不表示没有依赖。

《鬼泣5》测试 ConvertRec2020PS 的 PQ 输出。《盗贼之海》测试 final UI 双目标输出和透明像素丢弃。灰阶 0.18、0.5、1.0 分别重复绘制 12 次，检查 4×4 像素的 RGB 通道、非有限值、相对本轮基线的偏移及帧间变化。仅在 WARP 上直接绘制独立着色器，没有验证游戏自动接管。两款均没有注入参数，《盗贼之海》双目标路径仍被自动接管保护拒绝。

在 beta.45 的候选生成后执行以下命令，灰阶测试需传入本轮生成的对应 CSO。

    python tools/test_events46.py
    python tools/test_dx11_auto.py
    python tools/reno_events46.py <上游目录> <候选目录>
    python tools/reno_dx11_queue.py <同步目录> <候选目录>
    g++ -std=c++17 -Isrc tools/test_dx11_gray.cpp -o gray46.exe -ld3d11 -ld3dcompiler -ldxguid
    gray46.exe <dmc5的ConvertRec2020PS_0x6AB2B106.cso> <seaofthieves的final_0x84B99833.cso>
