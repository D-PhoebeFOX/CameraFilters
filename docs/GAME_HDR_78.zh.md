# beta.78 · DX11 实例化和间接绘制

实机使用 beta.77 只读观察，结果见 ENDFIELD77.md。终末地 DX11 进入实际场景后，命中的四个程序全部使用 DrawInstanced。没有观察到上游主后处理和 UI 程序创建，不能把这四次匹配当成完整 HDR。未验证原因是版本、渲染选项还是其他创建路径。没有启用未匹配替换。

beta.78 在已审阅的 DX11 单通道配置中新增可选 capabilities.dx11_instanced。默认关闭。支持 DrawInstanced、DrawIndexedInstanced 和对应的两种间接绘制。需要原始哈希和渲染目标精确匹配。使用双通道资源跟踪的配置不会走此扩展。DrawAuto 只观察，延迟上下文只记录绑定，不作为执行证据。

## 回归方式

在仓库根目录使用 MinGW 执行以下命令。第二项使用 beta.76 终末地实验包解压出的 endfield 目录。测试在临时目录中用已知合成哈希生成配置，未修改玩家数据库。

```powershell
python tools/reno_grade47.py build_tmp/dx76
python tools/test_asi76.py build_tmp/probe76/endfield
python tools/reno_draw77.py build_tmp/probe76/endfield "E:/Arknights Endfield/CameraFilters.Endfield.exe.log" docs/ENDFIELD77.md
```

实机和合成证据分开保存。合成宿主对曝光 1、2、1 分别启动，并检查六类绘制一致、缺少输入时使用原绘制、原 PS 和 b13 恢复。未验证游戏内实时参数或 HDR 显示。本版本未新增玩家适配。
