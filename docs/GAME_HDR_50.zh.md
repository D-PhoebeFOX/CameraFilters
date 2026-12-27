# beta.50 · 渲染链回读及数据库恢复

常规安装使用 win64 压缩包，保留自己的 INI。实验适配继续默认关闭。没有新增实机认证。

- DX11 的成对重放会检查同一资源及相邻操作序号。导出诊断里的 dx11_links 是成功消费次数，producer_consumer_crc32 的高低 32 位分别为最近一次生产和消费程序的 CRC。该信息只覆盖成对重放。
- 两套菜单显示上一呈现周期的 DX11 额外重放次数和已追踪克隆资源的估算容量。GPU 时间仅覆盖已有滤镜计时段，设备不支持时不显示。中文提示补充范围及重置值，未收录的术语保留原文。
- DX11 本次复用上轮编译产物，重新创建 1639 条程序。5 条通过合成宿主的 ASI 替换回读。仅开发包收录 grimdawn、mafiade、p5r_archive 三个视频或复制实验配置，游戏进程名、原始哈希匹配和实际效果待确认。
- DX12 使用三个不同游戏的程序构造测试链，读取浮点纹理，验证颜色交换和两次复制。未在游戏中自动发现整条链，也未验证 DX12 自动替换这三个程序。
- 在源码目录运行 python tools/reno_chain50.py Profiles目录 dx12.json dxc.exe report.json。输入为同一批转换产物和审计记录。每条程序先比对 SHA-256，再测试 PSO、绘制和回读。

## 更新校验

发布者用独立保管的 RSA 私钥执行 openssl dgst -sha256 -sign private.pem -out index.sig index.json。
用户通过独立可信渠道获取公钥，执行 python tools/reno_feed49.py verify index.json 更新包.zip --key public.pem --signature index.sig。远程索引必须指定本地可信公钥及签名。无签名本地校验只检查一致性。工具没有内置生产密钥或自动安装功能。

关闭游戏后运行匹配的数据库更新器。更新会保留上一份数据库及 GameHDR.previous.sha256。使用 --rollback 时缺少或不匹配校验记录将拒绝恢复，旧版无校验记录的备份需手动处理。本地校验记录仅用于检测文件损坏。
