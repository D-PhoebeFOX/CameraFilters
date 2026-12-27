# CameraFilters beta.36 · 单包安装与维护

## 玩家安装

退出游戏，在已安装 OptiScaler 的游戏中把 win64 ZIP 解压到 OptiScaler/plugins/。确认 CameraFilters.asi 和 CameraFilters/GameHDR.cfpak 同时存在。无需另装每款游戏的配置。打开 Windows HDR 并使用 DX12，HDR 选择自动或 RenoDX HDR。当前内置白银之城、鸣潮和异环，沿用实验版标记。其他游戏按已有策略处理。

旧版散装 Profiles 中的同名配置优先。升级时先备份旧目录，把旧配置移到搜索路径外，再把需要保留的各游戏 settings.json 复制到 CameraFilters/Settings/对应游戏ID/。三个 ID 分别为 silverpalace、ue_waves、ue_nte。保留旧 INI。确认菜单诊断中的游戏、路径和替换绘制。只看到着色器计数不能证明游戏绘制已命中。

更新时退出游戏，将现有 GameHDR.cfpak 备份为同目录 GameHDR.previous.cfpak，再放入新文件。索引损坏、当前游戏记录截断或校验失败时，插件会尝试读取该备份。新库未收录当前游戏时不会恢复旧记录。CRC 只检查损坏，请使用可信来源。没有联网自动更新。

## 维护

构建 ASI 后在项目根目录运行以下命令。可重复指定 --release，加入经 reno_package.py 验收生成的发行包。请勿使用未经审核的第三方文件。运行包不会写入用户设置和散装游戏目录。

~~~powershell
python tools/reno_database.py dist/GameHDR.cfpak
python tools/reno_runtime.py dist/CameraFilters-v5.0.0-beta.36-win64.zip
python tools/test_database.py
python tools/test_ue_display_pixels.py
$env:CFX_DATABASE_TEST="1"
python tools/test_ue_display_pixels.py
~~~

离线回归依赖 tools/run_tests.bat 生成的测试宿主。数据库按可执行文件名读取记录，继续使用游戏路径、模块及 UE Paks 匹配。着色器在内存中读取。保留旧散装加载方式供开发使用。

DX12 支持 1.0 和 1.1 根签名中的根 CBV，按阶段和完整寄存器空间查找。当前不重写游戏描述符表。2D 复制限同格式、同尺寸、单采样资源，接入已有 UeCopyFirst 路径，不会自动打开上游任意资源克隆规则。代理 RTV 标记随资源释放清理。逐帧计时和随机数按运行会话管理，尚未覆盖全部 ReShade 回调。

白银之城像素宿主只验证代理初始化和基准输出，实际 LUT 绘制另由 UE Extended 合成测试覆盖。鸣潮与异环检查曝光、对比度及恢复默认值时的 PQ 读数。离线测试不能证明真实游戏版本命中、帧生成稳定性或 GPU 性能。七个候选包仅限开发者工具包，未加入玩家数据库。
