@echo off
rem Build CameraFilters.asi with MSVC (cl from a Developer Command Prompt or
rem with vcvars64.bat already sourced).
setlocal
cd /d "%~dp0"
where cl >nul 2>nul
if errorlevel 1 (
    echo [ERROR] cl not found. Run this from an "x64 Native Tools Command Prompt",
    echo         or run build.bat which auto-detects MSVC/MinGW.
    exit /b 1
)
if not exist "%~dp0build_tmp" mkdir "%~dp0build_tmp"
set "TMP=%~dp0build_tmp"
set "TEMP=%~dp0build_tmp"

cl /nologo /O2 /DNDEBUG /std:c++17 /EHsc /utf-8 /D_WIN32_WINNT=0x0A00 /DUNICODE /D_UNICODE ^
   /Iinclude /Isrc /I3rdparty /I3rdparty\directx ^
   tools\embed_dxbc.cpp src\shaders_hlsl.cpp src\auto_exposure.cpp src\shader_cache.cpp src\game_hdr.cpp src\profile.cpp src\json_lite.cpp src\logg.cpp ^
   /Fe:build_tmp\embed_dxbc.exe /link d3dcompiler.lib
if errorlevel 1 exit /b 1
build_tmp\embed_dxbc.exe src\shaders_dxbc.h
if errorlevel 1 exit /b 1

cl /nologo /O2 /DNDEBUG /std:c++17 /EHsc /utf-8 /D_WIN32_WINNT=0x0A00 /DUNICODE /D_UNICODE /D_M_X64 ^
   /DVK_USE_PLATFORM_WIN32_KHR /DCFX_HAVE_DX12_BACKEND /DCFX_HAVE_VULKAN_BACKEND ^
   /DIMGUI_IMPL_VULKAN_NO_PROTOTYPES ^
   /Iinclude /I3rdparty /I3rdparty\imgui /I3rdparty\directx /I3rdparty\minhook\include ^
   src\main.cpp src\hooks.cpp src\depth_capture.cpp src\shaders_hlsl.cpp src\auto_exposure.cpp src\d3d11_renderer.cpp src\d3d12_renderer.cpp src\game_hdr_d3d12.cpp src\resource_upgrade.cpp ^
   src\vulkan_renderer.cpp src\render.cpp src\lut.cpp src\menu.cpp src\opti_menu.cpp src\preset_store.cpp src\display_info.cpp src\shader_tools.cpp src\shader_cache.cpp src\histogram.cpp src\luminance_readback.cpp src\dynimports.cpp ^
   src\i18n.cpp src\settings.cpp src\logg.cpp ^
   3rdparty\minhook\src\buffer.c 3rdparty\minhook\src\hook.c 3rdparty\minhook\src\trampoline.c ^
   3rdparty\minhook\src\hde\hde32.c 3rdparty\minhook\src\hde\hde64.c ^
   3rdparty\imgui\imgui.cpp 3rdparty\imgui\imgui_draw.cpp 3rdparty\imgui\imgui_tables.cpp ^
   3rdparty\imgui\imgui_widgets.cpp ^
   3rdparty\imgui\backends\imgui_impl_win32.cpp 3rdparty\imgui\backends\imgui_impl_dx11.cpp ^
   3rdparty\imgui\backends\imgui_impl_dx12.cpp 3rdparty\imgui\backends\imgui_impl_vulkan.cpp ^
   /LD /Fe:CameraFilters.asi ^
   /link /DELAYLOAD:d3d12.dll /DELAYLOAD:d3dcompiler_47.dll /DELAYLOAD:dxgi.dll ^
   d3d11.lib dxgi.lib user32.lib imm32.lib d3dcompiler.lib d3d12.lib gdi32.lib dwmapi.lib delayimp.lib ^
   shaders\vk\vs.vert.o shaders\vk\final.frag.o shaders\vk\bright.frag.o ^
   shaders\vk\blurh.frag.o shaders\vk\blurv.frag.o shaders\vk\composite.frag.o
if errorlevel 1 exit /b 1
echo.
echo Built CameraFilters.asi
