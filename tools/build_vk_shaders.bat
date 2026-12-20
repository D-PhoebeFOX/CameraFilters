@echo off
rem Regenerate the embedded Vulkan shaders.
rem Requires glslangValidator/glslang.exe (https://github.com/KhronosGroup/glslang)
rem and GNU ld from a MinGW-w64 installation. The *.o files are committed, so
rem this only needs to run when the .glsl sources change.
setlocal
cd /d "%~dp0.."
set "VK=shaders\vk"
where glslang >nul 2>nul
if errorlevel 1 (
    set "GLSLANG=%~dp0..\3rdparty\downloads\glslang_x\bin\glslang.exe"
) else (
    set "GLSLANG=glslang"
)
if not exist "%GLSLANG%" (
    echo [ERROR] glslang not found. Download from
    echo         https://github.com/KhronosGroup/glslang/releases
    exit /b 1
)
for %%s in (vs.vert final.frag bright.frag blurh.frag blurv.frag composite.frag luma.frag) do (
    "%GLSLANG%" -V "%VK%\%%s" -o "%VK%\%%s.spv" "-I%VK%"
    if errorlevel 1 exit /b 1
)
pushd "%VK%"
for %%s in (vs.vert final.frag bright.frag blurh.frag blurv.frag composite.frag luma.frag) do (
    ld -r -b binary -o "%%s.o" "%%s.spv"
    if errorlevel 1 exit /b 1
)
popd
echo.
echo Vulkan shaders rebuilt.
