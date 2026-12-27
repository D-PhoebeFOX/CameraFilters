# CameraFilters beta.33 · 离线验证说明

本包供维护者使用。没有对应的游戏也能进行离线检查。不要把工具包解压到游戏中。需要升级运行时时，备份原安装后只替换 OptiScaler/plugins/CameraFilters.asi。候选包没有实机验证，不会自动开启普通游戏的着色器替换。

## 无需游戏的验证

在工具包根目录使用 Python 3.10+、Git 和完整的 DXC 目录。可按实际路径修改下面的 DXC 文件名。

```powershell
python tools/reno_audit.py snapshots/state.json --dxc C:/DXC/bin/x64/dxc.exe --out audit.zh.md
python tools/test_reno_sync.py C:/DXC/bin/x64/dxc.exe
python tools/test_import_delta.py
python tools/test_validate_ue_replay.py
```

首条命令读取 ZIP 内的实际字节码，核对来源、校验值、阶段、参数位置、寄存器、空间和缓冲区大小。返回非零表示检查未通过。工具不运行游戏，不改验收状态，也不会生成发布记录。状态文件 catalog 中的 file 相对于 state.json 的目录。完整同步和 UE 记录流程见 RENO_SYNC_32.zh.md。

无动态缓冲区的着色器可以依赖游戏本身的参数或常量。不能据此认定 CameraFilters 的每个滑块都能控制它。即使有动态缓冲区，也需要实际根签名提供匹配的根 CBV。游戏哈希是否命中、色调曲线、闪烁、帧生成和性能均需后续实测。测试夹具中的合成验收记录只能测试打包逻辑。

## 资源与回调

- 支持识别以 injectedData 或 shader_injection 命名的 ShaderInjectData。陌生布局或无法绑定的字段会列为待适配。旧版曾将部分含 injectedData 的资源误判成不依赖动态参数，请重新生成。
- display_peak_default 适配明确将显示峰值写入峰值默认项的初始化回调。显示器信息有效时更新默认值，优先保留已保存或手动输入的峰值。重置全部参数会使用本次检测值。
- present_random 把一个按帧变化的归一化值写入第 20 个浮点位置，供胶片颗粒等效果使用。随机序列与上游实现不同。多路独立随机数、自定义绘制、屏障和有额外逻辑的回调保留人工检查。计时字段沿用第 19 个浮点位置。
- same_format_proxy 是供已验证的通用 DX12 包显式启用的同格式交换链代理。默认关闭。支持单层、单采样、单 mip 的可采样二维缓冲区，继承原始格式和资源标志。禁用滤镜时已缓存的代理继续传递原画面，直到交换链释放。不会自动把需要自定义交换链着色器的上游配置改写成此模式。
- 资源升级后的默认视图处理二维数组和多重采样布局。显式视图保留切片和 mip 选择。仍未实现任意中间纹理的通用双向克隆、跨队列同步及所有自定义视图重定向。此类包仍保留人工审查。
- 修复通用计算管线缓存清理时的引用泄漏，图形管线缓存持有原管线直至清理，避免地址被重复使用。

## 自动同步

```powershell
python tools/reno_sync.py --dxc C:/DXC/bin/x64/dxc.exe
python tools/reno_audit.py build_tmp/reno-sync/state.json --dxc C:/DXC/bin/x64/dxc.exe --out build_tmp/reno-sync/audit.zh.md
```

首次运行会取得上游源码。离线时使用 --source D:/RenoDX 指向已有的干净 Git 源码。候选包、诊断和正式发布包分开存放，后续实测需要维护者记录与实际游戏版本匹配的结果。

## 本次离线结果

上游提交 b3ed369424f77005afe8e43825506f4f8ace7cf9。246 个目录中，164 个至少编译成功一项，94 个全部已识别着色器编译成功。通过编译的着色器为 2398 个，上一轮为 2515 个。新规则不再把无法识别的注入缓冲区直接当成无参数版本。

114 个目录至少转换了一种回调。显示器峰值默认项 73 个、逐帧随机数 62 个、计时 3 个，各项有重叠。部分目录仍有其他未转换的回调。asscreed1 的 Sample 调用有多个可能匹配的重载，darksouls 和 slimerancher2 的默认选项超出有效范围，三者隔离处理。

7 个候选包通过离线核对，含 34 个着色器。osirisnewdawn 的 10 个程序具有动态缓冲区，其他 24 个程序未使用该动态缓冲区。完整逐项结果见 snapshots/audit.zh.md。全部候选包保留未验证标记。Windows DX12 WARP 及插件回归 89 项通过。
