@echo off
setlocal
where pwsh.exe >nul 2>nul
if not errorlevel 1 (
    pwsh.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
) else (
    powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
)
set "result=%errorlevel%"
echo.
if not "%result%"=="0" echo Installation failed.
pause
exit /b %result%
