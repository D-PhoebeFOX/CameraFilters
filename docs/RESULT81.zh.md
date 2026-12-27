# beta.81 原生后端验证结果

本轮选择保留标准路径并隔离原版运行时。原生模式依赖 ReShade，不需要单独安装，尚未实现完全移除额外运行时。原生模式下现有滤镜暂停，不能热切换。安装说明见 NATIVE81.zh.md。beta.80.1 仍是推荐日常使用的基线。

## 结果

- RenoDX b3ed369，ReShade 4a50d1e，VS 2022 MSVC v143，Windows SDK 26100。此前 MinGW 编译失败的 3 个入口在 MSVC 构建成功。
- 19 个游戏原生模块，194 个着色器产物。19 个在真实 ReShade 宿主登记。未纳入 asscreedblackflagresynced，缺少可信的进程名。在压缩包中纳入 18 个实验配置、185 个着色器产物。每个配置有单独的运行时副本以隔离配置。启动时只加载匹配目录。
- 从压缩包解压并逐一模拟进程名，18/18 加载对应模块并确认原图形钩子停用。测试对所有模块使用相同的两组参考程序，验证渲染共存。未验证各游戏的全部程序、着色器命中和帧时间。
- 同一构建器和加载器用于第二款及后续样本，无须逐游戏重写 ReShade 事件。启动映射目前仍编译在 ASI 内。还没有证据表明完整实机适配成本同比下降。
- 终末地 DX11 真实游戏原版对照仅观察到 7CF14F74、0C02AB31、2F236158、B295C5C4、EEC59F51 的替换管线构建。主后处理 0/28、UI 0/12。未将其标为完整支持。游戏目录已恢复。
- 终末地参数接口由合成硬件宿主验证，6 项可读取，曝光 1 → 0.75 → 进程重启 → 0.75 → 1，依赖 Present 刷新。未证明场景曝光正确变化。其余模块使用上游界面。
- 90/90 基线回归，1639/1639 DX11 WARP 创建。未进行社区、长时间运行、帧生成和完整发行许可验收。此包仅本机验证，未发布。

## 复现

1. 在 build_tmp/reno28 准备指定源码及 ReShade 子模块和依赖，使用对应提交的 GTL、Frozen。Frozen 路径见 tools/reno_native81.py。运行 tools/reno_audit81.py。
2. VS x64 开发环境中构建 external/reshade/ReShade.vcxproj，Release x64 v143。使用 python tools/reno_native81.py 加游戏目录名批量编译，终末地开启环境变量 CFX_BRIDGE81=1。命令只用于受审查的本地源码。
3. 用 build_mingw.bat 构建 ASI，运行 tools/run_tests.bat、python tools/reno_grade47.py build_tmp/dx76、python tools/test_runtime81.py 加游戏目录名、python tools/test_owner81.py 和 python tools/reno_package81.py。必须检查最后的 route.json 及退出状态，失败时不可分发中间包。
