# beta.40 · DX12 双向格式转换

安装 win64 包至 OptiScaler/plugins/。退出游戏并备份旧文件后升级。保留 beta.38.1 的启动保护，三个内置游戏保持原路径。开发者工具包不安装到游戏。

## 适配器接口

仅用于已经配对的默认堆 2D 颜色纹理。源格式支持 RGBA8、BGRA8 和 RGB10A2 UNORM。要求可创建 RTV 与 SRV。ASI 导出以下三个 x64 C 接口。

~~~cpp
void* CameraFilters_CreateTransfer(ID3D12Resource* fp);
BOOL CameraFilters_RecordTransfer(void* pass, ID3D12GraphicsCommandList* list,
    BOOL toFloat, D3D12_RESOURCE_STATES nativeState, D3D12_RESOURCE_STATES floatState);
void CameraFilters_ReleaseTransfer(void* pass);
~~~

每个配对创建一次，失败返回空。用同设备、由适配器独占的 DIRECT 命令列表记录，提供两侧真实状态。FALSE 从 FP16 写回原纹理，TRUE 从原纹理写到 FP16。首次读取前必须先写入源纹理。转换自动选择目标格式的 PSO，并恢复资源状态。会覆盖绘制绑定，禁止插入任意游戏命令列表。跨队列同步由调用方负责，所有提交的围栏完成后再释放。复用同一对象的两套管线和视图。此操作没有色调映射，写入 UNORM 将截断负数及超过 1 的分量并量化。需要无损 HDR 时保留 FP16 数据。

256 MiB 是进程内额外配对纹理的预算，不包括原图、描述符及其他滤镜资源。超额时保留原图。没有接管游戏的全局复制命令或重写所有游戏 PSO，适配器需显式调用。未实测显卡帧耗。

## 同版本上游扫描

使用本地 RenoDX 快照 b3ed369424f77005afe8e43825506f4f8ace7cf9。246 个目录、2398 个已编译着色器、7 个待实测包、3 个错误目录。136 个目录仍需检查克隆。解析出的 207 条相关资源规则中 195 条忽略尺寸。无规则同时通过固定尺寸、用途和格式筛选。工具仅标注候选，不自动解除审核。
