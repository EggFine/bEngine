@echo off
setlocal
cd /d "%~dp0" || exit /b 1
cmake --preset novel --log-level=NOTICE || exit /b 1
cmake --build --preset novel --target bEngineTide || exit /b 1
start "" "%~dp0out\build\novel\bin\bEngineTide.exe" --story "%~dp0Samples\Tide\Assets\Tide.vn"
