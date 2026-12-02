@echo off
rem Build CameraFilters.asi. Auto-detects MSVC (via vswhere) or MinGW g++.
setlocal
cd /d "%~dp0"

rem 1) MSVC
where cl >nul 2>nul
if not errorlevel 1 (
    call build_msvc.bat
    exit /b %errorlevel%
)
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" (
            call "%%i\VC\Auxiliary\Build\vcvars64.bat" >nul
            call build_msvc.bat
            exit /b %errorlevel%
        )
    )
)

rem 2) MinGW
where g++ >nul 2>nul
if not errorlevel 1 (
    call build_mingw.bat
    exit /b %errorlevel%
)

echo [ERROR] No compiler found.
echo   Option A: Install Visual Studio 2022 Build Tools (workload "Desktop development with C++")
echo             https://visualstudio.microsoft.com/visual-cpp-build-tools/
echo   Option B: Install MinGW-w64 (portable): https://winlibs.com/
echo   Then run this script again.
exit /b 1
