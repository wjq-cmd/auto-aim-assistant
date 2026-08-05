@echo off
echo ============================================
echo  Setting up build environment...
echo ============================================

call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" > nul 2>&1
if %ERRORLEVEL% NEQ 0 (
    echo VCVARS FAILED: %ERRORLEVEL%
    exit /b 1
)

set WindowsSdkDir=C:\Program Files (x86)\Windows Kits\10
set WindowsSDKVersion=10.0.26100.0
set "LIB=%WindowsSdkDir%\Lib\%WindowsSDKVersion%\um\x64;%WindowsSdkDir%\Lib\%WindowsSDKVersion%\ucrt\x64;%LIB%"
set "INCLUDE=%WindowsSdkDir%\Include\%WindowsSDKVersion%\um;%WindowsSdkDir%\Include\%WindowsSDKVersion%\ucrt;%WindowsSdkDir%\Include\%WindowsSDKVersion%\shared;%INCLUDE%"

cd /d E:\mouse
if not exist build mkdir build
cd build

echo.
echo ============================================
echo  Cleaning stale cache and old outputs...
echo ============================================
if exist CMakeCache.txt (
    echo Removing stale CMakeCache.txt...
    del /q CMakeCache.txt
)
if exist CMakeFiles (
    echo Removing stale CMakeFiles...
    rmdir /s /q CMakeFiles
)
if exist FinalTriggerBot.exe (
    echo Removing old FinalTriggerBot.exe...
    del /q FinalTriggerBot.exe
)
if exist FinalTriggerBot.lib (
    del /q FinalTriggerBot.lib
)
if exist FinalTriggerBot.pdb (
    del /q FinalTriggerBot.pdb
)

echo.
echo ============================================
echo  CMake Configure...
echo ============================================
cmake .. -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=D:/vcpkg/scripts/buildsystems/vcpkg.cmake
if %ERRORLEVEL% NEQ 0 (
    echo CMAKE FAILED: %ERRORLEVEL%
    exit /b 1
)

echo.
echo ============================================
echo  NMake Build...
echo ============================================
nmake
if %ERRORLEVEL% NEQ 0 (
    echo.
    echo BUILD FAILED: %ERRORLEVEL%
    echo.
    echo If DLL copy failed but exe was built, try running manually:
    echo   xcopy /Y /E "D:\onnxruntime-win-x64-gpu-1.17.1\onnxruntime-win-x64-gpu-1.17.1\lib\*" "E:\mouse\build\"
    exit /b %ERRORLEVEL%
)

echo.
echo ============================================
echo  Build SUCCESS!
echo  Output: E:\mouse\build\FinalTriggerBot.exe
echo ============================================
exit /b 0
