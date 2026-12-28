@echo off
setlocal
cd /d "%~dp0.."
rem Run in x64 VS developer shell with MinGW g++ in PATH.
if not exist build_tmp\v52 mkdir build_tmp\v52
if not exist build_tmp\v52\reshade\bin\x64\Release\ReShade64.dll (
    python -X utf8 tools\build_display52.py || exit /b 1
)
for %%s in (vs ps) do (
    fxc /nologo /T %%s_5_0 /E %%s /O3 /Fh build_tmp\v52\display52%%s.h /Vn cf52%%s src\display52.hlsl || exit /b 1
)
g++ -std=c++17 -O2 -static -Isrc -Ibuild_tmp/v52 tools/test_display52.cpp src/lut.cpp -o build_tmp/v52/probe.exe -ld3d11 -ldxgi -ldxguid -luuid || exit /b 1
python -X utf8 tools/test_display52.py %*
exit /b %errorlevel%
