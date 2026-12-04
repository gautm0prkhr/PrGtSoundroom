@echo off
setlocal
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0build_windows.ps1"
if errorlevel 1 (
    echo.
    echo Build failed. Ensure Visual Studio 2022 C++ Build Tools, CMake 3.25+, and Git are installed.
    pause
    exit /b 1
)
echo.
echo Launching dist\PrGtSoundroom.exe...
start "" "%~dp0dist\PrGtSoundroom.exe"
