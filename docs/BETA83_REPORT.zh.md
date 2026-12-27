# beta.83 无界面运行时验证

使用固定的 ReShade 4a50d1eddace85734871d91792ff214f13f66c01。上游源码不直接修改，构建脚本复制到 build_tmp/b83/reshade 再应用改动。仅供原生 RenoDX 实验路径。配置 ABI 保持 82。

在 VS 2022 x64 开发者终端运行 python tools/reno_headless83.py 构建运行时与测试探针。使用 MinGW 重建 ASI 后，在具有 beta.82 模块产物的环境中运行下列命令。

```text
python tools/test_owner82.py --probe --stock
python tools/test_owner82.py --probe
python tools/test_owner82.py --stock
python tools/test_owner82.py
python tools/bench_present83.py
python tools/reno_grade47.py build_tmp/dx76
python tools/reno_package82.py
tools\run_tests.bat
```

保留 ImGui ABI 以满足上游注册检查。跳过 ReShade 的 GUI、VR GUI 和 FX 绘制。宿主向自己的窗口发送 Home 按下与释放消息，随后探针直接请求打开面板。原版 14 次帧回调、14 次界面回调、打开请求成功，精简版 14 次帧回调、0 次界面回调、请求被拒绝。曝光从 1 调至 0.75，重启读回并恢复至 1。

DX11 硬件测试窗口 640 × 480，Present(0,0)，未加载游戏模块，每进程预热 100 帧后测 500 帧。以下为调用墙钟耗时，单位微秒。

|环境|第一轮中位数|第二轮中位数|第一轮 P95|第二轮 P95|
|---|---:|---:|---:|---:|
|无运行时|47.5|47.1|98.1|101.7|
|原版|127.7|131.8|203.0|197.7|
|精简版|64.0|69.3|119.7|136.0|

短时测试包括原版启动界面成本，未测游戏 GPU 帧时。带终末地模块的合成宿主缺少实际游戏资源，反复产生 no clone 警告，限频后 366 条降至 10 条。这组数据未参与上述对照。19 个模块通过注册、独占和参考回读检查，90 项回归通过。没有验证真实游戏画面、第三方插件或所有 API。
