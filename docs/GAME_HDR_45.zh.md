# beta.45 · DX11 计算重放与参数恢复

玩家包解压到 OptiScaler/plugins/。退出游戏并备份原文件后升级。内置库仍为《鸣潮》《异环》《白银之城》。新增 DX11 功能没有给这些游戏开启额外重放。实验包只用于离线分析。

## 双阶段路径

沿用 beta.44 的 dx11_pair。可选 capabilities.dx11_compute_hash 为单个原始计算着色器的 crc32:xxxxxxxx。必须经过审查、具有配对消费规则，计算程序需完整覆盖输出、无额外副作用、只写 u0 的 RGBA8 UNORM 二维纹理，并满足原克隆要求。仅支持立即上下文的直接 Dispatch，Z 组数为 1。保留游戏原始调度，再以同一计算着色器重放到 FP16 UAV 并恢复绑定。若程序本身截断亮度，重放无法恢复丢失的信息。没有自动导入任意 RenoDX 计算着色器。

保守失效覆盖基础上下文上的复制、纹理更新、清除、实例化及间接绘制、调度、命令列表、Resolve、生成 mip 和受跟踪的 Present。其他资源的写入也可能使配对失效，代价是减少命中。未覆盖 Context1 的 CopySubresourceRegion1、ClearView 等扩展方法及未跟踪写入。多 UAV、读写同一目标及依赖计数器的管线不得启用。计算重放仍有一次额外调度，图形重放仍有一次额外绘制。

克隆按宽 × 高 × 8 字节计费，合计上限 192 MiB，超限保留原绘制。该值不包含驱动分配开销。缓存随纹理释放，未实测游戏显存或帧时。此限制不代表所有场景的 GPU 耗时降低。

## 导入与验证

使用 beta.44 文档中的候选生成命令。新增对游戏目录内 Setting 声明、宏别名、指针绑定、数值范围、线性乘除和特定 RCAS 公式的分析。RCAS 公式写入生成的着色器，参数本身保持原值。settings45.json 记录扩充片段及来源，仍须核对条件编译、默认模板、回调及最终行为。所有候选保持未验证。

    python tools/test_settings45.py
    python tools/test_dx11_candidates.py <候选目录>
    python tools/test_dx11_auto.py
    python tools/reno_dx11_queue.py <同步目录> <候选目录>

本轮沿用 b3ed369424f77005afe8e43825506f4f8ace7cf9 快照。1639 条 PS 5.0 全部通过编译和 WARP 对象创建。741 条有临时字段的程序中，237 条已消除临时字段，504 条仍涉及 45 种未映射字段。导入包 snapshots/queue45.zh.md 按额外核查项排序。优先核查 seaofthieves 和 dmc5 的无注入路径，两者均不能通过此路径直接调节 RenoDX 参数。没有新增实机认证。
