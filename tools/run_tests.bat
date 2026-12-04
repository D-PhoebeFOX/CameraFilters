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
g++ -O2 -DNDEBUG -std=c++17 -Iinclude tools\test_opti_host.cpp -o "%RUN%\test_opti_host.exe" || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -Iinclude tools\test_dup_host.cpp -o "%RUN%\test_dup_host.exe" || exit /b 1
g++ -O2 -DNDEBUG -std=c++17 -D_WIN32_WINNT=0x0A00 -I3rdparty\directx ^
    -include 3rdparty\directx\d3d12_mingw_uuid.h tools\test_d3d12_host.cpp ^
    -o "%RUN%\test_d3d12_host.exe" -ld3d12 -ldxgi -ldxguid -luuid || exit /b 1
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
call :run test_opti_host.exe "" "opti_host_english"

> CameraFilters.ini echo [CameraFilters]
>> CameraFilters.ini echo Language=2
> OptiScaler.ini echo [Menu]
>> OptiScaler.ini echo UseHQFont=true
>> OptiScaler.ini echo TTFFontPath=C:\Windows\Fonts\msyh.ttc
call :run test_opti_host.exe "" "opti_host_chinese"
del /q CameraFilters.ini OptiScaler.ini 2>nul

for %%m in (gray dof bloom hud gamut grain hdr hdr-exp hdr-mode1 hdr-sdr hdr-paper autohdr autohdr-dark filmic advanced) do (
    del /q OptiScaler.ini 2>nul
    call :run test_d3d12_pixels.exe "%%m" "pixels_%%m"
)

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
