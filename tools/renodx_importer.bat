@echo off
rem CameraFilters RenoDX Importer wrapper.
rem Usage:
rem   tools\renodx_importer.bat --upstream C:\path\to\renodx --out profiles
rem   tools\renodx_importer.bat --upstream C:\path\to\renodx --out profiles --all
rem   tools\renodx_importer.bat --check-upstream
setlocal
where python >nul 2>nul
if errorlevel 1 (
    echo [ERROR] Python 3 was not found on PATH.
    exit /b 1
)
python "%~dp0renodx_importer.py" %*
exit /b %ERRORLEVEL%
