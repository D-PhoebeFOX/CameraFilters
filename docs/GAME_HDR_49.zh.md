# beta.49 · 输出试用、DX12 检查与更新索引

退出游戏并备份旧文件，将玩家包解压至 OptiScaler/plugins/。统一库含原有三个 UE 配置和两个默认关闭的 DX11 试用。仅安装玩家包即可。

## 试用

选择 RenoDX HDR，在 HDR 面板开启试用并重启游戏。未命中时保留原始绘制。异常退出后沿用 beta.48 的保护机制。两项均使用真实上游替换程序和合成原始哈希完成 WARP 验证，没有实机确认。

- 《鬼泣5》仅测试 DevilMayCry5.exe 的 DX11 PQ 转换。需已声明 HDR10 PQ、10 位 R10G10B10A2_UNORM 目标、t0 二维输入和 b0 常量缓冲区。请先在游戏内开启 HDR。不会补齐其他后处理或提供完整的可调 RenoDX 参数。
- 《盗贼之海》仍仅测试 SoTGame.exe 的 DX11 双目标 UI 绘制。未测试完整场景。

## 开发与限制

DX11 的 dx11_variant_hashes 按顺序将匹配的 PS 绘制映射到从 0 开始的状态值，使用槽位 38，与标题标记互斥。仅支持立即上下文 Draw、DrawIndexed。Project DIVA 的转换依赖已核对的源码摘要。动态参数只在内容变化时上传。同一资源已有克隆时直接复用，新克隆继续受 192 MiB 估算上限约束。能读取本地显存预算时，单次新分配还不能超过剩余预算的一半。没有硬件 GPU 性能测试。

沿用 b3ed369424f77005afe8e43825506f4f8ace7cf9 快照。DX12 工具按文件名推测 UI、LUT、色调映射、后处理及输出等功能，无法据此确定实际执行次序或资源依赖。DXIL 编译与绑定检查不代表游戏支持。新增结果不自动进入玩家库。用以下命令复核。

    python tools/reno_dx12_49.py <同步工作目录> <上游根目录> <dxc.exe> <输出目录>
    python tools/reno_grade47.py <DX11候选目录>
    python tools/reno_runtime.py <玩家包.zip> --pilot profiles/Pilots/seaofthieves --pilot profiles/Pilots/dmc5

## 独立数据库

更新器仅适用完全匹配的 beta.49 ASI。旧版本先安装完整玩家包。手动更新及回滚见 beta.48 说明。以下开发工具生成静态索引、检查安装内容和校验已下载的包。

    python tools/reno_feed49.py make <数据库包.zip> index.json
    python tools/reno_feed49.py check index.json <插件目录>
    python tools/reno_feed49.py verify index.json <数据库包.zip>

check 和 verify 也接受 HTTPS 索引地址。仅比较内容差异，不推断版本先后，不自动下载程序或安装。摘要用于一致性检查，不能证明发布者身份。没有上线更新服务。
