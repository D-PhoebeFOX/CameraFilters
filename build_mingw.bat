@echo off
rem Build CameraFilters.asi with MinGW-w64 (g++). No external libraries needed.
rem Verified with w64devkit 2.11.0 (GCC 16.2.0). The Vulkan shader binaries
rem (shaders\vk\*.o) are committed; rebuild them with tools\build_vk_shaders.bat
rem only when the .glsl sources change.
setlocal
cd /d "%~dp0"
where g++ >nul 2>nul
if errorlevel 1 (
    echo [ERROR] g++ not found. Install MinGW-w64 e.g. w64devkit:
    echo         https://github.com/skeeto/w64devkit - or run build.bat
    exit /b 1
)
rem Keep GCC temp files inside the project (some machines deny writes to the system TEMP).
if not exist "%~dp0build_tmp" mkdir "%~dp0build_tmp"
set "TMP=%~dp0build_tmp"
set "TEMP=%~dp0build_tmp"

g++ -O2 -DNDEBUG -std=c++17 -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE -D_M_X64 ^
    -DVK_USE_PLATFORM_WIN32_KHR -DCFX_HAVE_DX12_BACKEND -DCFX_HAVE_VULKAN_BACKEND ^
    -DIMGUI_IMPL_VULKAN_NO_PROTOTYPES ^
    -include 3rdparty\directx\d3d12_mingw_uuid.h ^
    -shared ^
    src\main.cpp src\hooks.cpp src\shaders_hlsl.cpp src\d3d11_renderer.cpp src\d3d12_renderer.cpp ^
    src\vulkan_renderer.cpp src\render.cpp src\lut.cpp src\menu.cpp src\opti_menu.cpp src\preset_store.cpp src\display_info.cpp src\shader_tools.cpp src\shader_cache.cpp src\histogram.cpp src\luminance_readback.cpp src\i18n.cpp src\settings.cpp src\logg.cpp ^
    3rdparty\minhook\src\buffer.c 3rdparty\minhook\src\hook.c 3rdparty\minhook\src\trampoline.c ^
    3rdparty\minhook\src\hde\hde32.c 3rdparty\minhook\src\hde\hde64.c ^
    3rdparty\imgui\imgui.cpp 3rdparty\imgui\imgui_draw.cpp 3rdparty\imgui\imgui_tables.cpp ^
    3rdparty\imgui\imgui_widgets.cpp ^
    3rdparty\imgui\backends\imgui_impl_win32.cpp 3rdparty\imgui\backends\imgui_impl_dx11.cpp ^
    3rdparty\imgui\backends\imgui_impl_dx12.cpp 3rdparty\imgui\backends\imgui_impl_vulkan.cpp ^
    shaders\vk\vs.vert.o shaders\vk\final.frag.o shaders\vk\bright.frag.o ^
    shaders\vk\blurh.frag.o shaders\vk\blurv.frag.o shaders\vk\composite.frag.o ^
    -Iinclude -I3rdparty -I3rdparty\imgui -I3rdparty\directx -I3rdparty\minhook\include ^
    -o CameraFilters.asi ^
    -ld3d11 -ldxgi -luser32 -limm32 -ld3dcompiler_47 -ld3d12 -lgdi32 -ldwmapi ^
    -static -static-libgcc -static-libstdc++ -s
if errorlevel 1 exit /b 1
echo.
echo Built CameraFilters.asi
