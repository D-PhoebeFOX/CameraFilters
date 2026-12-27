@echo off
rem Build CameraFilters.asi with MinGW-w64 (g++).
rem 1) regenerate embedded DXBC from current HLSL (tools\embed_dxbc.cpp)
rem 2) compile sources to build_tmp\objs and link (two-phase build avoids
rem    command-line length / multi-TU link quirks in recent GCC drivers)
rem Vulkan shader binaries are rebuilt only when their GLSL sources change
rem (tools\build_vk_shaders.bat).
setlocal
cd /d "%~dp0"
where g++ >nul 2>nul
if errorlevel 1 (
    echo [ERROR] g++ not found. Install MinGW-w64 e.g. w64devkit:
    echo         https://github.com/skeeto/w64devkit - or run build.bat
    exit /b 1
)
if not exist "%~dp0build_tmp" mkdir "%~dp0build_tmp"
if not exist "%~dp0build_tmp\objs" mkdir "%~dp0build_tmp\objs"
set "TMP=%~dp0build_tmp"
set "TEMP=%~dp0build_tmp"

g++ -O2 -DNDEBUG -std=c++17 -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE ^
    -Isrc -I3rdparty\directx tools\embed_dxbc.cpp src\shaders_hlsl.cpp ^
    src\auto_exposure.cpp src\shader_cache.cpp src\game_hdr.cpp src\profile.cpp src\json_lite.cpp src\logg.cpp -o build_tmp\embed_dxbc.exe -ld3dcompiler_47
if errorlevel 1 exit /b 1
build_tmp\embed_dxbc.exe src\shaders_dxbc.h
if errorlevel 1 exit /b 1

set "CFX_FLAGS=-O2 -DNDEBUG -std=c++17 -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE -D_M_X64 -DVK_USE_PLATFORM_WIN32_KHR -DCFX_HAVE_DX12_BACKEND -DCFX_HAVE_VULKAN_BACKEND -DIMGUI_IMPL_VULKAN_NO_PROTOTYPES -include 3rdparty\directx\d3d12_mingw_uuid.h -Isrc -Iinclude -I3rdparty -I3rdparty\imgui -I3rdparty\directx -I3rdparty\minhook\include"
set "CFX_SRC=main hooks depth_capture shaders_hlsl auto_exposure d3d11_renderer d3d12_renderer vulkan_renderer render lut json_lite profile game_hdr game_hdr_d3d12 resource_upgrade menu opti_menu preset_store display_info shader_tools shader_cache histogram luminance_readback perf_stats dynimports i18n settings logg"
for %%s in (%CFX_SRC%) do (
    g++ %CFX_FLAGS% -c src\%%s.cpp -o build_tmp\objs\%%s.o
    if errorlevel 1 exit /b 1
)

set "IMGUI_FLAGS=-O2 -DNDEBUG -DUNICODE -D_UNICODE -DIMGUI_IMPL_VULKAN_NO_PROTOTYPES -I3rdparty\imgui -I3rdparty\imgui\backends -I3rdparty\vulkan -I3rdparty\directx -I3rdparty -include 3rdparty\directx\d3d12_mingw_uuid.h"
for %%s in (imgui imgui_draw imgui_tables imgui_widgets) do (
    g++ %IMGUI_FLAGS% -c 3rdparty\imgui\%%s.cpp -o build_tmp\objs\%%s.o
    if errorlevel 1 exit /b 1
)
for %%s in (imgui_impl_win32 imgui_impl_dx11 imgui_impl_dx12 imgui_impl_vulkan) do (
    g++ %IMGUI_FLAGS% -c 3rdparty\imgui\backends\%%s.cpp -o build_tmp\objs\%%s.o
    if errorlevel 1 exit /b 1
)
for %%s in (buffer hook trampoline) do (
    gcc -O2 -DNDEBUG -c 3rdparty\minhook\src\%%s.c -o build_tmp\objs\%%s.o
    if errorlevel 1 exit /b 1
)
for %%s in (hde32 hde64) do (
    gcc -O2 -DNDEBUG -c 3rdparty\minhook\src\hde\%%s.c -o build_tmp\objs\%%s.o
    if errorlevel 1 exit /b 1
)

g++ -shared build_tmp\objs\main.o build_tmp\objs\hooks.o build_tmp\objs\depth_capture.o build_tmp\objs\shaders_hlsl.o build_tmp\objs\auto_exposure.o build_tmp\objs\d3d11_renderer.o build_tmp\objs\d3d12_renderer.o build_tmp\objs\vulkan_renderer.o build_tmp\objs\render.o build_tmp\objs\lut.o build_tmp\objs\json_lite.o build_tmp\objs\profile.o build_tmp\objs\game_hdr.o build_tmp\objs\game_hdr_d3d12.o build_tmp\objs\resource_upgrade.o build_tmp\objs\menu.o build_tmp\objs\opti_menu.o build_tmp\objs\preset_store.o build_tmp\objs\display_info.o build_tmp\objs\shader_tools.o build_tmp\objs\shader_cache.o build_tmp\objs\histogram.o build_tmp\objs\luminance_readback.o build_tmp\objs\perf_stats.o build_tmp\objs\dynimports.o build_tmp\objs\i18n.o build_tmp\objs\settings.o build_tmp\objs\logg.o build_tmp\objs\imgui.o build_tmp\objs\imgui_draw.o build_tmp\objs\imgui_tables.o build_tmp\objs\imgui_widgets.o build_tmp\objs\imgui_impl_win32.o build_tmp\objs\imgui_impl_dx11.o build_tmp\objs\imgui_impl_dx12.o build_tmp\objs\imgui_impl_vulkan.o build_tmp\objs\buffer.o build_tmp\objs\hook.o build_tmp\objs\trampoline.o build_tmp\objs\hde32.o build_tmp\objs\hde64.o shaders\vk\vs.vert.o shaders\vk\final.frag.o shaders\vk\bright.frag.o shaders\vk\blurh.frag.o shaders\vk\blurv.frag.o shaders\vk\composite.frag.o shaders\vk\luma.frag.o -Wl,--wrap=D3D12SerializeRootSignature -Wl,--wrap=D3DCompile -Wl,--wrap=CreateDXGIFactory1 -o CameraFilters.asi -ld3d11 -luser32 -limm32 -lgdi32 -ldwmapi -static -static-libgcc -static-libstdc++ -s
if errorlevel 1 exit /b 1
rem Early injection happens before some games load their local graphics DLLs.
rem A static import of these would make LoadLibrary(CameraFilters.asi) fail with
rem ERROR_DLL_INIT_FAILED (0x45A). They must stay resolved by src\dynimports.cpp.
where objdump >nul 2>nul
if not errorlevel 1 (
    objdump -p CameraFilters.asi | findstr /I /C:"DLL Name: d3d12.dll" /C:"DLL Name: dxgi.dll" /C:"DLL Name: d3dcompiler_47.dll" >nul
    if not errorlevel 1 (
        echo [ERROR] CameraFilters.asi still imports a graphics DLL; early injection would fail.
        exit /b 1
    )
)
echo.
echo Built CameraFilters.asi
exit /b 0
