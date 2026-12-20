@echo off
rem Build and run every offline test against CameraFilters.asi.
rem Requires g++ (w64devkit or MinGW-w64) and a built CameraFilters.asi.
setlocal enabledelayedexpansion
cd /d "%~dp0.."

where g++ >nul 2>nul
if errorlevel 1 (
    echo [ERROR] g++ not found. Add w64devkit or MinGW-w64 to PATH.
    exit /b 1
)
if not exist "CameraFilters.asi" (
    echo [ERROR] CameraFilters.asi not found. Run build.bat first.
    exit /b 1
)

if not exist "build_tmp" mkdir "build_tmp"
if not exist "build_tmp\testrun" mkdir "build_tmp\testrun"
set "TMP=%CD%\build_tmp"
set "TEMP=%CD%\build_tmp"
set "RUN=build_tmp\testrun"

echo Building test hosts...
g++ -O2 -DNDEBUG -std=c++17 -Isrc tools\test_tuning.cpp -o "%RUN%\test_tuning.exe" || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -Isrc tools\test_cinematic.cpp src\shaders_hlsl.cpp src\auto_exposure.cpp src\histogram.cpp ^
    -o "%RUN%\test_cinematic.exe" || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -Isrc tools\test_d3d11_shaders.cpp src\shaders_hlsl.cpp src\auto_exposure.cpp ^
    -o "%RUN%\test_d3d11_shaders.exe" || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -Isrc tools\test_perf.cpp src\shaders_hlsl.cpp src\auto_exposure.cpp ^
    src\histogram.cpp src\lut.cpp src\perf_stats.cpp src\luminance_readback.cpp src\settings.cpp src\logg.cpp ^
    -o "%RUN%\test_perf.exe" || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -Isrc tools\test_presets.cpp src\preset_store.cpp ^
    -o "%RUN%\test_presets.exe" || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -Isrc tools\test_settings_bom.cpp src\settings.cpp ^
    -o "%RUN%\test_settings_bom.exe" || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -Isrc tools\test_shader_dump.cpp src\shader_tools.cpp ^
    src\settings.cpp src\shaders_hlsl.cpp src\auto_exposure.cpp src\logg.cpp ^
    -o "%RUN%\test_shader_dump.exe" || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -D_WIN32_WINNT=0x0A00 -I3rdparty\directx ^
    -include 3rdparty\directx\d3d12_mingw_uuid.h tools\test_dynimports.cpp ^
    src\dynimports.cpp src\logg.cpp -o "%RUN%\test_dynimports.exe" || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -Iinclude tools\test_opti_host.cpp -o "%RUN%\test_opti_host.exe" || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -Isrc tools\test_i18n.cpp src\i18n.cpp -o "%RUN%\test_i18n.exe" || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -Iinclude tools\test_dup_host.cpp -o "%RUN%\test_dup_host.exe" || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 tools\test_early_load.cpp -o "%RUN%\test_early_load.exe" || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -D_WIN32_WINNT=0x0A00 -I3rdparty\directx ^
    -include 3rdparty\directx\d3d12_mingw_uuid.h tools\test_d3d12_host.cpp ^
    -o "%RUN%\test_d3d12_host.exe" -ld3d12 -ldxgi -ldxguid -luuid || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -D_WIN32_WINNT=0x0A00 -I3rdparty\directx ^
    -include 3rdparty\directx\d3d12_mingw_uuid.h tools\test_d3d11_pixels.cpp ^
    -o "%RUN%\test_d3d11_pixels.exe" -ld3d11 -ldxgi -ldxguid -luuid || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -D_WIN32_WINNT=0x0A00 -I3rdparty\directx ^
    -include 3rdparty\directx\d3d12_mingw_uuid.h tools\test_d3d12_pixels.cpp ^
    -o "%RUN%\test_d3d12_pixels.exe" -ld3d12 -ldxgi -ldxguid -luuid || exit /b 1

copy /y "CameraFilters.asi" "%RUN%\CameraFilters.asi" >nul
copy /y "CameraFilters.asi" "%RUN%\cfx_a.asi" >nul
copy /y "CameraFilters.asi" "%RUN%\cfx_b.asi" >nul

set "PASS=0"
set "FAIL=0"
pushd "%RUN%"

del /q CameraFilters.ini OptiScaler.ini 2>nul
call :run test_tuning.exe "" "tuning"
call :run test_cinematic.exe "" "cinematic_wiring"
call :run test_d3d11_shaders.exe "" "d3d11_shaders"
call :run test_perf.exe "" "perf"
call :run test_presets.exe "" "presets"
call :run test_settings_bom.exe "" "settings_bom"
call :run test_shader_dump.exe "" "shader_dump"
call :run test_dynimports.exe "" "dynimports"
call :run test_early_load.exe "" "early_load"
> CameraFilters.ini echo [CameraFilters]
>> CameraFilters.ini echo HdrMode=2
>> CameraFilters.ini echo AdvancedMode=1
call :run test_opti_host.exe "" "opti_host_english"

