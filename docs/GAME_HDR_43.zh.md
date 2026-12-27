# beta.43 · DX11 自动替换验证

将玩家包解压到 OptiScaler/plugins/。备份旧文件后退出游戏再升级。内置游戏仍为《白银之城》《鸣潮》《异环》。实验包不参与运行时加载。

## 数据库规则

GameHDR.cfpak 中的适配必须已验证且为 stable、api=d3d11、capabilities.dx11_auto=true。仅用于独立的像素绘制，要求无需额外回调、资源升级或克隆。每条启用规则需指定唯一的原始字节码 crc32、已转换的 PS 5.0 DXBC、params_space=0、params_register（0 至 13）、source_slot（0 至 127）和 target_format（R16G16B16A16_FLOAT 或 R32G32B32A32_FLOAT）。参数块采用 CameraFilters 的 256 字节 GameHdrParams 布局。修改数据库后重启游戏。

仅捕获安装后创建的像素着色器。立即上下文 Draw 和 DrawIndexed 使用原游戏绑定的二维纹理与采样器。仅检查指定源槽是否为 Texture2D 和唯一输出的格式，其他输入和常量布局必须由适配者核实。缺少源纹理、多个输出、格式不符、禁用、对比模式、冲突或非游戏处理模式均保留原绘制。每次替换后恢复原像素着色器及参数槽。未覆盖延迟上下文、实例化及间接绘制。未自动升级原游戏的低精度资源。

## 复现

- 构建 ASI 后运行 python tools/test_dx11_auto.py。临时生成合成数据库，用 WARP 回读 FP16 像素并检查恢复。测试设置为关闭后重新启动宿主，未覆盖真实游戏菜单连续开关。
- 运行 python tools/reno_dx11.py <同步工作目录>，输入为含有 */output/Profiles 的转换目录，输出 dx11.zh.md 和 dx11.json。编译结果仅表示源码通过离线检查。游戏 API、真实哈希命中、资源语义、帧时间及显示输出仍需实机确认。
