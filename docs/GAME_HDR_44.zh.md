# beta.44 · DX11 双阶段 FP16 验证

玩家包解压到 OptiScaler/plugins/。内置游戏仍为《白银之城》《鸣潮》《异环》。新增功能只供经过审查的 DX11 配置使用，未给现有游戏开启额外绘制。实验包和导入工具无需安装到游戏。

## 适配边界

沿用 beta.43 的 dx11_auto 与 stable、verified 要求。params_register 为 -1 表示不绑定注入缓冲区。dx11_pair 为 true 的规则要求 target_format 为 R16G16B16A16_FLOAT，生产和消费两个阶段都须显式启用。仅适合审查过的全屏、无副作用、紧邻的两次直接绘制。

- 第一阶段保留原始 RGBA8 UNORM 输出，额外执行一次替换绘制至 FP16 纹理。要求单目标、单采样、单层、单 mip、默认用途、默认混合状态，无深度、流输出或常见 OM UAV 写入。最大面积为 4096 × 2160。每个符合条件的原资源附带独立克隆，4K 每张约 63 MiB。额外绘制和显存均有成本。
- 下一次受跟踪的 Draw 或 DrawIndexed 仅在源资源标记匹配时临时使用克隆 SRV，结束后恢复。跨 Present、失配或缺少视图时走原绘制。无法发现中间的复制、清除、Dispatch、间接绘制或未捕获的写入。存在这些情况的游戏不得启用此规则。
- 有 UAV 标志时同步创建克隆 UAV。已验证清除写入与回读，尚未自动重定向任意计算管线。没有对真实 DX11 游戏进行实测，也没有测量硬件 GPU 帧时间。

## 离线工具

在 Windows 上使用匹配上游快照的源码和转换目录运行以下命令。

    python tools/reno_dx11_candidates.py <同步目录> <RenoDX源码根目录> <dxc.exe路径> <候选输出目录>
    python tools/test_dx11_candidates.py <候选输出目录>
    python tools/test_dx11_auto.py

本轮快照 b3ed369424f77005afe8e43825506f4f8ace7cf9。93 份含 PS 5.0 的配置共 1639 条候选，全部通过编译和 WARP 对象创建。741 条仍有临时字段布局，见 audit.json 中的 unresolved。其余候选同样需要审查绑定、回调、实际游戏画面与性能。工具不自动设置 verified。无参数缓冲区的着色器不会响应注入参数。

审核通过的独立发布 ZIP 放入专用目录，通过以下命令合并。目录内只应存放已实测且来源明确的包。验证依据包含包内声明，工具不能代替人工审查。

    python tools/reno_runtime.py <输出.zip> --reviewed-dir <审核目录>

玩家无需另行安装每个适配包。开发者工具中的 snapshots/dx11-44.json 和 dx11-44.zh.md 是本轮结果，dx11.json 是上轮基线。
