# beta.76 · 终末地 DX11 验证

玩家包沿用三款内置配置和两个需主动选择的试点。终末地只提供禁用的开发候选，未通过实机 HDR 准入。

## 测试结果

- 使用官方启动器 DirectX 11 模式，插件安装在 OptiScaler/plugins。游戏内菜单显示回退通用 HDR，输入输出 SDR。第二轮日志只记录到 4 个匹配像素着色器创建，没有记录匹配绘制。探针仅覆盖立即上下文 Draw 和 DrawIndexed，每次 Present 重置 4096 次采样额度，最长 15 分钟。未覆盖实例化、间接绘制和延迟上下文。
- 上游 b3ed369424f7。138 个离线候选重新检查资产和资源规则。识别 static_cast<float> 包裹的 BACK_BUFFER 宽高比后，二维克隆候选由 7 条增至 9 条。终末地两条 UNORM 规则可解析，TYPELESS 仍隔离。没有实机资源升级证据。
- 55 个 DX11 像素着色器均通过 WARP 创建。3 个计算着色器未移植。独立 UI 可见性回读为 0.5 → 0 → 0.5，后处理曝光为 0.5 → 1 → 0.5，最终输出着色器 PQ → scRGB → PQ 为 0.511267 → 1.290334 → 0.511267。不同编码的数值不可直接比较亮度。
- ASI 合成输入测试覆盖普通绘制、索引绘制、丢失输入回退与原始绑定恢复。曝光 1 → 2 → 1 分三次加载，对应 FP16 37ff → 3bff → 37ff。尚未验证游戏内实时滑块、独立 UI 亮度和最终显示输出。

## 开发复测

在源码目录使用 beta.71 实验库、相同上游检出、首次导入 Profiles 与二次审计 HLSL。仅对无活动配置的 DX11 游戏使用生成的 probe.ini 片段，合并到 CameraFilters 节，保留原文件编码。可选 SkipVulkanHooks=1 会禁用本插件 Vulkan Hook，正常使用时移除。诊断需重启生效，避免长期启用。

```powershell
python tools/reno_probe76.py dist/CameraFilters-beta.71-lab.zip build_tmp/reno28 (Get-Item build_tmp/reno-sync71/*/output/Profiles).FullName build_tmp/final71 build_tmp/probe76 endfield --log E:/path/to/CameraFilters.Endfield.exe.log
python tools/test_proxy76.py build_tmp/reno28/src/games/endfield build_tmp/probe76/endfield dxc.exe
g++ -std=c++17 -Isrc tools/test_dx11_gray.cpp -o build_tmp/probe76/sample.exe -ld3d11 -ld3dcompiler -ldxguid
python tools/test_endfield76.py build_tmp/probe76/endfield build_tmp/probe76/sample.exe
python tools/test_asi76.py build_tmp/probe76/endfield
```