> CameraFilters.ini echo [CameraFilters]
>> CameraFilters.ini echo Language=2
>> CameraFilters.ini echo HdrMode=2
>> CameraFilters.ini echo AdvancedMode=1
> OptiScaler.ini echo [Menu]
>> OptiScaler.ini echo UseHQFont=true
>> OptiScaler.ini echo TTFFontPath=C:\Windows\Fonts\msyh.ttc
call :run test_opti_host.exe "" "opti_host_chinese"
call :run test_i18n.exe "" "i18n_traditional"
del /q CameraFilters.ini OptiScaler.ini 2>nul

> CameraFilters.ini echo [CameraFilters]
>> CameraFilters.ini echo HdrMode=3
call :run test_opti_host.exe "--expect-sdr" "opti_host_hdr_controls_hidden_sdr"
del /q CameraFilters.ini OptiScaler.ini 2>nul

for %%m in (bloom-quarter bloom-eighth bloom-compact baked-lut baked-lut-65 detail gray neutral dof bloom hud gamut grain filmgrain lut-bi lut-tetra toner reno-full reno-daniele reno-neutwo reno-ictcp fp16-off debug-false hdr hdr-exp hdr-mode1 hdr-mode1-neutral hdr-sdr hdr-paper hdr-boost hdr-peak hdr-known-sdr hdr-unknown-auto hdr-unknown-mode1 hdr-unknown-autohdr hdr-reno hdr-reno-daniele hdr-reno-neutwo hdr-sdr-reno hdr-reno-black hdr-reno-local autohdr-reno autohdr autohdr-dark autohdr-radius autohdr-strong autohdr-fused autohdr-fused-boost filmic advanced cinematic-sun) do (
    del /q OptiScaler.ini 2>nul
    call :run test_d3d12_pixels.exe "%%m" "pixels_%%m"
)

del /q CameraFilters.ini OptiScaler.ini 2>nul
call :run test_d3d11_pixels.exe "" "d3d11_pixels"
call :run test_d3d11_pixels.exe "bloom" "d3d11_bloom"
call :run test_d3d11_pixels.exe "histogram" "d3d11_histogram"
call :run test_d3d11_pixels.exe "depth-fog" "d3d11_depth_fog"
call :run test_d3d11_pixels.exe "depth-fog-mid" "d3d11_depth_fog_mid"
call :run test_d3d11_pixels.exe "depth-fog-far" "d3d11_depth_fog_far"
call :run test_d3d11_pixels.exe "depth-fog-near" "d3d11_depth_fog_near"
call :run test_d3d11_pixels.exe "depth-off" "d3d11_depth_off"
call :run test_d3d11_pixels.exe "depth-deny" "d3d11_depth_deny_srv"
call :run test_d3d12_pixels.exe "depth-fog" "d3d12_depth_fog"
call :run test_d3d12_pixels.exe "depth-fog-mid" "d3d12_depth_fog_mid"
call :run test_d3d12_pixels.exe "depth-fog-far" "d3d12_depth_fog_far"
call :run test_d3d12_pixels.exe "depth-fog-near" "d3d12_depth_fog_near"
call :run test_d3d12_pixels.exe "depth-off" "d3d12_depth_off"
call :run test_d3d12_pixels.exe "depth-deny" "d3d12_depth_deny_srv"
call :run test_d3d12_pixels.exe "histogram" "d3d12_histogram"
call :run test_d3d12_pixels.exe "histogram-hdr" "d3d12_histogram_hdr"
del /q CameraFilters.ini OptiScaler.ini 2>nul
call :run test_d3d12_host.exe "" "d3d12_host"
del /q CameraFilters.ini OptiScaler.ini 2>nul
call :run test_dup_host.exe "cfx_a.asi cfx_b.asi" "dup_host"

popd
echo.
echo ============================================
echo  PASS: !PASS!   FAIL: !FAIL!
echo ============================================
if not "!FAIL!"=="0" exit /b 1
exit /b 0

:run
set "EXE=%~1"
set "ARGS=%~2"
set "NAME=%~3"
"%EXE%" %ARGS% > "test_%NAME%.log" 2>&1
set "RC=!ERRORLEVEL!"
findstr /C:"RESULT: PASS" "test_%NAME%.log" >nul
if errorlevel 1 (
    echo [FAIL] %NAME% ^(exit !RC!^)
    type "test_%NAME%.log"
    set /a FAIL+=1
) else (
    echo [PASS] %NAME%
    set /a PASS+=1
)
exit /b 0
