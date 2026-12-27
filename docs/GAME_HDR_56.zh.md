# beta.56 · DX12 运行时识别与输出保护

玩家使用 win64 包，保留自己的 INI。现有三个 UE 配置和两个试用项不变。该版本没有新增通过实机认证的游戏。开发者采集默认关闭，不影响正常安装流程。

## 采集及分析

对没有匹配配置的 DX12 游戏，在游戏目录的 CameraFilters.ini 的 [CameraFilters] 下设置 GameHdrGraphTrace=1，选择自动或游戏模式并重启。只在未检测到冲突时运行。记录保存在游戏程序旁的 CameraFilters_uetrace/graph-进程号-启动计时.jsonl。关闭时删除该选项并重启。文件仅供本地分析，包含程序 CRC、资源序号、格式、混合开关和绑定顺序，不存放地址、图像或着色器字节码。

捕获 D3D12 直接命令列表的绘制及根签名、描述符堆、描述符复制和 RTV 绑定。资源私有数据分配数字身份，不持有游戏资源引用。每个绘制最多检查 16 个 SRV 和 8 个 RTV，最多 65536 个视图槽、180 次呈现、每次保留最近 512 条记录。出现截断时仅作分析。采集期间会有 CPU、锁及文件写入开销。绑定记录不证明实际采样或 GPU 提交顺序。未覆盖跨队列、间接绘制、无界表、现代渲染通道、资源别名及所有资源销毁路径。

在解压的开发包中，先使用以下命令查看角色线索，再对同一场景的干净记录运行第二条命令。把 TRACE 替换为单个采集文件或仅包含该游戏记录的文件夹。输出路径必须尚不存在。

~~~text
python tools/reno_trace56.py snapshots/Profiles snapshots/beta49-dx12.json survey.json TRACE --survey
python tools/reno_trace56.py snapshots/Profiles snapshots/beta49-dx12.json candidate.json TRACE
python tools/reno_cost56.py snapshots/Profiles snapshots/beta49-dx12.json measurement
~~~

分析工具从呈现缓冲区反向查找生产者。结合格式与颜色空间判断 scRGB、HDR10 PQ、SDR，未确认时标记 unknown。体积纹理和混合状态仅为线索，色调映射和 UI 等语义还要对照上游清单。生成候选要求至少三次观测一致，当前限同一命令列表、连续 FP16 输出、每张输出资源只写一次。歧义、断链、格式突变、缺少已审计程序或摘要不同都会拒绝。开发包中的精简索引仅用于比对，不能直接安装。

## 经审核的最终输出

只有经审核的 DX12 配置才可设置 capabilities.dx12_guard_hashes。支持 2 至 8 个不同的 PS CRC，单个终点替换，禁止混用资源升级和代理输出。每段只能消费紧邻上段的全部输出。中间绘制使用游戏自己的着色器，最终阶段在同一列表的资源关系、顺序和 FP16 格式符合要求时才提交替换。失败直接执行原始绘制。此策略适用于只需在终点改变颜色的配置。多段分别替换、已提交 GPU 指令的撤销、计算阶段或多队列整链恢复不在支持范围内。guard_proposal 不会自动启用。

## 验收

- tools/test_trace56.py 链接实际运行时代码，在 WARP 合成场景中录制双输出、合并和最终绘制，独立对照宿主绑定记录。三次采集回读 192 像素。四次输出保护回读 256 像素，包括完整、断链、错绑和再次完整。各次为独立进程，输出由测试宿主传入。尚未在真实游戏里验证交换链识别、长时间稳定性、帧生成或实体显卡开销。
- snapshots/beta56-cost.zh.md 对照的是提供目录和程序 ID 的准备工作。上游版本来自本地 b3ed369424f7 快照。125 组受检配置中唯一识别 122 组，解析 1952 个程序 ID。保留 3 组歧义共 18 个程序。该测试使用每组可用 CRC 集合，与游戏内只观察到部分程序的情况有差异。
- 在完整源码目录先构建 ASI，再运行 python tools/test_trace56.py dxc.exe report.json。此测试需要 MinGW、DXC、Windows WARP 和构建时产生的 MinHook 对象文件。
