# Camera Filters v5.1.0

**默认保留常规滤镜。原生 RenoDX 需主动选择，重启游戏生效。** 白银之城、鸣潮、异环建议沿用标准 UE 路径。仅在允许使用模组的游戏中启用。

## 变化与验证

- 134 个可选原生模块，125 个返回可调参数。原生面板新增六类筛选、跨分类搜索、精确输入和重置。
- 22 个模块通过降低饱和度、暖色 LUT、锐化、局部辉光的合成测试。其他原生模块接管时常规滤镜会暂停。合成测试不证明游戏主后处理、帧生成或 HDR 输出正确。终末地主后处理及 Vulkan 仍待验证。
- 近期抽样命中约 5 秒后过期。修复 DX11 不支持直接采样时反复创建视图的问题。连续两次未正常退出后暂停原生加载，强制结束进程也会计入。
- 采集 60 秒或提前停止，点击“定位脱敏反馈 ZIP”。检查 feedback.txt 后自行分享，工具不会自动上传。分析旧工具需先解压。
- 离线签名差分工具供维护者测试，未启用联网自动更新。

## 兼容性分级

|等级|依据与行为|
|---|---|
|已验证|仅针对已在相同版本和路径实测的组合。本版没有自动开启的原生模块。|
|实验性|134 个原生候选通过隔离回读。仅按进程及必要标记匹配，手动试用。|
|部分兼容|仅部分渲染阶段匹配或输出尚待确认。查看诊断，异常时恢复常规路径。|
|通用支持|无专用匹配时使用常规滤镜。|
|已知异常|遇到冲突、校验失败或中断保护时停止原生接管。加载后冲突需重启恢复。|

## 安装、升级与恢复

关闭游戏。首次安装把整个 ZIP 解压到 OptiScaler/plugins。升级先将旧 CameraFilters.asi 和 CameraFilters 文件夹移到 plugins 外，保留游戏目录的 CameraFilters.ini。也可用 Python 3.10+ 从独立解压目录执行以下命令，自动备份旧版，保留游戏目录 INI，重置原生试用状态。

~~~text
python CameraFilters/tools/upgrade51.py "D:\Game\OptiScaler\plugins"
~~~

出现异常请在菜单选择下次启动恢复常规滤镜。无法启动时退出游戏，移走对应 Native82 子目录的 enable.flag。需要回滚时移走新版 ASI 和文件夹，放回备份。自签名可能提示发布者不受信任，无需安装证书。

## English

Extract the complete archive into OptiScaler/plugins with the game closed. Move the previous CameraFilters folder and ASI outside plugins first. Keep your game INI. To roll back, replace both with the backup. The ASI is self-signed. Do not install a certificate.

Standard filters remain the default. Native RenoDX is opt-in after restart. 134 experimental modules passed isolated readback, 125 exposed controls and 22 passed synthetic tests for four integrated effects. No native game is marked fully verified. Partial matches need output checks. Unmatched games use standard filters. Conflicts and interrupted starts can block native loading. Remove the selected module’s enable.flag with the game closed to cancel. Review feedback.txt in the local ZIP before sharing. No automatic uploads or online updates.
