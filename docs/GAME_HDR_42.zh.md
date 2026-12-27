# beta.42 · DX11 离线移植验证

玩家包解压到 OptiScaler/plugins/。退出游戏并备份旧文件再升级。玩家库仍仅内置白银之城、鸣潮、异环。试验 ZIP 存放离线程序与 index.json，不要解压到游戏中。无自动 DX11 游戏接管，不应将实验结果标注为新增游戏支持。

## Bulletstorm Full Clip Edition

上游版本 b3ed369424f77005afe8e43825506f4f8ace7cf9。该版本的四个 PS 5.0 程序已转换并用 DX11 WARP 创建。测试宿主加载 CameraFilters.asi，通过 CameraFilters_Draw11 提交指定的直接绘制。使用中性灰、合成常量缓冲区和浮点渲染目标。运行视频像素着色器和上游最终输出的顶点及像素着色器。没有测试真实视频解码、交换链显示或游戏其他场景。

接口要求调用方已经识别源像素着色器、正确的渲染目标格式以及参数寄存器。仅支持无动态类实例的立即上下文直接绘制。拒绝替换时，有效上下文仍执行一次原绘制。返回 FALSE 不应再次提交。替换后恢复 PS 和原参数缓冲区绑定。测试没有覆盖任意游戏的间接、索引绘制和完整管线状态。

三条上游资源规则都设置了 ignore_size。上游 src/utils/resource.hpp 在此状态下跳过尺寸和宽高比检查。两条 aspect 规则仅作缩小范围的离线候选，第三条同时写了 256×16，已标记待审核。未确定游戏实际资源身份前，不能启用这些规则。寄存器、目标槽与着色器哈希来自静态分析，资源对应关系仍待绘制捕获。另三个游戏像素着色器仅通过编译与创建。

## 复现

需要项目源码、完整同步输出、同版本 RenoDX 工作树、DXC、Windows D3DCompiler 及 MinGW。以下命令在项目根目录执行。

~~~powershell
python tools/reno_experiment.py build_tmp/reno-sync42/state.json C:/DXC/bin/x64/dxc.exe dist/CameraFilters-beta.42-experimental.zip build_tmp/reno28
~~~

试验工具先核验原有七个候选归档与反射结果，再针对 Bulletstorm 生成 DX11 字节码和试验数据。使用仅适用于此样例的 select 兼容宏和 space0 转换。试验库不含可被玩家运行时直接识别的 profile.json。完整度报告在同步目录的 coverage.zh.md。该流程依赖完整同步输出，开发工具包中的快照只能查看结果。
