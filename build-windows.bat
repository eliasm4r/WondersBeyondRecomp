@echo off
rem Builds PokePark Switch or PokePark Switch 2 on Windows, from your own European disc image. Double-click it.
rem The work is done by tools\build-windows.ps1; "build-windows.bat --help" shows the options.
cd /d "%~dp0"
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\build-windows.ps1" %*
set RESULT=%ERRORLEVEL%
echo.
pause
exit /b %RESULT%
