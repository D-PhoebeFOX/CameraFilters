@echo off
rem Build CameraFilters.asi with MinGW-w64 (g++). Regenerate embedded DXBC from
rem current HLSL before building. Vulkan shader binaries are rebuilt only when
rem their GLSL sources change (tools\build_vk_shaders.bat).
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

g++ -O2 -DNDEBUG -std=c++17 -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE ^
    -Isrc -I3rdparty\directx tools\embed_dxbc.cpp src\shaders_hlsl.cpp ^
    src\auto_exposure.cpp src\shader_cache.cpp src\logg.cpp -o build_tmp\embed_dxbc.exe -ld3dcompiler_47
if errorlevel 1 exit /b 1
build_tmp\embed_dxbc.exe src\shaders_dxbc.h
if errorlevel 1 exit /b 1

g++ -O2 -DNDEBUG -std=c++17 -D_WIN32_WINNT=0x0A00 -DUNICODE -D_UNICODE -D_M_X64 ^
    -DVK_USE_PLATFORM_WIN32_KHR -DCFX_HAVE_DX12_BACKEND -DCFX_HAVE_VULKAN_BACKEND ^
    -DIMGUI_IMPL_VULKAN_NO_PROTOTYPES ^
    -include 3rdparty\directx\d3d12_mingw_uuid.h ^
    -shared ^
    src\main.cpp src\hooks.cpp src\depth_capture.cpp src\shaders_hlsl.cpp src\auto_exposure.cpp src\d3d11_renderer.cpp src\d3d12_renderer.cpp ^
    src\vulkan_renderer.cpp src\render.cpp src\lut.cpp src\menu.cpp src\opti_menu.cpp src\preset_store.cpp src\display_info.cpp src\shader_tools.cpp src\shader_cache.cpp src\histogram.cpp src\luminance_readback.cpp src\perf_stats.cpp src\dynimports.cpp src\i18n.cpp src\settings.cpp src\logg.cpp ^
    3rdparty\minhook\src\buffer.c 3rdparty\minhook\src\hook.c 3rdparty\minhook\src\trampoline.c ^
    3rdparty\minhook\src\hde\hde32.c 3rdparty\minhook\src\hde\hde64.c ^
    3rdparty\imgui\imgui.cpp 3rdparty\imgui\imgui_draw.cpp 3rdparty\imgui\imgui_tables.cpp ^
    3rdparty\imgui\imgui_widgets.cpp ^
    3rdparty\imgui\backends\imgui_impl_win32.cpp 3rdparty\imgui\backends\imgui_impl_dx11.cpp ^
    3rdparty\imgui\backends\imgui_impl_dx12.cpp 3rdparty\imgui\backends\imgui_impl_vulkan.cpp ^
    shaders\vk\vs.vert.o shaders\vk\final.frag.o shaders\vk\bright.frag.o ^
    shaders\vk\blurh.frag.o shaders\vk\blurv.frag.o shaders\vk\composite.frag.o ^
    shaders\vk\luma.frag.o ^
    -Iinclude -I3rdparty -I3rdparty\imgui -I3rdparty\directx -I3rdparty\minhook\include ^
    -Wl,--wrap=D3D12SerializeRootSignature -Wl,--wrap=D3DCompile -Wl,--wrap=CreateDXGIFactory1 ^
    -o CameraFilters.asi ^
    -ld3d11 -luser32 -limm32 -lgdi32 -ldwmapi ^
    -static -static-libgcc -static-libstdc++ -s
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
