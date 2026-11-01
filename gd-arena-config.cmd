@echo off
setlocal
if exist "%~dp0gd-arena-config.exe" (
    "%~dp0gd-arena-config.exe" %*
    exit /b
)
rem Double-click launcher for the gd-arena-fix configuration editor.
rem -NoProfile avoids user profiles, -STA is required by WinForms, and the
rem execution-policy bypass applies only to this PowerShell process.
set "GD_CONFIG_SCRIPT=%~dp0gd-arena-config.ps1"
if not exist "%GD_CONFIG_SCRIPT%" (
    echo gd-arena-config.ps1 was not found beside this launcher.
    pause
    exit /b 1
)
powershell.exe -NoProfile -STA -ExecutionPolicy Bypass -File "%GD_CONFIG_SCRIPT%" %*
exit /b %ERRORLEVEL%
