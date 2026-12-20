@echo off
setlocal
cd /d "%~dp0" || exit /b 1
set "preset=debug"
if /i "%~1"=="release" set "preset=release"
echo Building bEngine Sandbox [%preset%]
cmake --preset %preset% --log-level=NOTICE || exit /b 1
cmake --build --preset %preset% || exit /b 1
start "" "%~dp0out\build\%preset%\bin\bEngineSandbox.exe"
