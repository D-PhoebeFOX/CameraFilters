# beta.81 技术选型实验

基线 888e781，独立分支 experiment/beta81。远端 HEAD 和本次检查的 RenoDX 均为 b3ed369424f77005afe8e43825506f4f8ace7cf9。本轮无新增实机适配，不更新玩家库。

## 对照结果

|样本|入口事件名|本地头文件数|预处理后可见的注册事件种类|入口导出程序|回读|
|---|---:|---:|---:|---:|---|
|unchartedlotc|0|23|43|1|未做 DX12 回读|
|dmc5|0|28|43|3|仅 6AB2B106|
|seaofthieves|0|34|57|2|仅 84B99833|

246 个入口都使用 shader 公共模块。直接可见 27 种事件，沿本地引号包含关系追踪可见 60 种。审计排除 HLSL，系统、外部 SDK 及生成的 embed 头不递归。汇总包含条件编译和间接引用。三个样本另用真实头文件预处理并统计 register_event 和 RegisterEvent 的直接模板调用种类，不能推断每次实际启用的数量。

实验接口替代了公共模块，只支持受审查样本的静态表、按钮和文本登记。测试进程调用未经改写的入口，检查重复注册拒绝、卸载和导出字节一致性。这里使用既有编译产物，DMC5 的全量表也由这些文件生成。与直接传给原测试宿主的相同字节码比较，DX11 WARP 两个程序的六个 PQ 灰阶及透明 UI 丢弃一致。只能证明登记过程未损坏这些输入。没有验证动态参数、游戏命中或 ReShade 图形事件等价性。

真实公共模块和对应 SDK 三个样本预处理成功，MinGW 语法检查均未通过，缺失 DXGI_FORMAT_SAMPLER_FEEDBACK_MIN_MIP_OPAQUE 等枚举和 DISPLAYCONFIG_GET_ADVANCED_COLOR_INFO_2。未构建完整原版宿主，也没有原版帧时间、画质或稳定性数据。基线 ASI 90 项测试通过，未包含新接口。

## 决策

保留现有玩家路径。停止扩展模拟 API，静态表实验仅作为导入一致性检查。用上游支持的工具链建立真实基准后再决定公共模块移植是否值得。先在同一游戏版本和图形 API 核验原版主后处理、UI 及参数响应。若原版也没有命中，先确认游戏版本和适配，不能用布局近似替代精确识别。终末地入口还包含资源克隆和 on_drawn 回调，不适用静态表提取。没有对照结果前不裁剪或分发额外运行时。

## 复现

在项目根运行 python tools/reno_audit81.py 和 python tools/reno_bridge81.py。使用 build_tmp/reno28 的固定检出，包含 src/games、mods、templates、utils，初始化 external/reshade、其 deps/imgui、external/gtl 和 external/frozen。本机 frozen 子模块拉取失败，使用相同提交的 GitHub 源码压缩包展开至 build_tmp/b81/sdk。需要 MinGW g++、WARP 和保留的 build_tmp/dx76 与 build_tmp/all28b 产物。仅供本地受审查源码使用，不能用于自动执行第三方上传。检查 build_tmp/b81 下的 audit.json、probe.json 和各游戏编译日志。probe.json 的 reference_syntax 表示原始头文件语法检查，脚本执行成功不表示该字段为真。
