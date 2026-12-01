@echo off
rem Builds ScriptSmooth and produces ScriptSmooth.zip ready to import into LeviLauncher.
rem Needs Visual Studio 2022 (Desktop development with C++) and CMake on PATH.
setlocal
cd /d "%~dp0"

cmake -S . -B build -A x64 || goto :fail
cmake --build build --config Release || goto :fail

if exist ScriptSmooth.zip del ScriptSmooth.zip
powershell -NoProfile -Command "Compress-Archive -Path 'build/package/ScriptSmooth/*' -DestinationPath 'ScriptSmooth.zip'" || goto :fail

echo.
echo Done: %~dp0ScriptSmooth.zip
echo Import it in LeviLauncher (Mods -> Import, choose "All files (*.*)").
exit /b 0

:fail
echo Build failed.
exit /b 1
