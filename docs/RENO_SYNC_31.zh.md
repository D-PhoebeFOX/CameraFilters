# RenoDX 自动移植工具 · beta.31

## 启动

从项目或工具包根目录运行，使用 Python 3.10+、Git、DXC（含同目录 dxcompiler.dll、dxil.dll）。仅处理可信源码。第一次需要联网，源码使用独立工作目录，不会切换开发者仓库的分支。

```powershell
python tools/reno_sync.py --dxc C:/DXC/bin/x64/dxc.exe
python tools/reno_sync.py --dxc C:/DXC/bin/x64/dxc.exe --watch 360
```

第一条同步一次。第二条保持前台运行，每 360 分钟检查一次，Ctrl+C 停止。没有安装开机任务。已有干净的 Git 源码时可加 --source D:/RenoDX 离线运行。--force 强制重建，--work 指定专用目录，同一目录请只启动一个进程。

## 产物与更新

默认目录 build_tmp/reno-sync。state.json 保存上游提交、工具指纹、当前候选包索引和最新报告路径。每次更新新建目录，保留历史产物。公开源码发生共用修改时全量重建，单个游戏变化时重建它和能静态识别到的依赖方。删除或失效的包从当前索引移除。工具失败时检查 build.log。单款游戏校验失败会隔离到 quarantine，修好后可用 --force 重试。

output/report.zh.md 提供中文摘要和各游戏状态，report.json 列出完整阻塞项。引擎根据元数据、名称和代码特征推断，不能用于确认版本。资源规则只转换能识别的格式和尺寸等字段，涉及资源升级、克隆或回调的游戏须人工检查。SM6 像素着色器使用 DXC 预处理和编译，保留原寄存器与空间。未知参数和其他阶段保留待适配状态。参数按 parse_scale 缩放，param_slot 0 至 43 对应 GameHdrParams 最后 44 个浮点数。使用扩展参数或本地 QA 模式需要先换一次 beta.31 ASI。后续符合此接口的游戏只需替换同名包。

## 本地验证和独立打包

候选 ZIP 保持 verified=false。先确认真实进程名，再生成仅限测试的 ZIP。示例中的 u4.exe 需与本机游戏匹配。

```powershell
python tools/reno_package.py build_tmp/reno-sync/state.json unchartedlotc u4.exe --out dist/qa
```

退出游戏，备份原适配包，把生成的 -qa.zip 解压到 OptiScaler/plugins。ZIP 不含 settings.json、INI 和 ASI，覆盖更新时保留原设置，不要删除整个旧目录。测试包要求 DX12、HdrWorkMode=2、无冲突。核实替换绘制计数增长、画面和参数变化、UI/字幕、开关恢复、切场景与性能。仅有编译和 PSO 命中不够。回滚时恢复备份并保留 settings.json。

实测后填写同目录 -review.json 里的游戏版本、记录及检查项，再重复生成命令并加 --review <已填写的记录路径>。工具核对记录对应的包哈希、游戏、进程和提交，输出本地 -release.zip。真实测试由维护者确认，工具不会上传。未通过测试时保持候选状态。发布新包后仍须将包单独分发给玩家。

## 回归

```powershell
python tools/test_import_delta.py
python tools/test_reno_sync.py C:/DXC/bin/x64/dxc.exe
```

## 本次实测范围

上游 b3ed369424f77005afe8e43825506f4f8ace7cf9。扫描 246 个含 addon.cpp 的目录，识别 4159 条着色器规则、5130 个参数项（含补齐项）、340 条资源规则。51 个目录至少编译成功一项，共 670 个着色器通过编译和容器检查。63 个目录给出引擎推断，183 个未知。darksouls 和 slimerancher2 的上游默认色调映射器索引超出选项范围，已隔离。

horizonfw 和 unchartedlotc 满足候选包筛选条件。均未完成游戏内验证。现有《鸣潮》和《异环》的手工适配包使用独立 ID，保留原实现。不要将扫描生成的 Profiles 整目录部署到游戏。

工具包内 snapshots 是本轮候选包及报告的只读参考副本。生成本地测试包时可使用 snapshots/state.json。常规同步请使用独立工作目录。首次部署 beta.31 时仅将 CameraFilters.asi 放入 OptiScaler/plugins，不要把工具目录装进游戏。
