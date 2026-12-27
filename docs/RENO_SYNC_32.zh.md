# CameraFilters beta.32 · RenoDX 移植工具

## 使用范围

目标平台是 Windows x64、OptiScaler、DX12。工具读取可信的 RenoDX 源码，不依赖游戏中注入 ReShade。先备份旧 ASI 与对应适配包。升级运行时只需把 CameraFilters.asi 放入 OptiScaler/plugins。包内的 profiles 是构建材料，不能整目录安装。请勿把测试工具或 snapshots 复制进游戏。

- 支持把 SM4/5 的 HLSL 像素与计算着色器重编译为 SM6.0 DXIL，SM6 保留源版本。旧游戏仍需 DX12 运行环境、兼容的显卡及根签名。无法直接转换已编译的 DXBC。
- 通用 CS 路径处理 CreateComputePipelineState 和直接 Dispatch。参数通过匹配的根 CBV 临时绑定，调度后恢复游戏原地址。未匹配根签名或缺少参数时回退。未覆盖所有管线缓存、间接调度和异步队列组合。
- 可识别简单 Present 毫秒计时回调。只在匹配固定表达式时把时间字段绑定到参数缓冲区，计时起点是运行时第一次构建参数。自定义事件、外部状态、复杂渲染回调和一般资源克隆仍需人工适配。
- 简单的整表管线复制可以直接使用 DX12 独立 PSO。纹理克隆目前只支持 UE 指定尺寸的 FP16 立体 LUT，不能据此推断任意 2D 渲染目标都可转为 FP16。
- 最多并行 6 个编译任务。工具以试验包为输出，只有通过真人验收才能生成本地 release 文件。不要把未测的包标为正式支持。

## 同步、测试和发布

使用 Python 3.10+、Git 和完整的 DXC 目录。默认同步使用单独的 RenoDX 仓库。--source 可指定本地干净的 Git 仓库进行离线处理。

```powershell
python tools/reno_sync.py --dxc C:/DXC/bin/x64/dxc.exe
python tools/reno_sync.py --dxc C:/DXC/bin/x64/dxc.exe --watch 360
python tools/test_reno_sync.py C:/DXC/bin/x64/dxc.exe
```

前两行任选其一。--watch 以分钟为间隔在前台检查，按 Ctrl+C 停止。运行后读取 build_tmp/reno-sync/state.json 中的 report 和 catalog。以下示例用工具包中的快照，实测前确认本机进程名。

```powershell
python tools/reno_package.py snapshots/state.json unchartedlotc u4.exe --out dist/qa
```

将 -qa.zip 解压至 OptiScaler/plugins，保留原 settings.json。选择游戏级 HDR（HdrWorkMode=2）并重启游戏。核对实际替换绘制、HDR 输出、参数、UI 和字幕、启停、切场景及性能。验收后填写 -review.json，重复命令并加 --review 记录文件路径，即可生成独立发布包。工具不上传文件。详细步骤见 RENO_SYNC_31.zh.md，版本及支持范围以本页为准。

## 通过实际记录生成 UE 包

未匹配现有包的游戏可临时在 CameraFilters.ini 的 [CameraFilters] 段设置 UeTraceLut=1，使用 DX12 和自动或游戏模式，进入目标场景。退出后关闭记录开关。保留游戏进程目录 CameraFilters_uetrace 下的 lutdraw.txt 和 dispatch.txt，不要混合不同游戏和版本的记录。

新建 spec.json，示例如下。

```json
{
  "id": "ue_example",
  "title": "Example",
  "ue_version": "5.4.1",
  "exe_names": ["Example-Win64-Shipping.exe"],
  "path_hints": ["ExampleGame"],
  "fp16": false,
  "native_lut_clone": false
}
```

```powershell
python tools/reno_ue.py spec.json D:/Example/CameraFilters_uetrace --out dist/ue
```

工具按阶段、CRC 和版本筛选内置通用库，以及《鸣潮》和《白银之城》的特定构建器。只打包实际命中项。生成的 -experimental.zip 属于 UE 实验路径，安装后自动模式也可能生效，区别于普通候选包。默认不启用交换链代理、资源升级及重放。

仅当所有命中规则都有匹配的重放文件时才可设置 fp16=true。使用时另需设置 UeUpgrade=1 并重启游戏。native_lut_clone=true 允许跟踪最多两个原生 FP16 提交资源，只有命中相应 LUT 绘制时才捕获，原始体积会在重放前备份。现有适配包默认不启用此选项。该选项仍需在真实游戏内验证。关闭实验功能后重启游戏恢复分配方式。

## 回退与报告

按游戏备份原配置目录和 ASI。还原时保留个人设置。报告中的编译通过数可能包括尚需资源规则或回调适配的游戏。检查游戏运行是否成功须结合实际输出、绘制计数和参数响应。
