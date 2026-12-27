# DX11 实机采样 · endfield

创建 4，绘制 4，延迟绑定 0。仅观察原始着色器。

|程序|首次记录帧|RTV 格式编号|绘制方式|
|---|---:|---:|---|
|shadows/0x2F236158.ps_5_0.hlsl|23|61|DrawInstanced|
|others/blit_0x7CF14F74.ps_5_0.hlsl|22|28|DrawInstanced|
|shadows/0xB295C5C4.ps_5_0.hlsl|23|61|DrawInstanced|
|others/godray_0xEEC59F51.ps_5_0.hlsl|4010|26|DrawInstanced|

|上游目录|程序|创建|绘制|
|---|---:|---:|---:|
|others|9|2|2|
|shadows|6|2|2|
|uberpost|28|0|0|
|ui|12|0|0|
