@echo off
call "D:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" > nul 2>&1
if %ERRORLEVEL% NEQ 0 (
    echo VCVARS FAILED: %ERRORLEVEL%
    exit /b 1
)

REM Set Windows SDK paths explicitly
set WindowsSdkDir=D:\Program Files (x86)\Windows Kits\10
set WindowsSDKVersion=10.0.26100.0

REM Append Windows SDK to LIB and INCLUDE
set "LIB=%WindowsSdkDir%\Lib\%WindowsSDKVersion%\um\x64;%WindowsSdkDir%\Lib\%WindowsSDKVersion%\ucrt\x64;%LIB%"
set "INCLUDE=%WindowsSdkDir%\Include\%WindowsSDKVersion%\um;%WindowsSdkDir%\Include\%WindowsSDKVersion%\ucrt;%WindowsSdkDir%\Include\%WindowsSDKVersion%\shared;%INCLUDE%"

echo MSVC setup done.
echo LIB=%LIB%
echo.

cd /d E:\work
if not exist build-final mkdir build-final
cd build-final

echo Starting cmake configure...
cmake .. -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=E:/vcpkg/scripts/buildsystems/vcpkg.cmake
if %ERRORLEVEL% NEQ 0 (
    echo CMAKE FAILED: %ERRORLEVEL%
    exit /b 1
)
echo Starting nmake build...
nmake
echo nmake exit code: %ERRORLEVEL%
