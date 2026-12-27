# beta.62～66 · 批量离线移植

本轮只改移植工具、报告和版本标识。安装包沿用白银之城、鸣潮、异环和两个试点。报告中的游戏不会自动进入玩家数据库。

## 复现

在仓库根目录执行。需要干净的 RenoDX 本地检出、DXC、Python、Git。使用新的工作目录和输出文件。第四个参数为历史审计 JSON，下一轮可以使用导入工具包中的 snapshots/beta66-dx12.json。

```powershell
python tools/reno_sweep66.py D:/src/renodx D:/bin/dxc.exe build_tmp/new-sweep snapshots/beta66-dx12.json dist/new-lab.zip
python tools/test_catalog66.py
```

工具先全量导入，再尝试补齐动态参数、编译和反射。仅处理明确的随机数绑定或已识别的 OnPresent 写入，保留其他回调的人工复核要求。分配额外参数时跳过逐帧参数槽。按游戏、程序 ID、阶段和哈希对照基线。不同快照只比较交集。

## 证据和边界

- 固定上游 b3ed369424f7。246 个配置声明 4159 个程序，3 个导入失败的配置包含 21 个程序。其余 4138 个程序中 3117 个通过。历史审计为 2847 个。
- 关闭本轮随机参数恢复后重新处理命中规则的 7 个配置，179 个程序中通过 69 个。启用后通过 169 个。新增通过来自 duniaengine 62、gtav-enhanced 24、elitedangerous 5、pragmata 5、onimusha-wots 4。回调执行顺序及真实随机值尚需实测。
- 候选库存入 128 个程序全部通过的配置，逐文件校验 SHA-256 后再次读回。仅 7 个通过导入器的严格筛选。实验包另含 Bulletstorm 的单独探针。候选库使用禁用的 candidate.json，不可直接安装。
- DX11 复用现有转换集进行 WARP 回归。1639 个创建通过，包含 5 个合成替换回读。未做新增游戏实机、GPU 帧耗或帧生成测试。
- 详细结果见 BETA66_REPORT.zh.md。工具包 snapshots 下有逐程序记录和失败原因。
