# beta.28 实机复测

2026-12-25，6678971，RX 9070，DX12，2560×1440，FSR 4.1.2。只统计本轮最后一次启动，保留筛选后的事件。每线程分段记录的 lutDraws 可以相加，capture 的 draws 是采样时累计值，不重复计入。

## 鸣潮

帧生成关闭。上次会话保护使本次启动时滤镜关闭，截图有严重偏色和高光截断，启用后恢复。需以正常冷启动、保护启动和手动关闭三组对照检查游戏颜色空间及屏幕实拍。进入大世界后开启，曝光 1.00 降至 0.57 可见变暗，重置已落盘。未命中 LUT。下一次从启动就开启并检查管线创建时机、实际设备和计算着色器覆盖。

## 异环

XeFG 4x。进场累计 3 次。关闭后恢复 SDR，重新打开恢复 PQ，等待期间饱和度降至零使场景、HUD、宿主菜单全部灰度化。已恢复 1.00，保留曝光 0.90。重开后分段记录新增 284 次，首次非零报告距重开约 80 秒，不能视为精确的首帧延迟。需进一步验证缓存 LUT 的刷新与 UI 分离。

两款均未观察到 FP16 重放，未生成 HDR GPU 计时窗口，不能推断独立 GPU 开销。两款菜单帮助均误提白银之城。

    [    31 ms] gamehdr: exe=Client-Win64-Shipping.exe detected=1 profile=ue_waves (experimental, verified=0, tier=C) usable_shaders=6/6 requested=Game HDR mode=Game HDR
    [ 11015 ms] UE library probe hr=00000000 loader=1
    [275656 ms] gamehdr: UE Extended replacement armed
    [275672 ms] HDR output: HDR10 PQ (input SDR, mode 2)

    [    16 ms] gamehdr: exe=HTGame.exe detected=1 profile=ue_nte (experimental, verified=0, tier=C) usable_shaders=94/94 requested=Game HDR mode=Game HDR
    [  5781 ms] gamehdr: UE Extended replacement armed
    [  6141 ms] HDR output: HDR10 PQ (input SDR, mode 1)
    [  7906 ms] gamehdr: matched DX12 stream ue_lut_84D27EB9 (UE Extended, target=R10G10B10A2_UNORM)
    [ 16141 ms] UE interval profile=ue_nte enabled=1 lutDraws=1 proxy=0 replay=0 upgrade=0
    [ 19141 ms] gamehdr: matched DX12 stream ue_lut_8C21FCA8 (UE Extended, target=R10G10B10A2_UNORM)
    [ 66766 ms] UE interval profile=ue_nte enabled=1 lutDraws=2 proxy=0 replay=0 upgrade=0
    [102516 ms] gamehdr: UE Extended replacement disabled
    [102516 ms] HDR output: restored game colour space=0
    [120609 ms] gamehdr: UE Extended replacement armed
    [120609 ms] HDR output: HDR10 PQ (input SDR, mode 1)
    [200641 ms] UE interval profile=ue_nte enabled=1 lutDraws=96 proxy=0 replay=0 upgrade=0
    [200750 ms] UE interval profile=ue_nte enabled=1 lutDraws=52 proxy=0 replay=0 upgrade=0
    [330641 ms] UE interval profile=ue_nte enabled=1 lutDraws=96 proxy=0 replay=0 upgrade=0
    [330844 ms] UE interval profile=ue_nte enabled=1 lutDraws=32 proxy=0 replay=0 upgrade=0
    [340641 ms] UE interval profile=ue_nte enabled=1 lutDraws=8 proxy=0 replay=0 upgrade=0
